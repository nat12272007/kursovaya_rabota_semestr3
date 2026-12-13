#include "mainwindow.h"

#include "appinfo.h"
#include "evaluator.h"
#include "exporter.h"
#include "formatters.h"

#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStackedWidget>
#include <QStyle>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <optional>
#include <stdexcept>

namespace {
void showFailure(QWidget *parent, const QString &operation)
{
    QMessageBox::warning(
        parent,
        "Операция не выполнена",
        QString("Не удалось выполнить: %1. Проверьте введённые данные и доступность файлов.")
            .arg(operation));
}

bool pathIsInside(const QString &path, const QString &allowedRoot)
{
    const QString root = QFileInfo(allowedRoot).canonicalFilePath();
    if (root.isEmpty())
        return false;

    const QFileInfo targetInfo(path);
    QString target = targetInfo.canonicalFilePath();

    if (target.isEmpty()) {
        const QString parentDirectory =
            targetInfo.absoluteDir().canonicalPath();
        if (parentDirectory.isEmpty())
            return false;

        target = QDir(parentDirectory).filePath(targetInfo.fileName());
    }

    const QString prefix = root.endsWith(QDir::separator())
        ? root
        : root + QDir::separator();

    return target.startsWith(prefix);
}

QTableWidget *makeHistoryTable(QWidget *parent)
{
    auto *table = new QTableWidget(parent);
    table->setColumnCount(8);
    table->setHorizontalHeaderLabels({
        "№",
        "Логин",
        "Политика",
        "Дата проверки",
        "Длина",
        "Классы символов",
        "Энтропия",
        "Оценка и сложность"
    });
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    return table;
}

void fillHistoryTable(QTableWidget *table,
                      const QVector<Record> &records)
{
    table->setRowCount(records.size());

    for (int row = 0; row < records.size(); ++row) {
        const Record &record = records.at(row);
        const QStringList values = {
            QString::number(row + 1),
            record.label,
            record.policyName,
            record.checkedAt.toString("yyyy-MM-dd HH:mm"),
            QString::number(record.length),
            classNames(record.classMask),
            QString("%1 бит").arg(record.entropyBits, 0, 'f', 1),
            QString("%1/100 — %2")
                .arg(record.score)
                .arg(Evaluator::complexityName(record.score))
        };

        for (int column = 0; column < values.size(); ++column) {
            table->setItem(row, column,
                           new QTableWidgetItem(values.at(column)));
        }

        table->item(row, 0)->setData(Qt::UserRole, record.key);
    }
}
}

MainWindow::MainWindow()
    : m_dataDirectory(
          QStandardPaths::writableLocation(
              QStandardPaths::AppLocalDataLocation)),
      m_auth(m_dataDirectory + "/accounts.bin"),
      m_storage(m_dataDirectory),
      m_policyManager(
          QCoreApplication::applicationDirPath() +
              "/config/policies.json",
          m_dataDirectory + "/custom_policies.json")
{
    setWindowTitle(AppInfo::appDisplayName());
    resize(1120, 740);

    QApplication::setFont(QFont("DejaVu Sans", 10));

    QFile style(":/style.qss");
    if (style.open(QIODevice::ReadOnly))
        qApp->setStyleSheet(QString::fromUtf8(style.readAll()));

    try {
        if (m_dataDirectory.isEmpty())
            throw std::runtime_error("Не удалось определить каталог данных.");

        m_storage.initialize();
        loadPolicy();
        showAuthChoice();

        if (m_policyManager.integrityFailureDetected()) {
            QMessageBox::warning(
                this,
                "Нарушена целостность файла политик",
                "Обнаружено несанкционированное изменение файла политик. "
                "Загружены стандартные настройки. "
                "Пожалуйста, обратитесь к администратору.");
        }
    } catch (...) {
        QMessageBox::critical(
            this,
            "Ошибка",
            "Не удалось подготовить файлы приложения.");
        QTimer::singleShot(0, qApp, &QApplication::quit);
    }
}

void MainWindow::loadPolicy()
{
    m_policyManager.load();

    const QVector<PolicyEntry> policies = m_policyManager.policies();
    if (policies.isEmpty())
        throw std::runtime_error("Не настроена ни одна политика.");

    m_policy = policies.first().policy;
}

