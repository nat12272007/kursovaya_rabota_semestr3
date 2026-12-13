#include "policymanager.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>

#include <stdexcept>
#include <utility>

namespace {

QString signaturePathFor(const QString &customPoliciesPath)
{
    return customPoliciesPath + ".sig";
}

QByteArray signatureFor(const QByteArray &data)
{
    return QCryptographicHash::hash(
               data,
               QCryptographicHash::Sha256)
        .toHex();
}

void writeAtomically(const QString &path, const QByteArray &data)
{
    QSaveFile file(path);

    if (!file.open(QIODevice::WriteOnly))
        throw std::runtime_error("Не удалось сохранить файл политик.");

    if (file.write(data) != data.size() || !file.commit())
        throw std::runtime_error("Не удалось сохранить файл политик.");
}

QByteArray readFile(const QString &path, const char *errorMessage)
{
    QFile file(path);

    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error(errorMessage);

    return file.readAll();
}

} // namespace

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

    if (parseError.error != QJsonParseError::NoError ||
        !document.isObject()) {
        throw std::runtime_error("Файл политик имеет неверный формат.");
    }

    const QJsonValue policiesValue =
        document.object().value("policies");

    if (!policiesValue.isArray())
        throw std::runtime_error("Файл политик имеет неверный формат.");

    const QJsonArray array = policiesValue.toArray();

    QVector<Policy> result;
    result.reserve(array.size());

    for (const QJsonValue &value : array) {
        if (!value.isObject())
            throw std::runtime_error("Файл политик имеет неверный формат.");

        const QJsonObject object = value.toObject();

        Policy policy;
        policy.name = object.value("name").toString().trimmed();
        policy.rules = object.value("rules").toObject();

        if (policy.name.isEmpty() || policy.rules.isEmpty())
            throw std::runtime_error("В файле найдена некорректная политика.");

        result.append(policy);
    }

    return result;
}

QVector<Policy> PolicyManager::readPolicies(const QString &path,
                                            bool fileRequired)
{
    if (!QFile::exists(path)) {
        if (fileRequired)
            throw std::runtime_error("Файл базовых политик не найден.");

        return {};
    }

    const QByteArray data =
        readFile(path, "Не удалось открыть файл политик.");

    return parsePolicies(data);
}

void PolicyManager::load()
{
    m_integrityFailureDetected = false;

    QVector<PolicyEntry> loaded;

    const QVector<Policy> base =
        readPolicies(m_basePoliciesPath, true);

    for (const Policy &policy : base)
        loaded.append({policy, false});

    const QString signaturePath =
        signaturePathFor(m_customPoliciesPath);

    // Подпись есть, а файла политик нет: обнаружено удаление файла.
    if (!QFile::exists(m_customPoliciesPath)) {
        if (QFile::exists(signaturePath))
            m_integrityFailureDetected = true;

        m_policies = loaded;
        return;
    }

    QByteArray customData;

    try {
        customData = readFile(
            m_customPoliciesPath,
            "Не удалось открыть файл пользовательских политик.");
    } catch (...) {
        m_integrityFailureDetected = true;
        m_policies = loaded;
        return;
    }

    QVector<Policy> custom;

    try {
        custom = parsePolicies(customData);
    } catch (...) {
        // Некорректный JSON не загружаем; пользователь сможет увидеть
        // предупреждение, а приложение продолжит работу с базовыми правилами.
        m_integrityFailureDetected = true;
        m_policies = loaded;
        return;
    }

    if (!QFile::exists(signaturePath)) {
        // При первом запуске новой версии контрольного файла ещё нет.
        // Создаём его только для корректного JSON.
        try {
            writeAtomically(
                signaturePath,
                signatureFor(customData) + '\n');
        } catch (...) {
            m_integrityFailureDetected = true;
            m_policies = loaded;
            return;
        }
    } else {
        QByteArray storedSignature;

        try {
            storedSignature = readFile(
                signaturePath,
                "Не удалось открыть файл проверки целостности.");
        } catch (...) {
            m_integrityFailureDetected = true;
            m_policies = loaded;
            return;
        }

        storedSignature = storedSignature.trimmed();
        const QByteArray actualSignature = signatureFor(customData);

        if (storedSignature != actualSignature) {
            m_integrityFailureDetected = true;
            m_policies = loaded;
            return;
        }
    }

    for (const Policy &policy : custom) {
        const QString normalized = normalizedName(policy.name);

        for (const PolicyEntry &entry : loaded) {
            if (normalizedName(entry.policy.name) == normalized) {
                throw std::runtime_error(
                    "Названия пользовательских и базовых политик "
                    "должны различаться.");
            }
        }

        loaded.append({policy, true});
    }

    m_policies = loaded;
}

