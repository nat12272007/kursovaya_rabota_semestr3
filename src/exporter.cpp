#include "exporter.h"
#include "evaluator.h"
#include "formatters.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <stdexcept>

namespace {
QJsonObject recordToJson(const Record &record)
{
    QJsonArray advice;
    for (const QString &item : record.advice)
        advice.append(item);

    return {
        {"label", record.label},
        {"policyName", record.policyName},
        {"policyParams", record.policyParams},
        {"length", record.length},
        {"classMask", record.classMask},
        {"entropyBits", record.entropyBits},
        {"score", record.score},
        {"complexity", Evaluator::complexityName(record.score)},
        {"compliant", record.compliant},
        {"advice", advice},
        {"checkedAt", record.checkedAt.toString(Qt::ISODate)}
    };
}

void saveFile(const QString &path, const QByteArray &contents)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) ||
        file.write(contents) != contents.size() ||
        !file.commit()) {
        throw std::runtime_error("Не удалось сохранить отчёт.");
    }
}
}

void Exporter::writeJson(const QString &path,
                         const QVector<Record> &records)
{
    QJsonArray items;
    for (const Record &record : records)
        items.append(recordToJson(record));

    saveFile(path, QJsonDocument(items).toJson(QJsonDocument::Indented));
}

void Exporter::writeText(const QString &path,
                         const QVector<Record> &records)
{
    QString text;
    text += "История проверок паролей\n";
    text += "Дата формирования: ";
    text += QDateTime::currentDateTime().toString(Qt::ISODate);
    text += "\n\n";

    int index = 1;
    for (const Record &record : records) {
        text += QString(
            "%1. Логин: %2\n"
            "Дата проверки: %3\n"
            "Длина: %4 символов\n"
            "Классы символов: %5\n"
            "Энтропия (непредсказуемость пароля): %6 бит\n"
            "Оценка: %7/100\n"
            "Сложность: %8\n")
            .arg(index++)
            .arg(record.label)
            .arg(record.checkedAt.toString(Qt::ISODate))
            .arg(record.length)
            .arg(classNames(record.classMask))
            .arg(record.entropyBits, 0, 'f', 1)
            .arg(record.score)
            .arg(Evaluator::complexityName(record.score));

        if (record.advice.isEmpty()) {
            text += "Советы по улучшению: нет\n";
        } else {
            text += "Советы по улучшению:\n";
            for (const QString &item : record.advice)
                text += "  - " + item + "\n";
        }

        text += "\n";
    }

    text += QString("Всего проверок: %1\n").arg(records.size());
    saveFile(path, text.toUtf8());
}
