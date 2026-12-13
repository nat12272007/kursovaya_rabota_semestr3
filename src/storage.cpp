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

namespace {
const QByteArray RecordsMagic("TZREC001", 8);
constexpr quint32 MaxRecordSize = 1024 * 1024;
constexpr int MaxBackupCount = 10;
std::atomic<quint64> backupSequence{0};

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

    std::sort(backups.begin(), backups.end(),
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
        throw std::runtime_error("Не удалось подготовить запись.");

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
        !std::isfinite(record.entropyBits) ||
        record.entropyBits < 0.0 ||
        emptyAdvice) {
        throw std::runtime_error("Файл записей имеет неверный формат.");
    }

    record.policyParams = paramsDocument.object();
    record.length = length;
    record.classMask = mask;
    record.score = score;
    return record;
}
}

Storage::Storage(QString directory)
    : m_directory(std::move(directory))
{
}

void Storage::initialize()
{
    if (!QDir().mkpath(m_directory))
        throw std::runtime_error("Не удалось создать каталог данных.");
}

QString Storage::recordsPathForAccount(const QString &accountKey) const
{
    const QUuid key(accountKey);
    if (key.isNull())
        throw std::runtime_error("Не удалось открыть данные учётной записи.");

    const QString safeKey =
        key.toString(QUuid::WithoutBraces).toLower();
    return m_directory + "/records_" + safeKey + ".bin";
}

