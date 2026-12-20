#include "storage.h"

#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUuid>
#include <QtEndian>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <stdexcept>
#include <utility>

using namespace std;

namespace {
const QByteArray RecordsMagic("TZREC001", 8);
constexpr quint32 MaxRecordSize = 1024 * 1024;
constexpr int MaxBackupCount = 10;
atomic<quint64> backupSequence{0};

QRegularExpression backupPattern(const QString &fileName)
{
    return QRegularExpression(
        QStringLiteral("^%1\\.\\d{8}_\\d{6}_\\d{3}_\\d{6}\\.bak$")
            .arg(QRegularExpression::escape(fileName)));
}

QRegularExpression anyRecordsBackupPattern()
{
    return QRegularExpression(
        QStringLiteral(
            "^records(?:_[0-9A-Fa-f-]{36})?\\.bin"
            "\\.\\d{8}_\\d{6}_\\d{3}_\\d{6}\\.bak$"));
}

QFileInfoList matchingBackups(const QString &directoryPath,
                              const QString &fileName)
{
    const QFileInfoList entries = QDir(directoryPath).entryInfoList(
        QDir::Files | QDir::NoDotAndDotDot,
        QDir::NoSort);

    const QRegularExpression pattern = backupPattern(fileName);
    QFileInfoList matches;

    for (const QFileInfo &entry : entries) {
        if (pattern.match(entry.fileName()).hasMatch())
            matches.append(entry);
    }

    return matches;
}

QString latestBackupPath(const QString &directoryPath,
                         const QString &fileName)
{
    const QFileInfoList backups = matchingBackups(directoryPath, fileName);
    if (backups.isEmpty())
        return {};

    QFileInfo latest = backups.first();

    for (const QFileInfo &candidate : backups) {
        const QDateTime candidateTime = candidate.lastModified();
        const QDateTime latestTime = latest.lastModified();

        if (candidateTime > latestTime ||
            (candidateTime == latestTime &&
             candidate.fileName() > latest.fileName())) {
            latest = candidate;
        }
    }

    return latest.absoluteFilePath();
}

void rotateBackups(const QString &directoryPath, const QString &fileName)
{
    QFileInfoList backups = matchingBackups(directoryPath, fileName);
    if (backups.size() <= MaxBackupCount)
        return;

    sort(backups.begin(), backups.end(),
              [](const QFileInfo &left, const QFileInfo &right) {
        if (left.lastModified() != right.lastModified())
            return left.lastModified() < right.lastModified();
        return left.fileName() < right.fileName();
    });

    const int excess = backups.size() - MaxBackupCount;
    for (int index = 0; index < excess; ++index)
        QFile::remove(backups.at(index).absoluteFilePath());
}

bool samePolicyName(const QString &left, const QString &right)
{
    return left.trimmed().compare(
               right.trimmed(),
               Qt::CaseInsensitive) == 0;
}

QByteArray encodeRecord(const Record &record)
{
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_6_0);

    out << record.key
        << record.label
        << record.policyName
        << QJsonDocument(record.policyParams).toJson(QJsonDocument::Compact)
        << qint32(record.length)
        << qint32(record.classMask)
        << record.entropyBits
        << qint32(record.score)
        << record.compliant
        << record.advice
        << record.checkedAt;

    if (out.status() != QDataStream::Ok)
        throw runtime_error("Не удалось подготовить запись.");

    return bytes;
}

Record decodeRecord(const QByteArray &bytes)
{
    Record record;
    QByteArray params;
    qint32 length = 0;
    qint32 mask = 0;
    qint32 score = 0;

    QDataStream in(bytes);
    in.setVersion(QDataStream::Qt_6_0);

    in >> record.key
       >> record.label
       >> record.policyName
       >> params
       >> length
       >> mask
       >> record.entropyBits
       >> score
       >> record.compliant
       >> record.advice
       >> record.checkedAt;

    const QJsonDocument paramsDocument = QJsonDocument::fromJson(params);

    bool emptyAdvice = false;
    for (const QString &item : record.advice) {
        if (item.trimmed().isEmpty()) {
            emptyAdvice = true;
            break;
        }
    }

    if (in.status() != QDataStream::Ok ||
        !in.atEnd() ||
        record.key.isEmpty() ||
        record.label.trimmed().isEmpty() ||
        record.policyName.isEmpty() ||
        !paramsDocument.isObject() ||
        record.checkedAt.isNull() ||
        length < 0 ||
        mask < 0 || mask > 15 ||
        score < 1 || score > 100 ||
        !isfinite(record.entropyBits) ||
        record.entropyBits < 0.0 ||
        emptyAdvice) {
        throw runtime_error("Файл записей имеет неверный формат.");
    }

    record.policyParams = paramsDocument.object();
    record.length = length;
    record.classMask = mask;
    record.score = score;
    return record;
}
}

