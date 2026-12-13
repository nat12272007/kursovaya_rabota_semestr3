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
    QString key;
    QString label;
    QString policyName;
    QJsonObject policyParams;
    int length = 0;
    int classMask = 0;
    double entropyBits = 0.0;
    int score = 1;
    bool compliant = false;
    QStringList advice;
    QDateTime checkedAt;
};
