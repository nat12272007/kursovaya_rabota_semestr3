#include "policymanager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>

#include <openssl/evp.h>

#include <stdexcept>
#include <utility>

namespace {
QByteArray sha256Hex(const QByteArray &data)
{
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digestLength = 0;

    if (EVP_Digest(data.constData(),
                   static_cast<size_t>(data.size()),
                   digest,
                   &digestLength,
                   EVP_sha256(),
                   nullptr) != 1 ||
        digestLength != 32) {
        throw std::runtime_error("Не удалось вычислить SHA-256.");
    }

    return QByteArray(
               reinterpret_cast<const char *>(digest),
               static_cast<qsizetype>(digestLength))
        .toHex();
}

QByteArray readAllOrThrow(const QString &path,
                          const QString &description)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error(
            QString("Не удалось прочитать %1.")
                .arg(description)
                .toStdString());

    const QByteArray data = file.readAll();
    if (file.error() != QFile::NoError)
        throw std::runtime_error(
            QString("Ошибка чтения %1.")
                .arg(description)
                .toStdString());

    return data;
}

bool hasDuplicatePolicyNames(const QVector<Policy> &policies)
{
    for (qsizetype i = 0; i < policies.size(); ++i) {
        const QString left = policies.at(i).name.trimmed().toCaseFolded();

        for (qsizetype j = i + 1; j < policies.size(); ++j) {
            if (left == policies.at(j).name.trimmed().toCaseFolded())
                return true;
        }
    }

    return false;
}
}

PolicyManager::PolicyManager(QString basePoliciesPath,
                             QString customPoliciesPath)
    : m_basePoliciesPath(std::move(basePoliciesPath)),
      m_customPoliciesPath(std::move(customPoliciesPath))
{
}

QString PolicyManager::normalizedName(const QString &name)
{
    return name.trimmed().toCaseFolded();
}

QVector<Policy> PolicyManager::parsePolicies(const QByteArray &data)
{
    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(data, &parseError);

    if (parseError.error != QJsonParseError::NoError) {
        throw std::runtime_error(
            QString("Некорректный JSON политик: %1.")
                .arg(parseError.errorString())
                .toStdString());
    }

    QJsonArray policyArray;

    if (document.isArray()) {
        policyArray = document.array();
    } else if (document.isObject()) {
        const QJsonObject root = document.object();
        const QJsonValue policiesValue = root.value("policies");

        if (!policiesValue.isArray()) {
            throw std::runtime_error(
                "JSON политик должен содержать массив «policies».");
        }

        policyArray = policiesValue.toArray();
    } else {
        throw std::runtime_error(
            "Файл политик должен содержать JSON-массив или объект.");
    }

    QVector<Policy> policies;
    policies.reserve(policyArray.size());

    for (const QJsonValue &value : policyArray) {
        if (!value.isObject())
            throw std::runtime_error("Запись политики должна быть объектом.");

        const QJsonObject object = value.toObject();
        const QString name = object.value("name").toString().trimmed();
        const QJsonValue rulesValue = object.value("rules");

        if (name.isEmpty() || !rulesValue.isObject()) {
            throw std::runtime_error(
                "В записи политики должны быть название и объект «rules».");
        }

        Policy policy;
        policy.name = name;
        policy.rules = rulesValue.toObject();
        policies.append(policy);
    }

    if (hasDuplicatePolicyNames(policies))
        throw std::runtime_error("Обнаружены политики с одинаковыми названиями.");

    return policies;
}

QVector<Policy> PolicyManager::readPolicies(const QString &path,
                                            bool fileRequired)
{
    if (!QFile::exists(path)) {
        if (fileRequired) {
            throw std::runtime_error(
                QString("Файл политик не найден: %1.")
                    .arg(path)
                    .toStdString());
        }
        return {};
    }

    return parsePolicies(readAllOrThrow(path, "файл политик"));
}