void Storage::activateAccount(const QString &accountKey)
{
    m_accountKey =
        QUuid(accountKey).toString(QUuid::WithoutBraces).toLower();

    if (QUuid(m_accountKey).isNull())
        throw std::runtime_error("Не удалось открыть данные учётной записи.");

    m_recordsPath = recordsPathForAccount(m_accountKey);

    if (!QFile::exists(m_recordsPath)) {
        const QString markerPath = m_directory + "/legacy-imported";
        const QString legacyPath = m_directory + "/records.bin";

        if (!QFile::exists(markerPath) && QFile::exists(legacyPath)) {
            validateRecordsFile(legacyPath);

            QFile source(legacyPath);
            if (!source.open(QIODevice::ReadOnly))
                throw std::runtime_error("Не удалось прочитать старые записи.");

            QSaveFile destination(m_recordsPath);
            if (!destination.open(QIODevice::WriteOnly))
                throw std::runtime_error(
                    "Не удалось создать историю учётной записи.");

            const QByteArray data = source.readAll();
            if (source.error() != QFile::NoError ||
                destination.write(data) != data.size() ||
                !destination.commit()) {
                destination.cancelWriting();
                throw std::runtime_error("Не удалось перенести старые записи.");
            }
        } else {
            QSaveFile file(m_recordsPath);
            if (!file.open(QIODevice::WriteOnly))
                throw std::runtime_error(
                    "Не удалось создать историю учётной записи.");

            writeHeader(file);
            if (!file.commit())
                throw std::runtime_error(
                    "Не удалось создать историю учётной записи.");
        }

        if (!QFile::exists(markerPath)) {
            QSaveFile marker(markerPath);
            if (!marker.open(QIODevice::WriteOnly) ||
                marker.write("done") != 4 ||
                !marker.commit()) {
                throw std::runtime_error(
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
    const QString backupsDirectory = m_directory + "/backups";

    if (QFile::exists(accountRecordsPath) &&
        !QFile::remove(accountRecordsPath)) {
        throw std::runtime_error(
            "Не удалось удалить историю учётной записи.");
    }

    const QFileInfoList backups =
        matchingBackups(backupsDirectory, fileName);

    for (const QFileInfo &backup : backups) {
        if (!QFile::remove(backup.absoluteFilePath())) {
            throw std::runtime_error(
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
        throw std::runtime_error("Не удалось записать заголовок файла.");
}

void Storage::checkHeader(QFile &file)
{
    if (file.read(RecordsMagic.size()) != RecordsMagic)
        throw std::runtime_error("Файл записей имеет неверный формат.");
}

bool Storage::readRecord(QFile &file, Record &record)
{
    if (file.atEnd())
        return false;

    const QByteArray prefix = file.read(4);
    if (prefix.size() != 4)
        throw std::runtime_error("Файл записей повреждён.");

    const quint32 size = qFromLittleEndian<quint32>(
        reinterpret_cast<const uchar *>(prefix.constData()));

    if (size == 0 || size > MaxRecordSize)
        throw std::runtime_error("Файл записей повреждён.");

    const QByteArray payload = file.read(static_cast<qint64>(size));
    if (payload.size() != static_cast<qsizetype>(size))
        throw std::runtime_error("Файл записей повреждён.");

    record = decodeRecord(payload);
    return true;
}

void Storage::writeRecord(QIODevice &file, const Record &record)
{
    const QByteArray payload = encodeRecord(record);
    if (payload.isEmpty() ||
        payload.size() > static_cast<qsizetype>(MaxRecordSize)) {
        throw std::runtime_error("Размер записи превышает допустимый.");
    }

    const quint32 size =
        qToLittleEndian(static_cast<quint32>(payload.size()));

    if (file.write(reinterpret_cast<const char *>(&size), 4) != 4 ||
        file.write(payload) != payload.size()) {
        throw std::runtime_error("Не удалось записать запись.");
    }
}

void Storage::validateRecordsFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error("Не удалось открыть файл записей.");

    checkHeader(file);

    Record record;
    while (readRecord(file, record)) {}
}

bool Storage::containsPolicyInFile(const QString &path,
                                   const QString &policyName)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error("Не удалось прочитать файл истории.");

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
        throw std::runtime_error("Не удалось открыть файл истории.");

    checkHeader(source);

    QSaveFile destination(path);
    if (!destination.open(QIODevice::WriteOnly))
        throw std::runtime_error("Не удалось обновить файл истории.");

    try {
        writeHeader(destination);

        Record record;
        while (readRecord(source, record)) {
            if (!samePolicyName(record.policyName, policyName))
                writeRecord(destination, record);
        }

        if (!destination.commit())
            throw std::runtime_error("Не удалось сохранить файл истории.");
    } catch (...) {
        destination.cancelWriting();
        throw;
    }
}

QVector<Record> Storage::all() const
{
    if (m_recordsPath.isEmpty())
        throw std::runtime_error("Сначала войдите в учётную запись.");

    QFile file(m_recordsPath);
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error("Не удалось открыть историю проверок.");

    checkHeader(file);

    QVector<Record> records;
    Record record;
    while (readRecord(file, record))
        records.append(record);

    return records;
}

std::optional<Record> Storage::find(const QString &key) const
{
    if (m_recordsPath.isEmpty())
        throw std::runtime_error("Сначала войдите в учётную запись.");

    QFile file(m_recordsPath);
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error("Не удалось открыть историю проверок.");

    checkHeader(file);

    Record record;
    while (readRecord(file, record)) {
        if (record.key == key)
            return record;
    }

    return std::nullopt;
}

void Storage::makeBackup(const QString &path) const
{
    if (!QFile::exists(path))
        return;

    const QString backupsDirectory = m_directory + "/backups";
    if (!QDir().mkpath(backupsDirectory))
        throw std::runtime_error("Не удалось создать каталог резервных копий.");

    const QString fileName = QFileInfo(path).fileName();
    const QString timestamp =
        QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss_zzz");
    const QString sequence =
        QString::number(++backupSequence).rightJustified(6, '0');

    const QString backupPath =
        backupsDirectory + "/" + fileName + "." +
        timestamp + "_" + sequence + ".bak";

    if (!QFile::copy(path, backupPath))
        throw std::runtime_error("Не удалось создать резервную копию.");

    rotateBackups(backupsDirectory, fileName);
}

void Storage::rewriteFile(
    const QString &path,
    const std::function<void(QFile &, QSaveFile &)> &operation)
{
    makeBackup(path);

    QFile source(path);
    if (!source.open(QIODevice::ReadOnly))
        throw std::runtime_error("Не удалось открыть историю проверок.");

    checkHeader(source);

    QSaveFile destination(path);
    if (!destination.open(QIODevice::WriteOnly))
        throw std::runtime_error("Не удалось обновить историю проверок.");

    try {
        writeHeader(destination);
        operation(source, destination);

        if (!destination.commit())
            throw std::runtime_error("Не удалось сохранить историю проверок.");
    } catch (...) {
        destination.cancelWriting();
        throw;
    }
}

void Storage::rewrite(
    const std::function<void(QFile &, QSaveFile &)> &operation)
{
    if (m_recordsPath.isEmpty())
        throw std::runtime_error("Сначала войдите в учётную запись.");

    rewriteFile(m_recordsPath, operation);
}

void Storage::add(const Record &record)
{
    if (record.key.isEmpty() ||
        record.label.trimmed().isEmpty()) {
        throw std::runtime_error("Укажите логин для записи результата.");
    }

    if (find(record.key))
        throw std::runtime_error("Запись с таким ключом уже существует.");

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
        throw std::runtime_error("Запись не найдена.");

    rewrite([&key](QFile &source, QSaveFile &destination) {
        Record current;

        while (readRecord(source, current)) {
            if (current.key != key)
                writeRecord(destination, current);
        }
    });
}

void Storage::removeRecordsByPolicy(const QString &policyName)
{
    const QString targetName = policyName.trimmed();
    if (targetName.isEmpty())
        throw std::runtime_error("Название политики не задано.");

    const QDir dataDirectory(m_directory);
    QStringList historyFileNames =
        dataDirectory.entryList(
            QStringList{"records_*.bin"},
            QDir::Files | QDir::NoDotAndDotDot,
            QDir::Name);

    const QString legacyFileName = "records.bin";
    if (QFile::exists(dataDirectory.filePath(legacyFileName)))
        historyFileNames.append(legacyFileName);

    QStringList historyFilesToRewrite;

    // Сначала проверяем все текущие истории. Если файл повреждён,
    // операция остановится до начала очистки.
    for (const QString &fileName : historyFileNames) {
        const QString path = dataDirectory.filePath(fileName);

        if (containsPolicyInFile(path, targetName))
            historyFilesToRewrite.append(path);
    }

    // Находим резервные копии с записями удаляемой политики.
    // Все найденные файлы будут проверены до начала переписывания.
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

    // Удаляем соответствующие записи и из текущих историй, и из копий.
    // Переписывание каждого отдельного файла выполняется через QSaveFile.
    for (const QString &path : historyFilesToRewrite)
        removePolicyFromFile(path, targetName);

    for (const QString &path : backupFilesToRewrite)
        removePolicyFromFile(path, targetName);
}

void Storage::backupAll() const
{
    if (m_recordsPath.isEmpty())
        throw std::runtime_error("Сначала войдите в учётную запись.");

    makeBackup(m_recordsPath);
}

void Storage::restoreFile(const QString &target,
                          const QString &backup)
{
    validateRecordsFile(backup);
    makeBackup(target);

    QFile source(backup);
    if (!source.open(QIODevice::ReadOnly))
        throw std::runtime_error("Не удалось открыть резервную копию.");

    QSaveFile destination(target);
    if (!destination.open(QIODevice::WriteOnly))
        throw std::runtime_error("Не удалось восстановить файл.");

    try {
        while (!source.atEnd()) {
            const QByteArray chunk = source.read(64 * 1024);

            if (chunk.isEmpty() && source.error() != QFile::NoError)
                throw std::runtime_error(
                    "Не удалось прочитать резервную копию.");

            if (destination.write(chunk) != chunk.size())
                throw std::runtime_error(
                    "Не удалось записать восстановленный файл.");
        }

        if (!destination.commit())
            throw std::runtime_error(
                "Не удалось завершить восстановление файла.");
    } catch (...) {
        destination.cancelWriting();
        throw;
    }
}

QStringList Storage::restoreLatestBackup()
{
    if (m_recordsPath.isEmpty())
        throw std::runtime_error("Сначала войдите в учётную запись.");

    const QString backupPath = latestBackupPath(
        m_directory + "/backups",
        QFileInfo(m_recordsPath).fileName());

    if (backupPath.isEmpty())
        throw std::runtime_error("Резервная копия не найдена.");

    validateRecordsFile(backupPath);
    restoreFile(m_recordsPath, backupPath);
    return {QFileInfo(m_recordsPath).fileName()};
}