void MainWindow::showAuthChoice()
{
    m_authenticated = false;
    m_currentAccount = {};
    m_navigationButtons.clear();
    m_pages = nullptr;
    m_historyTable = nullptr;
    m_resultLabel = nullptr;
    m_historyEmptyLabel = nullptr;
    m_policyCombo = nullptr;
    m_policyList = nullptr;
    m_deletePolicyButton = nullptr;

    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(90, 70, 90, 70);
    layout->setSpacing(16);

    auto *title = new QLabel(AppInfo::appDisplayName());
    title->setObjectName("Title");

    auto *description = new QLabel(
        "Выберите, хотите ли вы войти в существующую учётную запись "
        "или создать новую.");
    description->setWordWrap(true);

    auto *loginButton = new QPushButton("Войти");
    auto *registerButton = new QPushButton("Создать учётную запись");
    auto *exitButton = new QPushButton("Выйти из программы");

    layout->addWidget(title);
    layout->addWidget(description);
    layout->addWidget(loginButton);
    layout->addWidget(registerButton);
    layout->addWidget(exitButton);
    layout->addStretch();

    connect(loginButton, &QPushButton::clicked,
            this, &MainWindow::showLoginDialog);

    connect(registerButton, &QPushButton::clicked,
            this, [this] {
        showRegistrationDialog();
    });

    connect(exitButton, &QPushButton::clicked, this, [this] {
        m_allowClose = true;
        close();
    });

    setCentralWidget(page);
}

void MainWindow::showLoginDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle("Вход");

    auto *form = new QFormLayout(&dialog);
    auto *login = new QLineEdit;
    auto *password = new QLineEdit;

    login->setMaxLength(64);
    login->setPlaceholderText("Логин");
    password->setMaxLength(256);
    password->setEchoMode(QLineEdit::Password);
    password->setPlaceholderText("Пароль");

    form->addRow("Логин:", login);
    form->addRow("Пароль:", password);

    auto *buttons = new QDialogButtonBox(&dialog);
    QPushButton *submit =
        buttons->addButton("Войти", QDialogButtonBox::AcceptRole);
    QPushButton *cancel =
        buttons->addButton("Отмена", QDialogButtonBox::RejectRole);
    form->addRow(buttons);

    connect(cancel, &QPushButton::clicked,
            &dialog, &QDialog::reject);

    connect(submit, &QPushButton::clicked, &dialog,
            [this, &dialog, login, password] {
        const QString enteredLogin = login->text().trimmed();
        QString enteredPassword = password->text();
        password->clear();

        if (enteredLogin.isEmpty()) {
            enteredPassword.fill(QChar(0));
            QMessageBox::warning(
                &dialog, "Проверьте ввод", "Введите логин.");
            return;
        }

        try {
            if (!m_auth.accountExists(enteredLogin)) {
                enteredPassword.fill(QChar(0));

                QMessageBox question(&dialog);
                question.setWindowTitle("Учётная запись не найдена");
                question.setText(
                    "Учётная запись с таким логином не найдена. "
                    "Создать новую?");

                QPushButton *createButton =
                    question.addButton(
                        "Создать учётную запись",
                        QMessageBox::AcceptRole);
                question.addButton("Отмена", QMessageBox::RejectRole);
                question.exec();

                if (question.clickedButton() == createButton) {
                    dialog.reject();
                    showRegistrationDialog(enteredLogin);
                }
                return;
            }

            const std::optional<AccountInfo> account =
                m_auth.authenticate(enteredLogin, enteredPassword);
            enteredPassword.fill(QChar(0));

            if (!account) {
                QMessageBox::warning(
                    &dialog, "Вход не выполнен", "Неверный пароль.");
                return;
            }

            dialog.accept();
            finishLogin(*account);
        } catch (...) {
            enteredPassword.fill(QChar(0));
            showFailure(&dialog, "вход");
        }
    });

    dialog.exec();
}

