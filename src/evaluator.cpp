#include "evaluator.h"

#include <QSet>
#include <QtMath>

bool Evaluator::hasSequence(const QString &text)
{
    for (qsizetype i = 2; i < text.size(); ++i) {
        const ushort a = text.at(i - 2).unicode();
        const ushort b = text.at(i - 1).unicode();
        const ushort c = text.at(i).unicode();

        if ((b == a + 1 && c == b + 1) ||
            (b + 1 == a && c + 1 == b)) {
            return true;
        }
    }
    return false;
}

QString Evaluator::complexityName(int score)
{
    if (score < 40)
        return "низкая";
    if (score < 70)
        return "средняя";
    return "высокая";
}

Record Evaluator::evaluate(const QString &password,
                           const QString &label,
                           const Policy &policy)
{
    Record result;
    result.label = label.trimmed();
    result.policyName = policy.name;
    result.policyParams = policy.rules;
    result.length = password.size();
    result.checkedAt = QDateTime::currentDateTime();

    const int minLength = policy.rules.value("minLength").toInt(12);

    if (password.isEmpty()) {
        result.score = 1;
        result.compliant = false;
        result.advice.append("Введите пароль.");
        result.advice.append(
            QString("Желаемая минимальная длина — %1 символов.").arg(minLength));
        return result;
    }

    bool lower = false;
    bool upper = false;
    bool digit = false;
    bool special = false;
    bool space = false;
    bool repeatedCharacter = false;
    QSet<QChar> seen;

    for (const QChar ch : password) {
        if (ch.isLower()) {
            lower = true;
        } else if (ch.isUpper()) {
            upper = true;
        } else if (ch.isDigit()) {
            digit = true;
        } else if (ch.isSpace()) {
            space = true;
        } else {
            special = true;
        }

        if (seen.contains(ch))
            repeatedCharacter = true;
        seen.insert(ch);
    }

    if (lower) result.classMask |= 1;
    if (upper) result.classMask |= 2;
    if (digit) result.classMask |= 4;
    if (special) result.classMask |= 8;

    int characterPool = 0;
    if (lower) characterPool += 26;
    if (upper) characterPool += 26;
    if (digit) characterPool += 10;
    if (special) characterPool += 33;
    if (space) characterPool += 1;

    result.entropyBits = characterPool == 0
        ? 0.0
        : result.length *
              qLn(static_cast<double>(characterPool)) / qLn(2.0);

    // Сохраняем используемую приложением оценку в диапазоне 1–100.
    result.score = qBound(
        1,
        qRound(result.entropyBits * 1.25),
        100);

    if (result.length < minLength) {
        result.advice.append(
            QString("Увеличьте длину до %1 символов или больше.")
                .arg(minLength));
    }

    if (policy.rules.value("requireUpper").toBool() && !upper)
        result.advice.append("Добавьте прописные буквы.");

    if (policy.rules.value("requireLower").toBool() && !lower)
        result.advice.append("Добавьте строчные буквы.");

    if (policy.rules.value("requireDigit").toBool() && !digit)
        result.advice.append("Добавьте цифры.");

    if (policy.rules.value("requireSpecial").toBool() && !special)
        result.advice.append("Добавьте специальные символы.");

    if (!policy.rules.value("allowSpaces").toBool() && space)
        result.advice.append("Уберите пробелы: они не разрешены политикой.");

    if (!policy.rules.value("allowRepeats").toBool() && repeatedCharacter)
        result.advice.append("Избегайте повторяющихся символов.");

    if (!policy.rules.value("allowSequences").toBool() &&
        hasSequence(password)) {
        result.advice.append(
            "Избегайте последовательностей символов, например abc или 123.");
    }

    const double minEntropy =
        policy.rules.value("minEntropy").toDouble(60.0);
    if (result.entropyBits < minEntropy)
        result.advice.append("Используйте более непредсказуемое сочетание символов.");

    const int minScore = policy.rules.value("minScore").toInt(60);
    if (result.score < minScore &&
        result.advice.isEmpty()) {
        result.advice.append(
            "Добавьте длину и разнообразие символов для повышения оценки.");
    }

    result.compliant = result.advice.isEmpty();
    return result;
}
