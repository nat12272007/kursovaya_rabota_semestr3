#pragma once

#include "model.h"

#include <QString>
#include <QVector>

#include <optional>

struct PolicyEntry {
    Policy policy;
    bool custom = false;
};

class PolicyManager {
public:
    PolicyManager(QString basePoliciesPath, QString customPoliciesPath);

    void load();

    QVector<PolicyEntry> policies() const;
    std::optional<PolicyEntry> find(const QString &name) const;

    Policy createCustom(const Policy &policy);
    void removeCustom(const QString &name);

    bool integrityFailureDetected() const;

private:
    QString m_basePoliciesPath;
    QString m_customPoliciesPath;
    QVector<PolicyEntry> m_policies;
    bool m_integrityFailureDetected = false;

    static QVector<Policy> readPolicies(const QString &path,
                                        bool fileRequired);
    static QVector<Policy> parsePolicies(const QByteArray &data);
    void saveCustomPolicies() const;
    static QString normalizedName(const QString &name);
};