void MainWindow::showRegistrationDialog(const QString &prefilledLogin)
{
    QDialog dialog(this);
    dialog.setWindowTitle("Создание учётной записи");

    auto *form = new QFormLayout(&dialog);
    auto *login = new QLineEdit(prefilledLogin);
    auto *password = new QLineEdit;
    auto *repeatPassword = new QLineEdit;

    login->setMaxLength(64);
    login->setPlaceholderText("Не более 64 символов");

    password->setMaxLength(Auth::MaxPasswordLength);
    password->setEchoMode(QLineEdit::Password);
    password->setPlaceholderText(
        QString("От %1 до %2 символов")
            .arg(Auth::MinPasswordLength)
            .arg(Auth::MaxPasswordLength));

    repeatPassword->setMaxLength(Auth::MaxPasswordLength);
    repeatPassword->setEchoMode(QLineEdit::Password);
    repeatPassword->setPlaceholderText("Введите пароль ещё раз");

    form->addRow("Логин:", login);
    form->addRow("Пароль:", password);
    form->addRow("Повторите пароль:", repeatPassword);

    auto *buttons = new QDialogButtonBox(&dialog);
    QPushButton *createButton =
        buttons->addButton("Создать", QDialogButtonBox::AcceptRole);
    QPushButton *cancelButton =
        buttons->addButton("Отмена", QDialogButtonBox::RejectRole);
    form->addRow(buttons);

    connect(cancelButton, &QPushButton::clicked,
            &dialog, &QDialog::reject);

    connect(createButton, &QPushButton::clicked, &dialog,
            [this, &dialog, login, password, repeatPassword] {
        const QString enteredLogin = login->text().trimmed();
        QString enteredPassword = password->text();
        QString repeated = repeatPassword->text();

        password->clear();
        repeatPassword->clear();

        if (enteredLogin.isEmpty()) {
            enteredPassword.fill(QChar(0));
            repeated.fill(QChar(0));

            QMessageBox::warning(
                &dialog, "Проверьте ввод", "Введите логин.");
            return;
        }

        if (enteredPassword.size() < Auth::MinPasswordLength) {
            enteredPassword.fill(QChar(0));
            repeated.fill(QChar(0));

            QMessageBox::warning(
                &dialog,
                "Проверьте пароль",
                QString("Пароль должен содержать не менее %1 символов.")
                    .arg(Auth::MinPasswordLength));
            return;
        }

        if (enteredPassword != repeated) {
            enteredPassword.fill(QChar(0));
            repeated.fill(QChar(0));

            QMessageBox::warning(
                &dialog, "Проверьте ввод", "Пароли не совпадают.");
            return;
        }

        repeated.fill(QChar(0));

        try {
            const AccountInfo account =
                m_auth.createAccount(enteredLogin, enteredPassword);

            enteredPassword.fill(QChar(0));
            dialog.accept();
            finishLogin(account);
        } catch (const std::exception &error) {
            enteredPassword.fill(QChar(0));

            QMessageBox::warning(
                &dialog,
                "Регистрация не выполнена",
                QString::fromUtf8(error.what()));
        } catch (...) {
            enteredPassword.fill(QChar(0));
            showFailure(&dialog, "создание учётной записи");
        }
    });

    dialog.exec();
}

void MainWindow::finishLogin(const AccountInfo &account)
{
    try {
        m_storage.activateAccount(account.key);
        m_currentAccount = account;
        m_authenticated = true;
        buildMainPage();
    } catch (...) {
        m_authenticated = false;
        m_currentAccount = {};
        showFailure(this, "открытие истории учётной записи");
    }
}

bool MainWindow::exportPathAllowed(const QString &path) const
{
    return pathIsInside(path, m_dataDirectory);
}

bool MainWindow::backupDirectoryAllowed() const
{
    const QString backupsDirectory = m_dataDirectory + "/backups";
    if (!QDir().mkpath(backupsDirectory))
        return false;

    return exportPathAllowed(backupsDirectory + "/path-check.tmp");
}

void MainWindow::refreshPolicyControls(const QString &preferredName)
{
    const QString currentName = !preferredName.isEmpty()
        ? preferredName
        : (m_policyCombo
               ? m_policyCombo->currentData().toString()
               : m_policy.name);

    const QVector<PolicyEntry> policies = m_policyManager.policies();

    if (m_policyCombo) {
        const QSignalBlocker blocker(m_policyCombo);
        m_policyCombo->clear();

        for (const PolicyEntry &entry : policies)
            m_policyCombo->addItem(entry.policy.name, entry.policy.name);

        int selectedIndex = m_policyCombo->findData(currentName);
        if (selectedIndex < 0 && m_policyCombo->count() > 0)
            selectedIndex = 0;

        if (selectedIndex >= 0)
            m_policyCombo->setCurrentIndex(selectedIndex);

        const auto selected =
            m_policyManager.find(m_policyCombo->currentData().toString());
        if (selected)
            m_policy = selected->policy;
    }

    if (m_policyList) {
        m_policyList->clear();

        for (const PolicyEntry &entry : policies) {
            auto *item = new QListWidgetItem(
                entry.policy.name +
                (entry.custom ? " — пользовательская" : " — базовая"));

            item->setData(Qt::UserRole, entry.policy.name);
            item->setData(Qt::UserRole + 1, entry.custom);
            m_policyList->addItem(item);
        }

        if (m_policyList->count() > 0)
            m_policyList->setCurrentRow(0);
    }
}

