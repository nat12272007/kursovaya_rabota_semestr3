#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QString>
#include <QStringList>

struct Policy {
    QString name;
    QJsonObject rules;
};

struct AccountInfo {
    QString key;
    QString login;
};

struct Record {
    QString key;          // Внутренний UUID записи; не показывается в таблице.
    QString label;        // Логин или метка проверки.
    QString policyName;
    QJsonObject policyParams;
    int length = 0;
    int classMask = 0;    // 1 — строчные, 2 — прописные, 4 — цифры, 8 — спецсимволы.
    double entropyBits = 0.0;
    int score = 1;        // Оценка от 1 до 100.
    bool compliant = false;
    QStringList advice;   // Советы по улучшению; не содержит проверяемый пароль.
    QDateTime checkedAt;
};
