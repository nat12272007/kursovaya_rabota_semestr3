#pragma once

#include "model.h"

#include <QString>
#include <QVector>

#include <optional>

class Auth {
public:
    static constexpr int MinPasswordLength = 8;
    static constexpr int MaxPasswordLength = 256;

    explicit Auth(QString filePath);

    bool accountExists(const QString &login) const;
    AccountInfo createAccount(const QString &login,
                              const QString &password);
    std::optional<AccountInfo> authenticate(
        const QString &login,
        const QString &password) const;
    void removeAccount(const QString &accountKey);

private:
    struct AccountData {
        QString key;
        QString login;
        quint32 iterations = 0;
        QByteArray salt;
        QByteArray hash;
    };

    QString m_filePath;

    QVector<AccountData> loadAccounts() const;
    void saveAccounts(const QVector<AccountData> &accounts) const;
};