bool MainWindow::showCreatePolicyDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle("Создание политики");

    auto *form = new QFormLayout(&dialog);

    auto *nameInput = new QLineEdit;
    nameInput->setMaxLength(64);
    nameInput->setPlaceholderText("Название политики");

    auto *minLengthInput = new QSpinBox;
    minLengthInput->setRange(1, 256);
    minLengthInput->setValue(12);
    minLengthInput->setButtonSymbols(QAbstractSpinBox::PlusMinus);

    auto *requireUpper = new QCheckBox("Требовать прописные буквы");
    auto *requireLower = new QCheckBox("Требовать строчные буквы");
    auto *requireDigit = new QCheckBox("Требовать цифры");
    auto *requireSpecial = new QCheckBox("Требовать спецсимволы");

    requireUpper->setChecked(true);
    requireLower->setChecked(true);
    requireDigit->setChecked(true);
    requireSpecial->setChecked(true);

    auto *minEntropyInput = new QDoubleSpinBox;
    minEntropyInput->setRange(0.0, 512.0);
    minEntropyInput->setDecimals(1);
    minEntropyInput->setValue(60.0);
    minEntropyInput->setSuffix(" бит");
    minEntropyInput->setButtonSymbols(QAbstractSpinBox::PlusMinus);

    auto *minScoreInput = new QSpinBox;
    minScoreInput->setRange(1, 100);
    minScoreInput->setValue(60);
    minScoreInput->setButtonSymbols(QAbstractSpinBox::PlusMinus);

    form->addRow("Название:", nameInput);
    form->addRow("Минимальная длина:", minLengthInput);
    form->addRow("", requireUpper);
    form->addRow("", requireLower);
    form->addRow("", requireDigit);
    form->addRow("", requireSpecial);
    form->addRow("Минимальная энтропия:", minEntropyInput);
    form->addRow("Минимальная оценка:", minScoreInput);

    auto *buttons = new QDialogButtonBox(&dialog);
    QPushButton *createButton =
        buttons->addButton("Создать", QDialogButtonBox::AcceptRole);
    QPushButton *cancelButton =
        buttons->addButton("Отмена", QDialogButtonBox::RejectRole);
    form->addRow(buttons);

    connect(cancelButton, &QPushButton::clicked,
            &dialog, &QDialog::reject);

    connect(createButton, &QPushButton::clicked, &dialog,
            [&dialog] { dialog.accept(); });

    if (dialog.exec() != QDialog::Accepted)
        return false;

    Policy policy;
    policy.name = nameInput->text().trimmed();
    policy.rules = QJsonObject{
        {"minLength", minLengthInput->value()},
        {"requireUpper", requireUpper->isChecked()},
        {"requireLower", requireLower->isChecked()},
        {"requireDigit", requireDigit->isChecked()},
        {"requireSpecial", requireSpecial->isChecked()},
        {"allowSpaces", false},
        {"allowRepeats", true},
        {"allowSequences", true},
        {"minEntropy", minEntropyInput->value()},
        {"minScore", minScoreInput->value()}
    };

    try {
        const Policy created = m_policyManager.createCustom(policy);
        refreshPolicyControls(created.name);
        return true;
    } catch (const std::exception &error) {
        QMessageBox::warning(
            this,
            "Политика не создана",
            QString::fromUtf8(error.what()));
        return false;
    } catch (...) {
        showFailure(this, "создание политики");
        return false;
    }
}

void MainWindow::deleteSelectedPolicy()
{
    if (!m_policyList || !m_policyList->currentItem())
        return;

    QListWidgetItem *item = m_policyList->currentItem();
    const QString name = item->data(Qt::UserRole).toString();
    const bool custom = item->data(Qt::UserRole + 1).toBool();

    if (!custom) {
        QMessageBox::information(
            this,
            "Удаление политики",
            "Базовую политику удалить нельзя.");
        return;
    }

    QMessageBox confirmation(this);
    confirmation.setWindowTitle("Удаление политики");
    confirmation.setText(
        QString("Удалить пользовательскую политику «%1» и все записи "
                "истории и резервных копий, созданные по этой политике?")
            .arg(name));

    QPushButton *deleteButton =
        confirmation.addButton("Удалить", QMessageBox::DestructiveRole);
    confirmation.addButton("Отмена", QMessageBox::RejectRole);
    confirmation.exec();

    if (confirmation.clickedButton() != deleteButton)
        return;

    try {
        m_storage.removeRecordsByPolicy(name);
        m_policyManager.removeCustom(name);
        refreshPolicyControls();
        showHistory();

        QMessageBox::information(
            this,
            "Политика удалена",
            "Политика и связанные записи удалены из истории и резервных копий.");
    } catch (...) {
        showFailure(this, "удаление политики и связанных данных");
    }
}