Storage::Storage(QString directory)
    : m_directory(move(directory))
{
}

void Storage::initialize()
{
    if (!QDir().mkpath(m_directory))
        throw runtime_error("Не удалось создать каталог данных.");
}

QString Storage::recordsPathForAccount(const QString &accountKey) const
{
    const QUuid key(accountKey);
    if (key.isNull())
        throw runtime_error("Не удалось открыть данные учётной записи.");

    const QString safeKey =
        key.toString(QUuid::WithoutBraces).toLower();
    return m_directory + "/records_" + safeKey + ".bin";
}

QString Storage::noncompliantPathForAccount(const QString &accountKey) const
{
    //используем тот же проверенный UUID, что и для исходной истории
    const QString recordsName = QFileInfo(
        recordsPathForAccount(accountKey)).fileName();
    return m_directory + "/noncompliant_" +
        recordsName.mid(QStringLiteral("records_").size());
}

void Storage::activateAccount(const QString &accountKey)
{
    m_accountKey =
        QUuid(accountKey).toString(QUuid::WithoutBraces).toLower();

    if (QUuid(m_accountKey).isNull())
        throw runtime_error("Не удалось открыть данные учётной записи.");

    m_recordsPath = recordsPathForAccount(m_accountKey);

    if (!QFile::exists(m_recordsPath)) {
        const QString markerPath = m_directory + "/legacy-imported";
        const QString legacyPath = m_directory + "/records.bin";

        if (!QFile::exists(markerPath) && QFile::exists(legacyPath)) {
            validateRecordsFile(legacyPath);

            QFile source(legacyPath);
            if (!source.open(QIODevice::ReadOnly))
                throw runtime_error("Не удалось прочитать старые записи.");

            QSaveFile destination(m_recordsPath);
            if (!destination.open(QIODevice::WriteOnly))
                throw runtime_error(
                    "Не удалось создать историю учётной записи.");

            const QByteArray data = source.readAll();
            if (source.error() != QFile::NoError ||
                destination.write(data) != data.size() ||
                !destination.commit()) {
                destination.cancelWriting();
                throw runtime_error("Не удалось перенести старые записи.");
            }
        } else {
            QSaveFile file(m_recordsPath);
            if (!file.open(QIODevice::WriteOnly))
                throw runtime_error(
                    "Не удалось создать историю учётной записи.");

            writeHeader(file);
            if (!file.commit())
                throw runtime_error(
                    "Не удалось создать историю учётной записи.");
        }

        if (!QFile::exists(markerPath)) {
            QSaveFile marker(markerPath);
            if (!marker.open(QIODevice::WriteOnly) ||
                marker.write("done") != 4 ||
                !marker.commit()) {
                throw runtime_error(
                    "Не удалось завершить перенос истории.");
            }
        }
    }

    validateRecordsFile(m_recordsPath);
}

void Storage::deleteAccountData(const QString &accountKey)
{
    const QString accountRecordsPath = recordsPathForAccount(accountKey);
    const QString fileName = QFileInfo(accountRecordsPath).fileName();
    const QString selectionPath = noncompliantPathForAccount(accountKey);
    const QString backupsDirectory = m_directory + "/backups";

    if (QFile::exists(accountRecordsPath) &&
        !QFile::remove(accountRecordsPath)) {
        throw runtime_error(
            "Не удалось удалить историю учётной записи.");
    }

    if (QFile::exists(selectionPath) &&
        !QFile::remove(selectionPath)) {
        throw runtime_error(
            "Не удалось удалить второй файл учётной записи.");
    }

    const QFileInfoList backups =
        matchingBackups(backupsDirectory, fileName);

    for (const QFileInfo &backup : backups) {
        if (!QFile::remove(backup.absoluteFilePath())) {
            throw runtime_error(
                "Не удалось удалить резервные копии учётной записи.");
        }
    }

    const QString normalizedKey =
        QUuid(accountKey).toString(QUuid::WithoutBraces).toLower();

    if (m_accountKey == normalizedKey) {
        m_accountKey.clear();
        m_recordsPath.clear();
    }
}

void Storage::writeHeader(QIODevice &file)
{
    if (file.write(RecordsMagic) != RecordsMagic.size())
        throw runtime_error("Не удалось записать заголовок файла.");
}

