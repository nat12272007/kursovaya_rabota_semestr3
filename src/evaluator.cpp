#include "evaluator.h"

#include <QSet>
#include <QtMath>

#include <algorithm>
#include <cmath>

using namespace std;

namespace {

/* энтропия L * log2(N) предполагает независимый равновероятный выбор символов
для придуманных человеком паролей это лишь верхняя оценка: шаблоны нужно учитывать отдельно */
double log2Value(double value)
{
    return log2(value);
}

//приводим символы к нижнему регистру без изменения длины строки, так позиции в исходном пароле и строках для поиска совпадают
QString lowerForPatterns(const QString &password)
{
    QString lower = password;
    for (qsizetype i = 0; i < lower.size(); ++i)
        lower[i] = password.at(i).toLower();

    return lower;
}

//распространённые замены букв цифрами и символами, нормализованная строка нужна только для поиска шаблонов в памяти
QString normalizeCommonWords(const QString &lower)
{
    QString normalized = lower;

    for (qsizetype i = 0; i < normalized.size(); ++i) {
        switch (lower.at(i).unicode()) {
        case '0': normalized[i] = QLatin1Char('o'); break;
        case '1': normalized[i] = QLatin1Char('i'); break;
        case '3': normalized[i] = QLatin1Char('e'); break;
        case '4':
        case '@': normalized[i] = QLatin1Char('a'); break;
        case '5':
        case '$': normalized[i] = QLatin1Char('s'); break;
        case '7': normalized[i] = QLatin1Char('t'); break;
        default: break;
        }
    }

    return normalized;
}

const QStringList &commonWords()
{
    //небольшой встроенный словарь, чтобы программа работала без сети и дополнительных файлов, он не является полной базой утечек
    static const QStringList words = {
        QStringLiteral("password"),
        QStringLiteral("qwerty"),
        QStringLiteral("qwertyuiop"),
        QStringLiteral("admin"),
        QStringLiteral("administrator"),
        QStringLiteral("welcome"),
        QStringLiteral("letmein"),
        QStringLiteral("iloveyou"),
        QStringLiteral("secret"),
        QStringLiteral("login"),
        QStringLiteral("dragon"),
        QStringLiteral("monkey"),
        QStringLiteral("football"),
        QStringLiteral("sunshine"),
        QStringLiteral("master"),
        QStringLiteral("пароль"),
        QStringLiteral("админ"),
        QStringLiteral("привет"),
        QStringLiteral("любовь"),
        QStringLiteral("йцукен"),
        QStringLiteral("йцукенгшщз")
    };

    return words;
}

//ищем прямые и обратные последовательности букв и цифр, в том числе движения вдоль ряда клавиатуры
qsizetype sequenceLengthAt(const QString &lower, qsizetype start)
{
    static const QStringList rows = {
        QStringLiteral("0123456789"),
        QStringLiteral("abcdefghijklmnopqrstuvwxyz"),
        QStringLiteral("абвгдежзийклмнопрстуфхцчшщъыьэюя"),
        QStringLiteral("1234567890"),
        QStringLiteral("qwertyuiop"),
        QStringLiteral("asdfghjkl"),
        QStringLiteral("zxcvbnm"),
        QStringLiteral("йцукенгшщзхъ"),
        QStringLiteral("фывапролджэ"),
        QStringLiteral("ячсмитьбю")
    };

    qsizetype longest = 0;

    for (const QString &row : rows) {
        const qsizetype first = row.indexOf(lower.at(start));
        if (first < 0)
            continue;

        for (const int direction : {1, -1}) {
            qsizetype length = 1;
            qsizetype position = first + direction;

            while (start + length < lower.size() &&
                   position >= 0 && position < row.size() &&
                   lower.at(start + length) == row.at(position)) {
                ++length;
                position += direction;
            }

            longest = max(longest, length);
        }
    }

    return longest;
}

/* оценивает стоимость угадывания фрагментов: для обычных символов используем размер алфавита, а для шаблонов - более низкую стоимость
выбираем вариант с максимальным снижением оценки, обработанные символы второй раз не учитываются */
double estimateFragments(const QString &password,
                         double bitsPerCharacter)
{
    const QString lower = lowerForPatterns(password);
    const QString normalized = normalizeCommonWords(lower);
    const QStringList &words = commonWords();
    double totalBits = 0.0;

    for (qsizetype i = 0; i < password.size();) {
        qsizetype bestLength = 1;
        double bestBits = bitsPerCharacter;
        double bestSaving = 0.0;

        const auto consider = [&](qsizetype length, double cost) {
            const double raw = length * bitsPerCharacter;
            const double saving = raw - cost;

            if (length > 0 && saving > bestSaving) {
                bestSaving = saving;
                bestLength = length;
                bestBits = cost;
            }
        };

        //серия одинаковых символов: достаточно угадать сам символ и количество его повторов, а не каждую позицию отдельно
        qsizetype run = 1;
        while (i + run < password.size() &&
               password.at(i + run) == password.at(i)) {
            ++run;
        }

        if (run >= 3)
            consider(run, bitsPerCharacter + log2Value(run + 1.0));

        //повторяющиеся короткие блоки могут встречаться не только во всём пароле, но и внутри него
        for (qsizetype block = 2;
             block <= 16 && block <= (password.size() - i) / 2;
             ++block) {
            qsizetype span = block;
            while (i + span < password.size() &&
                   password.at(i + span) ==
                       password.at(i + span % block)) {
                ++span;
            }

            if (span >= 2 * block) {
                const double repeats = static_cast<double>(span) / block;
                consider(span, block * bitsPerCharacter +
                                   log2Value(repeats + 1.0) + 1.0);
            }
        }

        const qsizetype sequence = sequenceLengthAt(lower, i);
        if (sequence >= 3) {
            //дополнительные биты на начало, длину, направление и возможный регистр последовательности
            consider(sequence,
                     bitsPerCharacter + log2Value(sequence + 1.0) + 2.0);
        }

        //цифровые блоки в смешанном пароле имеют меньший алфавит
        qsizetype digits = 0;
        while (i + digits < password.size() &&
               password.at(i + digits).isDigit()) {
            ++digits;
        }
        if (digits >= 4)
            consider(digits, digits * log2Value(10.0));

        for (const QString &word : words) {
            const qsizetype length = word.size();
            if (i + length > password.size())
                continue;

            //сравниваем исходный регистронезависимый фрагмент и его вариант с распространёнными заменами букв
            if (lower.mid(i, length) != word &&
                normalized.mid(i, length) != word) {
                continue;
            }

            int variations = 0;
            for (qsizetype j = 0; j < length; ++j) {
                if (password.at(i + j) != word.at(j))
                    ++variations;
            }

            // 8 бит — условная стоимость распространённого слова, плюс ограниченная поправка за регистр и замены.
            consider(length, 8.0 + min(variations, 5) * 1.0);
        }

        totalBits += bestBits;
        i += bestLength;
    }

    return totalBits;
}

double estimateEntropy(const QString &password, int characterPool)
{
    if (password.isEmpty() || characterPool <= 1)
        return 0.0;

    const double bitsPerCharacter =
        log2Value(static_cast<double>(characterPool));

    const double theoretical =
        password.size() * bitsPerCharacter;

    double estimated = estimateFragments(password, bitsPerCharacter);

    /* ищем короткий период всего пароля: например, повторение одного и того же блока, последний повтор может быть неполным
    тогда нужно угадать блок и число повторений, а не весь пароль */
    for (qsizetype period = 1; period <= password.size() / 2; ++period) {
        bool periodic = true;

        for (qsizetype i = period; i < password.size(); ++i) {
            if (password.at(i) != password.at(i % period)) {
                periodic = false;
                break;
            }
        }

        if (periodic) {
            const double repetitions =
                static_cast<double>(password.size()) / period;
            const double periodBits =
                estimateFragments(password.left(period), bitsPerCharacter) +
                log2Value(repetitions + 1.0);

            estimated = min(estimated, periodBits);
            break;
        }
    }

    //эвристическая оценка никогда не выше исходной верхней оценки для используемого здесь алфавита
    return clamp(estimated, 0.0, theoretical);
}

}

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

    result.entropyBits = estimateEntropy(password, characterPool);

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
        result.advice.append(
            "Используйте более непредсказуемое сочетание символов: "
            "увеличьте длину и избегайте распространённых слов, "
            "повторяющихся блоков и простых последовательностей.");

    const int minScore = policy.rules.value("minScore").toInt(60);
    if (result.score < minScore &&
        result.entropyBits >= minEntropy) {
        result.advice.append(
            "Добавьте длину и разнообразие символов для повышения оценки.");
    }

    result.compliant = result.advice.isEmpty();
    return result;
}
