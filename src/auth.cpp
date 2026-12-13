#include "auth.h"

#include <QDataStream>
#include <QFile>
#include <QSaveFile>
#include <QUuid>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace {
const QByteArray Magic("TZAUTH02", 8);
constexpr quint32 Iterations = 310000;
constexpr int SaltSize = 16;
constexpr int HashSize = 32;
constexpr quint32 MaxAccounts = 10000;
constexpr int MaxLoginLength = 64;

QString normalizedLogin(const QString &login)
{
    return login.trimmed().toCaseFolded();
}

QByteArray deriveHash(const QString &password,
                      const QByteArray &salt,
                      quint32 iterations)
{
    QByteArray passwordBytes = password.toUtf8();
    QByteArray hash(HashSize, '\0');

    const int ok = PKCS5_PBKDF2_HMAC(
        passwordBytes.constData(),
        passwordBytes.size(),
        reinterpret_cast<const unsigned char *>(salt.constData()),
        salt.size(),
        static_cast<int>(iterations),
        EVP_sha256(),
        hash.size(),
        reinterpret_cast<unsigned char *>(hash.data()));

    if (!passwordBytes.isEmpty()) {
        OPENSSL_cleanse(passwordBytes.data(),
                        static_cast<size_t>(passwordBytes.size()));
    }

    if (ok != 1)
        throw std::runtime_error("Не удалось проверить пароль.");

    return hash;
}

void validateLogin(const QString &login)
{
    if (login.trimmed().isEmpty())
        throw std::runtime_error("Введите логин.");

    if (login.size() > MaxLoginLength)
        throw std::runtime_error("Логин слишком длинный.");
}

void validatePasswordMaximum(const QString &password)
{
    if (password.size() > Auth::MaxPasswordLength)
        throw std::runtime_error("Пароль слишком длинный.");
}

void validateNewPassword(const QString &password)
{
    if (password.size() < Auth::MinPasswordLength) {
        throw std::runtime_error(
            "Пароль должен содержать не менее 8 символов.");
    }

    validatePasswordMaximum(password);
}
}

Auth::Auth(QString filePath)
    : m_filePath(std::move(filePath))
{
}

QVector<Auth::AccountData> Auth::loadAccounts() const
{
    if (!QFile::exists(m_filePath))
        return {};

    QFile file(m_filePath);
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error("Не удалось открыть файл учётных записей.");

    QDataStream in(&file);
    in.setByteOrder(QDataStream::LittleEndian);

    char magic[8]{};
    if (in.readRawData(magic, sizeof(magic)) != sizeof(magic) ||
        QByteArray(magic, sizeof(magic)) != Magic) {
        throw std::runtime_error(
            "Файл учётных записей имеет неверный формат.");
    }

    quint32 count = 0;
    in >> count;
    if (in.status() != QDataStream::Ok || count > MaxAccounts)
        throw std::runtime_error("Файл учётных записей повреждён.");

    QVector<AccountData> accounts;
    accounts.reserve(static_cast<qsizetype>(count));

    for (quint32 index = 0; index < count; ++index) {
        AccountData account;
        in >> account.key
           >> account.login
           >> account.iterations
           >> account.salt
           >> account.hash;

        if (in.status() != QDataStream::Ok ||
            account.key.isEmpty() ||
            account.login.trimmed().isEmpty() ||
            account.iterations < 100000 ||
            account.iterations > 2000000 ||
            account.salt.size() != SaltSize ||
            account.hash.size() != HashSize) {
            throw std::runtime_error("Файл учётных записей повреждён.");
        }

        accounts.append(account);
    }

    if (!in.atEnd())
        throw std::runtime_error("Файл учётных записей повреждён.");

    return accounts;
}

void Auth::saveAccounts(const QVector<AccountData> &accounts) const
{
    if (accounts.size() > static_cast<qsizetype>(MaxAccounts)) {
        throw std::runtime_error(
            "Достигнут предел количества учётных записей.");
    }

    QSaveFile file(m_filePath);
    if (!file.open(QIODevice::WriteOnly))
        throw std::runtime_error("Не удалось сохранить учётные записи.");

    QDataStream out(&file);
    out.setByteOrder(QDataStream::LittleEndian);

    if (out.writeRawData(Magic.constData(), Magic.size()) != Magic.size())
        throw std::runtime_error("Не удалось сохранить учётные записи.");

    out << static_cast<quint32>(accounts.size());

    for (const AccountData &account : accounts) {
        out << account.key
            << account.login
            << account.iterations
            << account.salt
            << account.hash;
    }

    if (out.status() != QDataStream::Ok || !file.commit())
        throw std::runtime_error("Не удалось сохранить учётные записи.");
}

bool Auth::accountExists(const QString &login) const
{
    const QString normalized = normalizedLogin(login);
    if (normalized.isEmpty())
        return false;

    const QVector<AccountData> accounts = loadAccounts();
    for (const AccountData &account : accounts) {
        if (normalizedLogin(account.login) == normalized)
            return true;
    }

    return false;
}

AccountInfo Auth::createAccount(const QString &login,
                                const QString &password)
{
    validateLogin(login);
    validateNewPassword(password);

    QVector<AccountData> accounts = loadAccounts();
    const QString normalized = normalizedLogin(login);

    for (const AccountData &account : accounts) {
        if (normalizedLogin(account.login) == normalized) {
            throw std::runtime_error(
                "Учётная запись с таким логином уже существует.");
        }
    }

    if (accounts.size() >= static_cast<qsizetype>(MaxAccounts)) {
        throw std::runtime_error(
            "Достигнут предел количества учётных записей.");
    }

    AccountData account;
    account.key = QUuid::createUuid().toString(QUuid::WithoutBraces);
    account.login = login.trimmed();
    account.iterations = Iterations;
    account.salt.resize(SaltSize);

    if (RAND_bytes(
            reinterpret_cast<unsigned char *>(account.salt.data()),
            account.salt.size()) != 1) {
        throw std::runtime_error(
            "Не удалось создать данные защиты учётной записи.");
    }

    account.hash = deriveHash(password, account.salt, account.iterations);
    accounts.append(account);
    saveAccounts(accounts);

    return {account.key, account.login};
}

std::optional<AccountInfo> Auth::authenticate(
    const QString &login,
    const QString &password) const
{
    validateLogin(login);
    validatePasswordMaximum(password);

    const QString normalized = normalizedLogin(login);
    const QVector<AccountData> accounts = loadAccounts();

    for (const AccountData &account : accounts) {
        if (normalizedLogin(account.login) != normalized)
            continue;

        QByteArray candidate =
            deriveHash(password, account.salt, account.iterations);

        const bool matches =
            CRYPTO_memcmp(candidate.constData(),
                          account.hash.constData(),
                          HashSize) == 0;

        OPENSSL_cleanse(candidate.data(),
                        static_cast<size_t>(candidate.size()));

        if (matches)
            return AccountInfo{account.key, account.login};

        return std::nullopt;
    }

    return std::nullopt;
}

void Auth::removeAccount(const QString &accountKey)
{
    QVector<AccountData> accounts = loadAccounts();

    const auto found = std::find_if(
        accounts.begin(), accounts.end(),
        [&accountKey](const AccountData &account) {
            return account.key == accountKey;
        });

    if (found == accounts.end())
        throw std::runtime_error("Учётная запись не найдена.");

    accounts.erase(found);
    saveAccounts(accounts);
}