void Storage::checkHeader(QFile &file)
{
    if (file.read(RecordsMagic.size()) != RecordsMagic)
        throw runtime_error("Файл записей имеет неверный формат.");
}

bool Storage::readRecord(QFile &file, Record &record)
{
    //пустое чтение допустимо только в конце исправного файла
    if (file.error() != QFile::NoError)
        throw runtime_error("Не удалось прочитать файл записей.");

    if (file.atEnd())
        return false;

    const QByteArray prefix = file.read(4);
    if (prefix.size() != 4)
        throw runtime_error("Файл записей повреждён.");

    const quint32 size = qFromLittleEndian<quint32>(
        reinterpret_cast<const uchar *>(prefix.constData()));

    if (size == 0 || size > MaxRecordSize)
        throw runtime_error("Файл записей повреждён.");

    const QByteArray payload = file.read(static_cast<qint64>(size));
    if (payload.size() != static_cast<qsizetype>(size))
        throw runtime_error("Файл записей повреждён.");

    record = decodeRecord(payload);
    return true;
}

void Storage::writeRecord(QIODevice &file, const Record &record)
{
    const QByteArray payload = encodeRecord(record);
    if (payload.isEmpty() ||
        payload.size() > static_cast<qsizetype>(MaxRecordSize)) {
        throw runtime_error("Размер записи превышает допустимый.");
    }

    const quint32 size =
        qToLittleEndian(static_cast<quint32>(payload.size()));

    if (file.write(reinterpret_cast<const char *>(&size), 4) != 4 ||
        file.write(payload) != payload.size()) {
        throw runtime_error("Не удалось записать запись.");
    }
}

void Storage::validateRecordsFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw runtime_error("Не удалось открыть файл записей.");

    checkHeader(file);

    Record record;
    while (readRecord(file, record)) {}
}

bool Storage::containsPolicyInFile(const QString &path,
                                   const QString &policyName)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw runtime_error("Не удалось прочитать файл истории.");

    checkHeader(file);

    bool found = false;
    Record record;

    while (readRecord(file, record)) {
        if (samePolicyName(record.policyName, policyName))
            found = true;
    }

    return found;
}

void Storage::removePolicyFromFile(const QString &path,
                                   const QString &policyName)
{
    QFile source(path);
    if (!source.open(QIODevice::ReadOnly))
        throw runtime_error("Не удалось открыть файл истории.");

    checkHeader(source);

    QSaveFile destination(path);
    if (!destination.open(QIODevice::WriteOnly))
        throw runtime_error("Не удалось обновить файл истории.");

    try {
        writeHeader(destination);

        Record record;
        while (readRecord(source, record)) {
            if (!samePolicyName(record.policyName, policyName))
                writeRecord(destination, record);
        }

        if (!destination.commit())
            throw runtime_error("Не удалось сохранить файл истории.");
    } catch (...) {
        destination.cancelWriting();
        throw;
    }
}

QVector<Record> Storage::all() const
{
    if (m_recordsPath.isEmpty())
        throw runtime_error("Сначала войдите в учётную запись.");

    return readAllFromFile(m_recordsPath);
}

QVector<Record> Storage::readAllFromFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw runtime_error("Не удалось открыть файл записей.");

    checkHeader(file);

    QVector<Record> records;
    Record record;
    while (readRecord(file, record))
        records.append(record);

    return records;
}

optional<Record> Storage::find(const QString &key) const
{
    if (m_recordsPath.isEmpty())
        throw runtime_error("Сначала войдите в учётную запись.");

    QFile file(m_recordsPath);
    if (!file.open(QIODevice::ReadOnly))
        throw runtime_error("Не удалось открыть историю проверок.");

    checkHeader(file);

    Record record;
    while (readRecord(file, record)) {
        if (record.key == key)
            return record;
    }

    return nullopt;
}

void Storage::makeBackup(const QString &path) const
{
    if (!QFile::exists(path))
        return;

    const QString backupsDirectory = m_directory + "/backups";
    if (!QDir().mkpath(backupsDirectory))
        throw runtime_error("Не удалось создать каталог резервных копий.");

    const QString fileName = QFileInfo(path).fileName();
    const QString timestamp =
        QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss_zzz");
    const QString sequence =
        QString::number(++backupSequence).rightJustified(6, '0');

    const QString backupPath =
        backupsDirectory + "/" + fileName + "." +
        timestamp + "_" + sequence + ".bak";

    if (!QFile::copy(path, backupPath))
        throw runtime_error("Не удалось создать резервную копию.");

    rotateBackups(backupsDirectory, fileName);
}