void MainWindow::buildMainPage()
{
    auto *root = new QWidget;
    auto *rootLayout = new QHBoxLayout(root);
    rootLayout->setContentsMargins(12, 12, 12, 12);

    auto *sidebar = new QFrame;
    sidebar->setObjectName("Sidebar");
    sidebar->setFixedWidth(225);

    auto *sidebarLayout = new QVBoxLayout(sidebar);
    const QStringList menuItems = {
        "Проверить пароль",
        "История проверок",
        "Экспорт и резервная копия",
        "Управление политиками",
        "Удалить учётную запись",
        "Выход"
    };

    for (int index = 0; index < menuItems.size(); ++index) {
        auto *button = new QPushButton(menuItems.at(index));
        button->setObjectName("NavButton");
        button->setCheckable(index <= 3);
        m_navigationButtons.append(button);
        sidebarLayout->addWidget(button);

        connect(button, &QPushButton::clicked, this, [this, index] {
            if (index <= 3) {
                navigate(index);
                setActiveNavigation(index);
                return;
            }

            if (index == 4) {
                deleteCurrentAccount();
                return;
            }

            QMessageBox question(this);
            question.setWindowTitle("Выход");
            question.setText(
                "Выберите, что сделать: завершить работу программы "
                "или выйти только из учётной записи.");

            QPushButton *exitProgramButton =
                question.addButton(
                    "Выйти из программы",
                    QMessageBox::DestructiveRole);
            QPushButton *logoutButton =
                question.addButton(
                    "Выйти из учётной записи",
                    QMessageBox::ActionRole);
            question.addButton("Отмена", QMessageBox::RejectRole);
            question.exec();

            if (question.clickedButton() == exitProgramButton) {
                m_allowClose = true;
                close();
            } else if (question.clickedButton() == logoutButton) {
                m_authenticated = false;
                m_currentAccount = {};
                showAuthChoice();
            }
        });
    }

    sidebarLayout->addStretch();

    m_pages = new QStackedWidget;
    rootLayout->addWidget(sidebar);
    rootLayout->addWidget(m_pages, 1);

    // Страница проверки пароля.
    auto *checkPage = new QWidget;
    auto *checkLayout = new QVBoxLayout(checkPage);

    auto *checkTitle = new QLabel("Проверка пароля");
    checkTitle->setObjectName("Title");

    m_policyCombo = new QComboBox;
    auto *createPolicyButton = new QPushButton("Создать политику");

    auto *policyRow = new QHBoxLayout;
    policyRow->addWidget(m_policyCombo, 1);
    policyRow->addWidget(createPolicyButton);

    auto *loginInput = new QLineEdit;
    loginInput->setMaxLength(64);
    loginInput->setPlaceholderText("Логин, к которому относится проверка");

    auto *passwordInput = new QLineEdit;
    passwordInput->setMaxLength(4096);
    passwordInput->setEchoMode(QLineEdit::Password);
    passwordInput->setPlaceholderText(
        "Пароль проверяется в памяти и не сохраняется");

    auto *checkButton = new QPushButton("Проверить пароль");
    m_resultLabel = new QLabel;
    m_resultLabel->setWordWrap(true);

    checkLayout->addWidget(checkTitle);
    checkLayout->addWidget(new QLabel(
        "Выберите политику, затем введите логин и пароль. "
        "Каждая проверка сохраняется в личной истории; сам пароль не сохраняется."));
    checkLayout->addLayout(policyRow);
    checkLayout->addWidget(loginInput);
    checkLayout->addWidget(passwordInput);
    checkLayout->addWidget(checkButton);
    checkLayout->addWidget(m_resultLabel);
    checkLayout->addStretch();

    m_pages->addWidget(checkPage);
    refreshPolicyControls();

    connect(m_policyCombo,
            qOverload<int>(&QComboBox::currentIndexChanged),
            this,
            [this](int) {
        const auto selected =
            m_policyManager.find(m_policyCombo->currentData().toString());
        if (selected)
            m_policy = selected->policy;
    });

    connect(createPolicyButton, &QPushButton::clicked,
            this, [this] { showCreatePolicyDialog(); });

    connect(checkButton, &QPushButton::clicked, this,
            [this, loginInput, passwordInput] {
        const QString login = loginInput->text().trimmed();
        QString secret = passwordInput->text();
        passwordInput->clear();

        if (login.isEmpty()) {
            secret.fill(QChar(0));
            QMessageBox::warning(
                this, "Проверьте ввод", "Введите логин.");
            return;
        }

        try {
            const auto selected =
                m_policyManager.find(m_policyCombo->currentData().toString());

            if (!selected)
                throw std::runtime_error("Выберите доступную политику.");

            Record record =
                Evaluator::evaluate(secret, login, selected->policy);
            secret.fill(QChar(0));
            record.key =
                QUuid::createUuid().toString(QUuid::WithoutBraces);

            m_storage.add(record);

            const int minLength =
                selected->policy.rules.value("minLength").toInt(12);

            QString adviceText;
            if (record.advice.isEmpty()) {
                adviceText = "Советы по улучшению: нет.";
            } else {
                adviceText = "Советы по улучшению:\n• " +
                    record.advice.join("\n• ");
            }

            m_resultLabel->setText(
                QString(
                    "Результат сохранён в истории.\n"
                    "Политика: %1\n"
                    "Логин: %2\n"
                    "Оценка: %3/100\n"
                    "Длина: %4 символов\n"
                    "Желаемая минимальная длина: %5 символов\n"
                    "Классы: %6\n"
                    "Энтропия (непредсказуемость пароля): %7 бит\n"
                    "Сложность: %8\n%9")
                    .arg(record.policyName)
                    .arg(record.label)
                    .arg(record.score)
                    .arg(record.length)
                    .arg(minLength)
                    .arg(classNames(record.classMask))
                    .arg(record.entropyBits, 0, 'f', 1)
                    .arg(Evaluator::complexityName(record.score))
                    .arg(adviceText));

            showHistory();
        } catch (...) {
            secret.fill(QChar(0));
            showFailure(this, "проверка и сохранение результата");
        }
    });

    // Страница истории проверок.
    auto *historyPage = new QWidget;
    auto *historyLayout = new QVBoxLayout(historyPage);

    auto *historyTitle = new QLabel("История проверок");
    historyTitle->setObjectName("Title");

    auto *historyHint = new QLabel(
        "Здесь отображаются оценки по введённому логину и применённой "
        "политике. Каждая проверка является отдельной записью.");
    historyHint->setObjectName("Hint");
    historyHint->setWordWrap(true);

    auto *loginFilter = new QLineEdit;
    loginFilter->setPlaceholderText("Поиск по логину");

    auto *policyFilter = new QLineEdit;
    policyFilter->setPlaceholderText("Поиск по политике");

    auto *sortCombo = new QComboBox;
    sortCombo->addItems({
        "Сначала новые",
        "Сначала старые",
        "Оценка по возрастанию",
        "Оценка по убыванию"
    });

    auto *complexityFilter = new QComboBox;
    complexityFilter->addItems({
        "Все оценки",
        "Низкая сложность",
        "Средняя сложность",
        "Высокая сложность"
    });

    auto *showHistoryButton = new QPushButton("Показать историю");
    auto *deleteCheckButton =
        new QPushButton("Удалить выбранную проверку");

    m_historyEmptyLabel = new QLabel("Проверок пока нет.");
    m_historyEmptyLabel->setObjectName("Hint");

    m_historyTable = makeHistoryTable(historyPage);

    auto *historyControls = new QHBoxLayout;
    historyControls->addWidget(showHistoryButton);
    historyControls->addWidget(deleteCheckButton);

    historyLayout->addWidget(historyTitle);
    historyLayout->addWidget(historyHint);
    historyLayout->addWidget(loginFilter);
    historyLayout->addWidget(policyFilter);
    historyLayout->addWidget(sortCombo);
    historyLayout->addWidget(complexityFilter);
    historyLayout->addLayout(historyControls);
    historyLayout->addWidget(m_historyEmptyLabel);
    historyLayout->addWidget(m_historyTable, 1);

    m_pages->addWidget(historyPage);

    connect(showHistoryButton, &QPushButton::clicked, this,
            [this, loginFilter, policyFilter, sortCombo, complexityFilter] {
        try {
            QVector<Record> records = m_storage.all();

            const QString filterText =
                loginFilter->text().trimmed().toCaseFolded();
            const QString policyText =
                policyFilter->text().trimmed().toCaseFolded();

            records.erase(
                std::remove_if(
                    records.begin(), records.end(),
                    [&filterText, &policyText, complexityFilter](
                        const Record &record) {
                        if (!filterText.isEmpty() &&
                            !record.label.toCaseFolded().contains(filterText)) {
                            return true;
                        }

                        if (!policyText.isEmpty() &&
                            !record.policyName.toCaseFolded().contains(policyText)) {
                            return true;
                        }

                        const int filterIndex =
                            complexityFilter->currentIndex();

                        if (filterIndex == 1)
                            return record.score >= 40;
                        if (filterIndex == 2)
                            return record.score < 40 || record.score >= 70;
                        if (filterIndex == 3)
                            return record.score < 70;

                        return false;
                    }),
                records.end());

            const int sortIndex = sortCombo->currentIndex();
            if (sortIndex == 0) {
                std::sort(records.begin(), records.end(),
                          [](const Record &a, const Record &b) {
                    return a.checkedAt > b.checkedAt;
                });
            } else if (sortIndex == 1) {
                std::sort(records.begin(), records.end(),
                          [](const Record &a, const Record &b) {
                    return a.checkedAt < b.checkedAt;
                });
            } else if (sortIndex == 2) {
                std::sort(records.begin(), records.end(),
                          [](const Record &a, const Record &b) {
                    return a.score < b.score;
                });
            } else {
                std::sort(records.begin(), records.end(),
                          [](const Record &a, const Record &b) {
                    return a.score > b.score;
                });
            }

            refreshHistory(records);
        } catch (...) {
            showFailure(this, "чтение истории проверок");
        }
    });

    connect(deleteCheckButton, &QPushButton::clicked, this, [this] {
        const int row = m_historyTable->currentRow();
        if (row < 0) {
            QMessageBox::information(
                this,
                "Удаление проверки",
                "Сначала выберите запись в истории.");
            return;
        }

        QMessageBox question(this);
        question.setWindowTitle("Подтверждение");
        question.setText("Удалить выбранную проверку из истории?");

        QPushButton *deleteButton =
            question.addButton("Удалить", QMessageBox::DestructiveRole);
        question.addButton("Отмена", QMessageBox::RejectRole);
        question.exec();

        if (question.clickedButton() != deleteButton)
            return;

        const QString key =
            m_historyTable->item(row, 0)->data(Qt::UserRole).toString();

        try {
            m_storage.remove(key);
            showHistory();
            QMessageBox::information(
                this, "Готово", "Проверка удалена из истории.");
        } catch (...) {
            showFailure(this, "удаление проверки");
        }
    });

    // Страница экспорта и резервного копирования.
    auto *exportPage = new QWidget;
    auto *exportLayout = new QVBoxLayout(exportPage);

    auto *exportTitle = new QLabel("Экспорт и резервная копия");
    exportTitle->setObjectName("Title");

    auto *jsonButton = new QPushButton("Экспортировать JSON");
    auto *textButton = new QPushButton("Экспортировать TXT");
    auto *backupButton = new QPushButton("Создать резервную копию");
    auto *restoreButton =
        new QPushButton("Восстановить последнюю копию");

    exportLayout->addWidget(exportTitle);
    exportLayout->addWidget(jsonButton);
    exportLayout->addWidget(textButton);
    exportLayout->addWidget(backupButton);
    exportLayout->addWidget(restoreButton);
    exportLayout->addWidget(new QLabel(
        "В отчёты включается история проверок, но не сами пароли."));
    exportLayout->addStretch();

    m_pages->addWidget(exportPage);

    const auto exportHistory = [this](bool asJson) {
        const QString exportsDirectory = m_dataDirectory + "/exports";
        if (!QDir().mkpath(exportsDirectory)) {
            showFailure(this, "создание каталога экспорта");
            return;
        }

        const QString fileName = asJson ? "history.json" : "history.txt";
        const QString filter = asJson
            ? "Файл JSON (*.json)"
            : "Текстовый файл (*.txt)";

        const QString path = QFileDialog::getSaveFileName(
            this,
            "Сохранить отчёт",
            exportsDirectory + "/" + fileName,
            filter);

        if (path.isEmpty())
            return;

        if (!exportPathAllowed(path)) {
            QMessageBox::warning(
                this,
                "Недопустимый путь",
                "Путь находится вне разрешённого каталога.");
            return;
        }

        try {
            const QVector<Record> records = m_storage.all();
            if (asJson)
                Exporter::writeJson(path, records);
            else
                Exporter::writeText(path, records);

            QMessageBox::information(
                this, "Экспорт", "Отчёт сохранён.");
        } catch (...) {
            showFailure(this, asJson ? "экспорт JSON" : "экспорт TXT");
        }
    };

    connect(jsonButton, &QPushButton::clicked, this,
            [exportHistory] { exportHistory(true); });
    connect(textButton, &QPushButton::clicked, this,
            [exportHistory] { exportHistory(false); });

    connect(backupButton, &QPushButton::clicked, this, [this] {
        if (!backupDirectoryAllowed()) {
            QMessageBox::warning(
                this,
                "Недопустимый путь",
                "Путь находится вне разрешённого каталога.");
            return;
        }

        try {
            m_storage.backupAll();
            QMessageBox::information(
                this,
                "Резервная копия",
                "Резервная копия истории создана.");
        } catch (...) {
            showFailure(this, "создание резервной копии");
        }
    });

    connect(restoreButton, &QPushButton::clicked, this, [this] {
        QMessageBox confirmation(this);
        confirmation.setWindowTitle("Подтверждение");
        confirmation.setText(
            "Заменить текущую историю последней резервной копией?");

        QPushButton *yesButton =
            confirmation.addButton("Да", QMessageBox::YesRole);
        confirmation.addButton("Нет", QMessageBox::NoRole);
        confirmation.exec();

        if (confirmation.clickedButton() != yesButton)
            return;

        try {
            m_storage.restoreLatestBackup();
            showHistory();
            QMessageBox::information(
                this,
                "Восстановление",
                "История восстановлена из резервной копии.");
        } catch (...) {
            showFailure(this, "восстановление резервной копии");
        }
    });

    // Страница управления политиками.
    auto *policyPage = new QWidget;
    auto *policyLayout = new QVBoxLayout(policyPage);

    auto *policyTitle = new QLabel("Управление политиками");
    policyTitle->setObjectName("Title");

    auto *policyHint = new QLabel(
        "Базовые политики доступны для выбора, но не удаляются. "
        "При удалении пользовательской политики удаляются также записи "
        "истории и соответствующие резервные копии.");
    policyHint->setObjectName("Hint");
    policyHint->setWordWrap(true);

    m_policyList = new QListWidget;
    auto *createManagedPolicyButton =
        new QPushButton("Создать новую политику");
    m_deletePolicyButton =
        new QPushButton("Удалить выбранную политику");
    m_deletePolicyButton->setEnabled(false);

    auto *policyButtons = new QHBoxLayout;
    policyButtons->addWidget(createManagedPolicyButton);
    policyButtons->addWidget(m_deletePolicyButton);

    policyLayout->addWidget(policyTitle);
    policyLayout->addWidget(policyHint);
    policyLayout->addWidget(m_policyList, 1);
    policyLayout->addLayout(policyButtons);

    m_pages->addWidget(policyPage);

    connect(createManagedPolicyButton, &QPushButton::clicked,
            this, [this] { showCreatePolicyDialog(); });

    connect(m_policyList, &QListWidget::currentItemChanged,
            this, [this](QListWidgetItem *current, QListWidgetItem *) {
        m_deletePolicyButton->setEnabled(
            current &&
            current->data(Qt::UserRole + 1).toBool());
    });

    connect(m_deletePolicyButton, &QPushButton::clicked,
            this, &MainWindow::deleteSelectedPolicy);

    refreshPolicyControls();

    setCentralWidget(root);
    showHistory();
    navigate(0);
    setActiveNavigation(0);
}