QVector<PolicyEntry> PolicyManager::policies() const
{
    return m_policies;
}

std::optional<PolicyEntry> PolicyManager::find(const QString &name) const
{
    const QString normalized = normalizedName(name);

    for (const PolicyEntry &entry : m_policies) {
        if (normalizedName(entry.policy.name) == normalized)
            return entry;
    }

    return std::nullopt;
}

void PolicyManager::saveCustomPolicies() const
{
    QJsonArray array;

    for (const PolicyEntry &entry : m_policies) {
        if (!entry.custom)
            continue;

        array.append(QJsonObject{
            {"name", entry.policy.name},
            {"rules", entry.policy.rules}
        });
    }

    const QJsonObject root{
        {"policies", array}
    };

    const QByteArray data =
        QJsonDocument(root).toJson(QJsonDocument::Indented);
    const QByteArray signature =
        signatureFor(data) + '\n';

    const bool hadPreviousFile =
        QFile::exists(m_customPoliciesPath);

    QByteArray previousData;

    if (hadPreviousFile) {
        previousData = readFile(
            m_customPoliciesPath,
            "Не удалось прочитать предыдущий файл политик.");
    }

    writeAtomically(m_customPoliciesPath, data);

    try {
        writeAtomically(
            signaturePathFor(m_customPoliciesPath),
            signature);
    } catch (...) {
        // Если не удалось записать новую контрольную сумму,
        // стараемся вернуть прежний JSON-файл.
        try {
            if (hadPreviousFile) {
                writeAtomically(m_customPoliciesPath, previousData);
            } else {
                QFile::remove(m_customPoliciesPath);
            }
        } catch (...) {
            // При невозможности отката следующий запуск обнаружит
            // несовпадение JSON и контрольной суммы.
        }

        throw;
    }
}

Policy PolicyManager::createCustom(const Policy &source)
{
    Policy policy = source;
    policy.name = policy.name.trimmed();

    if (policy.name.isEmpty())
        throw std::runtime_error("Введите название политики.");

    if (policy.name.size() > 64)
        throw std::runtime_error("Название политики слишком длинное.");

    if (policy.rules.isEmpty())
        throw std::runtime_error("Параметры политики не заданы.");

    if (find(policy.name))
        throw std::runtime_error(
            "Политика с таким названием уже существует.");

    m_policies.append({policy, true});

    try {
        saveCustomPolicies();
    } catch (...) {
        m_policies.removeLast();
        throw;
    }

    return policy;
}

void PolicyManager::removeCustom(const QString &name)
{
    const QString normalized = normalizedName(name);

    for (qsizetype index = 0; index < m_policies.size(); ++index) {
        if (normalizedName(m_policies.at(index).policy.name) != normalized)
            continue;

        if (!m_policies.at(index).custom)
            throw std::runtime_error("Базовую политику нельзя удалить.");

        const PolicyEntry removed = m_policies.at(index);
        m_policies.removeAt(index);

        try {
            saveCustomPolicies();
        } catch (...) {
            m_policies.insert(index, removed);
            throw;
        }

        return;
    }

    throw std::runtime_error("Политика не найдена.");
}

bool PolicyManager::integrityFailureDetected() const
{
    return m_integrityFailureDetected;
}
