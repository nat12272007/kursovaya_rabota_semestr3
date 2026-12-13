#pragma once

#include "model.h"

class Evaluator {
public:
    static Record evaluate(const QString &password,
                           const QString &label,
                           const Policy &policy);

    static QString complexityName(int score);

private:
    static bool hasSequence(const QString &text);
};
