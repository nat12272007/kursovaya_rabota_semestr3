#pragma once

#include "model.h"

#include <QString>
#include <QVector>

class Exporter {
public:
    static void writeJson(const QString &path,
                          const QVector<Record> &records);
    static void writeText(const QString &path,
                          const QVector<Record> &records);
};