void Storage::rewriteFile(
    const QString &path,
    const function<void(QFile &, QSaveFile &)> &operation)
{
    //сначала создаём резервную копию, QSaveFile пишет во временный файл, commit() заменяет оригинал только после успешной записи
    makeBackup(path);

    QFile source(path);
    if (!source.open(QIODevice::ReadOnly))
        throw runtime_error("Не удалось открыть историю проверок.");

    checkHeader(source);

    QSaveFile destination(path);
    if (!destination.open(QIODevice::WriteOnly))
        throw runtime_error("Не удалось обновить историю проверок.");

    try {
        writeHeader(destination);
        operation(source, destination);

        if (!destination.commit())
            throw runtime_error("Не удалось сохранить историю проверок.");
    } catch (...) {
        destination.cancelWriting();
        throw;
    }
}

void Storage::rewrite(
    const function<void(QFile &, QSaveFile &)> &operation)
{
    if (m_recordsPath.isEmpty())
        throw runtime_error("Сначала войдите в учётную запись.");

    rewriteFile(m_recordsPath, operation);
}

void Storage::add(const Record &record)
{
    if (record.key.isEmpty())
        throw runtime_error("Не задан ключ записи.");

    if (record.label.trimmed().isEmpty() ||
        record.label.trimmed().size() > 64) {
        throw runtime_error("Логин должен содержать от 1 до 64 символов.");
    }

    if (find(record.key))
        throw runtime_error("Запись с таким ключом уже существует.");

    rewrite([&record](QFile &source, QSaveFile &destination) {
        Record current;
        while (readRecord(source, current))
            writeRecord(destination, current);

        writeRecord(destination, record);
    });
}

void Storage::remove(const QString &key)
{
    if (key.isEmpty() || !find(key))
        throw runtime_error("Запись не найдена.");

    rewrite([&key](QFile &source, QSaveFile &destination) {
        Record current;

        while (readRecord(source, current)) {
            if (current.key != key)
                writeRecord(destination, current);
        }
    });
}

void Storage::updateLabel(const QString &key, const QString &newLabel)
{
    const QString label = newLabel.trimmed();

    if (m_recordsPath.isEmpty())
        throw runtime_error("Сначала войдите в учётную запись.");

    if (key.isEmpty())
        throw runtime_error("Запись не выбрана.");

    if (label.isEmpty() || label.size() > 64)
        throw runtime_error("Логин должен содержать от 1 до 64 символов.");

    //переписываем запись за записью без вспомогательного массива, UUID остаётся прежним, остальные поля не изменяются
    rewrite([&key, &label](QFile &source, QSaveFile &destination) {
        bool found = false;
        Record current;
        while (readRecord(source, current)) {
            if (current.key == key) {
                if (found)
                    throw runtime_error("Обнаружен повторяющийся ключ.");

                current.label = label;
                found = true;
            }

            writeRecord(destination, current);
        }

        //при отсутствии ключа отменяем замену исходного файла
        if (!found)
            throw runtime_error("Запись не найдена.");
    });
}

qsizetype Storage::searchByLogin(
    const QString &login,
    const function<void(const Record &)> &onMatch) const
{
    if (m_recordsPath.isEmpty())
        throw runtime_error("Сначала войдите в учётную запись.");

    const QString trimmed = login.trimmed();
    if (trimmed.isEmpty() || trimmed.size() > 64)
        throw runtime_error("Укажите логин для поиска.");

    const QString key = trimmed.toCaseFolded();

    if (!onMatch)
        throw runtime_error("Не задан обработчик результатов поиска.");

    QFile source(m_recordsPath);
    if (!source.open(QIODevice::ReadOnly))
        throw runtime_error("Не удалось открыть историю проверок.");

    checkHeader(source);

    /* сравниваем полный логин без учёта регистра
    в памяти находится только одна запись, совпадения сразу передаются обработчику 
    повторные логины допустимы */
    qsizetype count = 0;
    Record current;
    while (readRecord(source, current)) {
        if (current.label.trimmed().toCaseFolded() == key) {
            onMatch(current);
            ++count;
        }
    }

    return count;
}