void MainWindow::refreshHistory(const QVector<Record> &records)
{
    if (!m_historyTable)
        return;

    fillHistoryTable(m_historyTable, records);
    const bool empty = records.isEmpty();

    m_historyEmptyLabel->setVisible(empty);
    m_historyTable->setVisible(!empty);
}

void MainWindow::showHistory()
{
    if (!m_historyTable)
        return;

    try {
        QVector<Record> records = m_storage.all();
        std::sort(records.begin(), records.end(),
                  [](const Record &a, const Record &b) {
            return a.checkedAt > b.checkedAt;
        });
        refreshHistory(records);
    } catch (...) {
        showFailure(this, "чтение истории проверок");
    }
}

void MainWindow::navigate(int page)
{
    if (m_pages && page >= 0 && page < m_pages->count())
        m_pages->setCurrentIndex(page);
}

void MainWindow::setActiveNavigation(int index)
{
    for (int current = 0; current < m_navigationButtons.size(); ++current) {
        QPushButton *button = m_navigationButtons.at(current);
        const bool active = current == index;
        button->setChecked(active);
        button->setProperty("active", active);
        button->style()->unpolish(button);
        button->style()->polish(button);
        button->update();
    }
}

void MainWindow::deleteCurrentAccount()
{
    QMessageBox confirmation(this);
    confirmation.setWindowTitle("Удаление учётной записи");
    confirmation.setText(
        "Удалить учётную запись и всю её историю проверок? "
        "Это действие нельзя отменить.");

    QPushButton *deleteButton =
        confirmation.addButton("Удалить", QMessageBox::DestructiveRole);
    confirmation.addButton("Отмена", QMessageBox::RejectRole);
    confirmation.exec();

    if (confirmation.clickedButton() != deleteButton)
        return;

    try {
        const QString accountKey = m_currentAccount.key;
        m_storage.deleteAccountData(accountKey);
        m_auth.removeAccount(accountKey);

        m_authenticated = false;
        m_currentAccount = {};
        showAuthChoice();

        QMessageBox::information(
            this,
            "Готово",
            "Учётная запись и её история удалены.");
    } catch (...) {
        showFailure(this, "удаление учётной записи");
    }
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (!m_authenticated || m_allowClose) {
        event->accept();
        return;
    }

    QMessageBox question(this);
    question.setWindowTitle("Выход");
    question.setText(
        "Выберите, что сделать: завершить работу программы "
        "или выйти только из учётной записи.");

    QPushButton *exitProgramButton =
        question.addButton(
            "Выйти из программы",
            QMessageBox::DestructiveRole);
    QPushButton *logoutButton =
        question.addButton(
            "Выйти из учётной записи",
            QMessageBox::ActionRole);
    question.addButton("Отмена", QMessageBox::RejectRole);
    question.exec();

    if (question.clickedButton() == exitProgramButton) {
        m_allowClose = true;
        event->accept();
    } else if (question.clickedButton() == logoutButton) {
        m_authenticated = false;
        m_currentAccount = {};
        showAuthChoice();
        event->ignore();
    } else {
        event->ignore();
    }
}
