#include "formatters.h"

#include <QStringList>

QString classNames(int mask)
{
    QStringList result;
    if (mask & 1) result << "строчные";
    if (mask & 2) result << "прописные";
    if (mask & 4) result << "цифры";
    if (mask & 8) result << "спецсимволы";
    return result.isEmpty() ? "нет" : result.join(", ");
}