qsizetype Storage::createNoncompliantFile() const
{
    if (m_recordsPath.isEmpty())
        throw runtime_error("Сначала войдите в учётную запись.");

    QFile source(m_recordsPath);
    if (!source.open(QIODevice::ReadOnly))
        throw runtime_error("Не удалось открыть исходный файл.");

    checkHeader(source);

    QSaveFile destination(noncompliantPathForAccount(m_accountKey));
    if (!destination.open(QIODevice::WriteOnly))
        throw runtime_error("Не удалось создать второй файл.");

    /* исходный файл открыт только для чтения
    Во второй файл записываем только неподходящие под политику пароли
    формат записей совпадает с форматом исходного файла */
    qsizetype count = 0;

    try {
        writeHeader(destination);

        Record current;
        while (readRecord(source, current)) {
            if (!current.compliant) {
                writeRecord(destination, current);
                ++count;
            }
        }

        //даже при отсутствии совпадений создаётся корректный пустой файл, при ошибке старая версия второго файла сохраняется
        if (!destination.commit())
            throw runtime_error("Не удалось сохранить второй файл.");
    } catch (...) {
        destination.cancelWriting();
        throw;
    }

    return count;
}

QVector<Record> Storage::readNoncompliantFile() const
{
    if (m_recordsPath.isEmpty())
        throw runtime_error("Сначала войдите в учётную запись.");

    const QString path = noncompliantPathForAccount(m_accountKey);
    if (!QFile::exists(path))
        throw runtime_error("Второй файл ещё не сформирован.");

    //открываем именно ранее сформированный бинарный файл, а не повторно выполняем отбор по исходному
    return readAllFromFile(path);
}

void Storage::removeRecordsByPolicy(const QString &policyName)
{
    const QString targetName = policyName.trimmed();
    if (targetName.isEmpty())
        throw runtime_error("Название политики не задано.");

    const QDir dataDirectory(m_directory);
    QStringList historyFileNames =
        dataDirectory.entryList(
            QStringList{"records_*.bin", "noncompliant_*.bin"},
            QDir::Files | QDir::NoDotAndDotDot,
            QDir::Name);

    const QString legacyFileName = "records.bin";
    if (QFile::exists(dataDirectory.filePath(legacyFileName)))
        historyFileNames.append(legacyFileName);

    QStringList historyFilesToRewrite;

    for (const QString &fileName : historyFileNames) {
        const QString path = dataDirectory.filePath(fileName);

        if (containsPolicyInFile(path, targetName))
            historyFilesToRewrite.append(path);
    }

    const QString backupsDirectory =
        dataDirectory.filePath("backups");
    const QFileInfoList backupEntries =
        QDir(backupsDirectory).entryInfoList(
            QDir::Files | QDir::NoDotAndDotDot,
            QDir::Name);

    const QRegularExpression backupNamePattern =
        anyRecordsBackupPattern();

    QStringList backupFilesToRewrite;

    for (const QFileInfo &entry : backupEntries) {
        if (!backupNamePattern.match(entry.fileName()).hasMatch())
            continue;

        if (containsPolicyInFile(entry.absoluteFilePath(), targetName))
            backupFilesToRewrite.append(entry.absoluteFilePath());
    }

    for (const QString &path : historyFilesToRewrite)
        removePolicyFromFile(path, targetName);

    for (const QString &path : backupFilesToRewrite)
        removePolicyFromFile(path, targetName);
}

void Storage::backupAll() const
{
    if (m_recordsPath.isEmpty())
        throw runtime_error("Сначала войдите в учётную запись.");

    makeBackup(m_recordsPath);
}

void Storage::restoreFile(const QString &target,
                          const QString &backup)
{
    validateRecordsFile(backup);
    makeBackup(target);

    QFile source(backup);
    if (!source.open(QIODevice::ReadOnly))
        throw runtime_error("Не удалось открыть резервную копию.");

    QSaveFile destination(target);
    if (!destination.open(QIODevice::WriteOnly))
        throw runtime_error("Не удалось восстановить файл.");

    try {
        while (!source.atEnd()) {
            const QByteArray chunk = source.read(64 * 1024);

            if (chunk.isEmpty() && source.error() != QFile::NoError)
                throw runtime_error(
                    "Не удалось прочитать резервную копию.");

            if (destination.write(chunk) != chunk.size())
                throw runtime_error(
                    "Не удалось записать восстановленный файл.");
        }

        if (!destination.commit())
            throw runtime_error(
                "Не удалось завершить восстановление файла.");
    } catch (...) {
        destination.cancelWriting();
        throw;
    }
}

QStringList Storage::restoreLatestBackup()
{
    if (m_recordsPath.isEmpty())
        throw runtime_error("Сначала войдите в учётную запись.");

    const QString backupPath = latestBackupPath(
        m_directory + "/backups",
        QFileInfo(m_recordsPath).fileName());

    if (backupPath.isEmpty())
        throw runtime_error("Резервная копия не найдена.");

    validateRecordsFile(backupPath);
    restoreFile(m_recordsPath, backupPath);
    return {QFileInfo(m_recordsPath).fileName()};
}
