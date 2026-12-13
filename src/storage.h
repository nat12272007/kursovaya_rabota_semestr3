#pragma once

#include "model.h"

#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <optional>

class QFile;
class QIODevice;
class QSaveFile;

class Storage {
public:
    explicit Storage(QString directory);

    void initialize();
    void activateAccount(const QString &accountKey);
    void deleteAccountData(const QString &accountKey);

    QVector<Record> all() const;
    std::optional<Record> find(const QString &key) const;
    void add(const Record &record);
    void remove(const QString &key);

    void removeRecordsByPolicy(const QString &policyName);

    void backupAll() const;
    QStringList restoreLatestBackup();

private:
    QString m_directory;
    QString m_accountKey;
    QString m_recordsPath;

    static bool readRecord(QFile &file, Record &record);
    static void writeRecord(QIODevice &file, const Record &record);
    static void writeHeader(QIODevice &file);
    static void checkHeader(QFile &file);
    static void validateRecordsFile(const QString &path);
    static bool containsPolicyInFile(const QString &path,
                                     const QString &policyName);
    static void removePolicyFromFile(const QString &path,
                                     const QString &policyName);

    void rewrite(const std::function<void(QFile &, QSaveFile &)> &operation);
    void rewriteFile(
        const QString &path,
        const std::function<void(QFile &, QSaveFile &)> &operation);

    void makeBackup(const QString &path) const;
    void restoreFile(const QString &target, const QString &backup);
    QString recordsPathForAccount(const QString &accountKey) const;
};