void PolicyManager::load()
{
    m_integrityFailureDetected = false;
    m_policies.clear();

    const QVector<Policy> basePolicies =
        readPolicies(m_basePoliciesPath, true);

    QVector<PolicyEntry> baseEntries;
    baseEntries.reserve(basePolicies.size());

    for (const Policy &policy : basePolicies)
        baseEntries.append(PolicyEntry{policy, false});

    m_policies = baseEntries;

    const QString signaturePath = m_customPoliciesPath + ".sig";

    // Для новой установки создаём пустой файл пользовательских политик
    // и соответствующую ему контрольную сумму.
    if (!QFile::exists(m_customPoliciesPath)) {
        saveCustomPolicies();
        return;
    }

    bool customFileIsValid = false;
    QVector<Policy> customPolicies;

    try {
        const QByteArray customData =
            readAllOrThrow(m_customPoliciesPath,
                           "файл пользовательских политик");

        const QByteArray storedSignature =
            readAllOrThrow(signaturePath,
                           "подпись файла пользовательских политик")
                .trimmed()
                .toLower();

        const QByteArray currentSignature = sha256Hex(customData);

        if (storedSignature.isEmpty() ||
            storedSignature != currentSignature) {
            customFileIsValid = false;
        } else {
            customPolicies = parsePolicies(customData);

            for (const Policy &customPolicy : customPolicies) {
                const QString customName =
                    normalizedName(customPolicy.name);

                for (const Policy &basePolicy : basePolicies) {
                    if (customName == normalizedName(basePolicy.name)) {
                        throw std::runtime_error(
                            "Пользовательская политика совпадает с базовой.");
                    }
                }
            }

            customFileIsValid = true;
        }
    } catch (...) {
        customFileIsValid = false;
    }

    if (!customFileIsValid) {
        m_integrityFailureDetected = true;
        m_policies = baseEntries;

        // SHA-256 рядом с JSON обнаруживает изменение файла, если файл
        // подписи остаётся доверенным. Сам по себе он не защищает от
        // злоумышленника, который может изменить оба файла.
        try {
            saveCustomPolicies();
        } catch (...) {
            // В этой сессии продолжаем работу только с базовыми политиками.
        }

        return;
    }

    for (const Policy &policy : customPolicies)
        m_policies.append(PolicyEntry{policy, true});
}

QVector<PolicyEntry> PolicyManager::policies() const
{
    return m_policies;
}

std::optional<PolicyEntry> PolicyManager::find(const QString &name) const
{
    const QString wantedName = normalizedName(name);

    for (const PolicyEntry &entry : m_policies) {
        if (normalizedName(entry.policy.name) == wantedName)
            return entry;
    }

    return std::nullopt;
}

void PolicyManager::saveCustomPolicies() const
{
    QJsonArray policyArray;

    for (const PolicyEntry &entry : m_policies) {
        if (!entry.custom)
            continue;

        QJsonObject policyObject;
        policyObject.insert("name", entry.policy.name);
        policyObject.insert("rules", entry.policy.rules);
        policyArray.append(policyObject);
    }

    QJsonObject root;
    root.insert("policies", policyArray);

    const QByteArray jsonData =
        QJsonDocument(root).toJson(QJsonDocument::Indented);
    const QByteArray signature = sha256Hex(jsonData) + '\n';

    const QFileInfo jsonInfo(m_customPoliciesPath);
    if (!QDir().mkpath(jsonInfo.absolutePath())) {
        throw std::runtime_error(
            "Не удалось создать каталог пользовательских политик.");
    }

    QSaveFile jsonFile(m_customPoliciesPath);
    if (!jsonFile.open(QIODevice::WriteOnly) ||
        jsonFile.write(jsonData) != jsonData.size() ||
        !jsonFile.commit()) {
        jsonFile.cancelWriting();
        throw std::runtime_error(
            "Не удалось сохранить пользовательские политики.");
    }

    QSaveFile signatureFile(m_customPoliciesPath + ".sig");
    if (!signatureFile.open(QIODevice::WriteOnly) ||
        signatureFile.write(signature) != signature.size() ||
        !signatureFile.commit()) {
        signatureFile.cancelWriting();
        throw std::runtime_error(
            "Не удалось сохранить подпись пользовательских политик.");
    }
}

Policy PolicyManager::createCustom(const Policy &policy)
{
    Policy normalizedPolicy = policy;
    normalizedPolicy.name = normalizedPolicy.name.trimmed();

    if (normalizedPolicy.name.isEmpty())
        throw std::runtime_error("Название политики не может быть пустым.");

    if (normalizedPolicy.rules.isEmpty())
        throw std::runtime_error("Укажите параметры политики.");

    if (find(normalizedPolicy.name))
        throw std::runtime_error(
            "Политика с таким названием уже существует.");

    m_policies.append(PolicyEntry{normalizedPolicy, true});

    try {
        saveCustomPolicies();
    } catch (...) {
        m_policies.removeLast();
        throw;
    }

    return normalizedPolicy;
}

void PolicyManager::removeCustom(const QString &name)
{
    const QString wantedName = normalizedName(name);

    for (qsizetype index = 0; index < m_policies.size(); ++index) {
        const PolicyEntry entry = m_policies.at(index);

        if (!entry.custom ||
            normalizedName(entry.policy.name) != wantedName) {
            continue;
        }

        m_policies.removeAt(index);

        try {
            saveCustomPolicies();
        } catch (...) {
            m_policies.insert(index, entry);
            throw;
        }

        return;
    }

    throw std::runtime_error(
        "Пользовательская политика не найдена.");
}

bool PolicyManager::integrityFailureDetected() const
{
    return m_integrityFailureDetected;
}
