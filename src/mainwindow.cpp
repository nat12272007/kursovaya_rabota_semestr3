#include "mainwindow.h"

#include "appinfo.h"
#include "evaluator.h"
#include "exporter.h"
#include "formatters.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputDialog>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QPainter>
#include <QPen>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSizePolicy>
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

using namespace std;

namespace {

void setButtonVariant(QPushButton *button, const QString &variant)
{
    if (!button)
        return;

    button->setProperty("variant", variant);
    button->style()->unpolish(button);
    button->style()->polish(button);
    button->update();
}

QPixmap makeMessageIcon(QMessageBox::Icon icon)
{
    QPixmap pixmap(42, 42);
    pixmap.fill(Qt::transparent);

    QColor color("#7e9fc8");
    QString symbol = "i";

    switch (icon) {
    case QMessageBox::Warning:
        color = QColor("#d39b42");
        symbol = "!";
        break;
    case QMessageBox::Critical:
        color = QColor("#d47f7f");
        symbol = "×";
        break;
    case QMessageBox::Question:
        color = QColor("#7e9fc8");
        symbol = "?";
        break;
    case QMessageBox::Information:
    case QMessageBox::NoIcon:
        color = QColor("#7e9fc8");
        symbol = "i";
        break;
    }

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);

    QPen pen(color);
    pen.setWidthF(2.0);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(QRectF(3, 3, 36, 36));

    painter.setFont(QFont("Open Sans", 20, QFont::DemiBold));
    painter.setPen(color);
    painter.drawText(QRectF(3, 2, 36, 37), Qt::AlignCenter, symbol);

    return pixmap;
}

void styleMessageBox(QMessageBox &box)
{
    if (box.icon() != QMessageBox::NoIcon)
        box.setIconPixmap(makeMessageIcon(box.icon()));

    for (QAbstractButton *abstractButton : box.buttons()) {
        auto *button = qobject_cast<QPushButton *>(abstractButton);
        if (!button)
            continue;

        switch (box.buttonRole(abstractButton)) {
        case QMessageBox::AcceptRole:
        case QMessageBox::YesRole:
        case QMessageBox::ApplyRole:
            setButtonVariant(button, "primary");
            break;

        case QMessageBox::DestructiveRole:
            setButtonVariant(button, "danger");
            break;

        default:
            setButtonVariant(button, "secondary");
            break;
        }
    }
}

void showStyledMessage(QWidget *parent,
                       const QString &title,
                       const QString &text,
                       QMessageBox::Icon icon)
{
    QMessageBox box(icon, title, text, QMessageBox::Ok, parent);
    styleMessageBox(box);
    box.exec();
}

void showFailure(QWidget *parent, const QString &operation)
{
    showStyledMessage(
        parent,
        "Операция не выполнена",
        QString("Не удалось выполнить: %1. "
                "Проверьте введённые данные и доступность файлов.")
            .arg(operation),
        QMessageBox::Warning);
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

QIcon makeSearchIcon()
{
    QPixmap pixmap(18, 18);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#718096"), 1.7));
    painter.drawEllipse(QRectF(2.5, 2.5, 9, 9));
    painter.drawLine(QPointF(10, 10), QPointF(15, 15));

    return QIcon(pixmap);
}

void addSearchIcon(QLineEdit *edit)
{
    if (edit)
        edit->addAction(makeSearchIcon(), QLineEdit::LeadingPosition);
}

QWidget *makeDropdownControl(QComboBox *combo,
                             QWidget *parent,
                             const QString &accessibleName)
{
    auto *container = new QWidget(parent);
    auto *layout = new QHBoxLayout(container);

    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    auto *arrowButton = new QPushButton("▾", container);
    arrowButton->setObjectName("DropdownButton");
    arrowButton->setFixedSize(38, 38);
    arrowButton->setToolTip(accessibleName);
    arrowButton->setAccessibleName(accessibleName);
    setButtonVariant(arrowButton, "dropdown");

    layout->addWidget(combo, 1);
    layout->addWidget(arrowButton);

    QObject::connect(
        arrowButton,
        &QPushButton::clicked,
        combo,
        &QComboBox::showPopup);

    return container;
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
        "Оценочная энтропия",
        "Оценка и сложность"
    });

    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(38);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    table->setShowGrid(false);

    return table;
}

//заполняет одну строку, один и тот же код используется при обычном просмотре истории, потоковом поиске и просмотре второго файла
void fillHistoryRow(QTableWidget *table, int row, const Record &record)
{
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
        table->setItem(
            row,
            column,
            new QTableWidgetItem(values.at(column)));
    }

    //скрытый UUID однозначно определяет запись, даже если логины совпадают
    table->item(row, 0)->setData(Qt::UserRole, record.key);
}

void fillHistoryTable(QTableWidget *table,
                      const QVector<Record> &records)
{
    table->setRowCount(records.size());

    for (int row = 0; row < records.size(); ++row)
        fillHistoryRow(table, row, records.at(row));
}

void appendHistoryRow(QTableWidget *table, const Record &record)
{
    const int row = table->rowCount();
    table->insertRow(row);
    fillHistoryRow(table, row, record);
}

void showStorageError(QWidget *parent, const exception &error)
{
    showStyledMessage(
        parent, "Операция не выполнена",
        QString::fromUtf8(error.what()), QMessageBox::Warning);
}

void updatePolicyCardSelection(QListWidget *list)
{
    if (!list)
        return;

    for (int index = 0; index < list->count(); ++index) {
        QListWidgetItem *item = list->item(index);
        QWidget *widget = list->itemWidget(item);

        if (!widget)
            continue;

        const bool active = item == list->currentItem();
        widget->setProperty("active", active);
        widget->style()->unpolish(widget);
        widget->style()->polish(widget);
        widget->update();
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
    setMinimumSize(820, 600);

    QApplication::setFont(QFont("Open Sans", 10));

    QFile style(":/style.qss");
    if (style.open(QIODevice::ReadOnly))
        qApp->setStyleSheet(QString::fromUtf8(style.readAll()));

    try {
        if (m_dataDirectory.isEmpty())
            throw runtime_error("Не удалось определить каталог данных.");

        m_storage.initialize();
        loadPolicy();
        showAuthChoice();

        if (m_policyManager.integrityFailureDetected()) {
            showStyledMessage(
                this,
                "Нарушена целостность файла политик",
                "Обнаружено несанкционированное изменение файла политик. "
                "Загружены стандартные настройки. "
                "Пожалуйста, обратитесь к администратору.",
                QMessageBox::Warning);
        }
    } catch (...) {
        showStyledMessage(
            this,
            "Ошибка",
            "Не удалось подготовить файлы приложения.",
            QMessageBox::Critical);

        QTimer::singleShot(0, qApp, &QApplication::quit);
    }
}

void MainWindow::loadPolicy()
{
    m_policyManager.load();

    const QVector<PolicyEntry> policies = m_policyManager.policies();
    if (policies.isEmpty())
        throw runtime_error("Не настроена ни одна политика.");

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
    auto *outerLayout = new QVBoxLayout(page);
    outerLayout->setContentsMargins(24, 24, 24, 24);
    outerLayout->addStretch();

    auto *content = new QWidget(page);
    content->setMinimumWidth(600);
    content->setMaximumWidth(680);

    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(14);

    auto *title = new QLabel(AppInfo::appDisplayName());
    title->setObjectName("Title");
    title->setAlignment(Qt::AlignCenter);
    title->setWordWrap(true);

    auto *description = new QLabel(
        "Выберите, хотите ли вы войти в существующую учётную запись "
        "или создать новую.");
    description->setWordWrap(true);
    description->setAlignment(Qt::AlignCenter);

    auto *loginButton = new QPushButton("Войти");
    auto *registerButton = new QPushButton("Создать учётную запись");
    auto *exitButton = new QPushButton("Выйти из программы");

    for (QPushButton *button : {
             loginButton, registerButton, exitButton
         }) {
        button->setFixedSize(340, 44);
    }

    setButtonVariant(loginButton, "primary");
    setButtonVariant(registerButton, "secondary");
    setButtonVariant(exitButton, "secondary");

    layout->addWidget(title);
    layout->addWidget(description);
    layout->addSpacing(10);
    layout->addWidget(loginButton, 0, Qt::AlignHCenter);
    layout->addWidget(registerButton, 0, Qt::AlignHCenter);
    layout->addWidget(exitButton, 0, Qt::AlignHCenter);

    outerLayout->addWidget(content, 0, Qt::AlignHCenter);
    outerLayout->addStretch();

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
    dialog.setMinimumWidth(420);

    auto *dialogLayout = new QVBoxLayout(&dialog);
    dialogLayout->setContentsMargins(24, 24, 24, 20);
    dialogLayout->setSpacing(14);

    auto *form = new QFormLayout;
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(12);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    auto *login = new QLineEdit;
    auto *password = new QLineEdit;

    login->setMaxLength(64);
    login->setPlaceholderText("Логин");

    password->setMaxLength(256);
    password->setEchoMode(QLineEdit::Password);
    password->setPlaceholderText("Пароль");

    form->addRow("Логин:", login);
    form->addRow("Пароль:", password);

    auto *buttonsLayout = new QHBoxLayout;
    buttonsLayout->addStretch();

    auto *cancel = new QPushButton("Отмена");
    auto *submit = new QPushButton("Войти");

    setButtonVariant(cancel, "secondary");
    setButtonVariant(submit, "primary");

    buttonsLayout->addWidget(cancel);
    buttonsLayout->addWidget(submit);

    dialogLayout->addLayout(form);
    dialogLayout->addLayout(buttonsLayout);

    connect(cancel, &QPushButton::clicked,
            &dialog, &QDialog::reject);

    connect(submit, &QPushButton::clicked, &dialog,
            [this, &dialog, login, password] {
        const QString enteredLogin = login->text().trimmed();
        QString enteredPassword = password->text();
        password->clear();

        if (enteredLogin.isEmpty()) {
            enteredPassword.fill(QChar(0));
            showStyledMessage(
                &dialog,
                "Проверьте ввод",
                "Введите логин.",
                QMessageBox::Warning);
            return;
        }

        try {
            if (!m_auth.accountExists(enteredLogin)) {
                enteredPassword.fill(QChar(0));

                QMessageBox question(&dialog);
                question.setWindowTitle("Учётная запись не найдена");
                question.setIcon(QMessageBox::Question);
                question.setText(
                    "Учётная запись с таким логином не найдена. "
                    "Создать новую?");

                QPushButton *createButton =
                    qobject_cast<QPushButton *>(
                        question.addButton(
                            "Создать учётную запись",
                            QMessageBox::AcceptRole));

                question.addButton("Отмена", QMessageBox::RejectRole);
                styleMessageBox(question);
                question.exec();

                if (question.clickedButton() == createButton) {
                    dialog.reject();
                    showRegistrationDialog(enteredLogin);
                }

                return;
            }

            const optional<AccountInfo> account =
                m_auth.authenticate(enteredLogin, enteredPassword);

            enteredPassword.fill(QChar(0));

            if (!account) {
                showStyledMessage(
                    &dialog,
                    "Вход не выполнен",
                    "Неверный пароль.",
                    QMessageBox::Warning);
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
    dialog.setMinimumWidth(500);

    auto *dialogLayout = new QVBoxLayout(&dialog);
    dialogLayout->setContentsMargins(24, 24, 24, 20);
    dialogLayout->setSpacing(14);

    auto *form = new QFormLayout;
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(12);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    auto *login = new QLineEdit(prefilledLogin);
    auto *password = new QLineEdit;
    auto *repeatPassword = new QLineEdit;

    login->setMaxLength(64);
    login->setPlaceholderText("Логин (до 64 симв.)");

    password->setMaxLength(Auth::MaxPasswordLength);
    password->setEchoMode(QLineEdit::Password);
    password->setPlaceholderText("Пароль (от 8 до 256 симв.)");

    repeatPassword->setMaxLength(Auth::MaxPasswordLength);
    repeatPassword->setEchoMode(QLineEdit::Password);
    repeatPassword->setPlaceholderText("Введите пароль ещё раз");

    form->addRow("Логин:", login);
    form->addRow("Пароль:", password);
    form->addRow("Повторите пароль:", repeatPassword);

    auto *buttonsLayout = new QHBoxLayout;
    buttonsLayout->addStretch();

    auto *cancelButton = new QPushButton("Отмена");
    auto *createButton = new QPushButton("Создать");

    setButtonVariant(cancelButton, "secondary");
    setButtonVariant(createButton, "primary");

    buttonsLayout->addWidget(cancelButton);
    buttonsLayout->addWidget(createButton);

    dialogLayout->addLayout(form);
    dialogLayout->addLayout(buttonsLayout);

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

            showStyledMessage(
                &dialog,
                "Проверьте ввод",
                "Введите логин.",
                QMessageBox::Warning);
            return;
        }

        if (enteredPassword.size() < Auth::MinPasswordLength) {
            enteredPassword.fill(QChar(0));
            repeated.fill(QChar(0));

            showStyledMessage(
                &dialog,
                "Проверьте пароль",
                QString("Пароль должен содержать не менее %1 символов.")
                    .arg(Auth::MinPasswordLength),
                QMessageBox::Warning);
            return;
        }

        if (enteredPassword != repeated) {
            enteredPassword.fill(QChar(0));
            repeated.fill(QChar(0));

            showStyledMessage(
                &dialog,
                "Проверьте ввод",
                "Пароли не совпадают.",
                QMessageBox::Warning);
            return;
        }

        repeated.fill(QChar(0));

        try {
            const AccountInfo account =
                m_auth.createAccount(enteredLogin, enteredPassword);

            enteredPassword.fill(QChar(0));
            dialog.accept();
            finishLogin(account);
        } catch (const exception &error) {
            enteredPassword.fill(QChar(0));

            showStyledMessage(
                &dialog,
                "Регистрация не выполнена",
                QString::fromUtf8(error.what()),
                QMessageBox::Warning);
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
            const int minLength =
                entry.policy.rules.value("minLength").toInt(12);

            QStringList requirements;

            if (entry.policy.rules.value("requireUpper").toBool())
                requirements << "прописные";
            if (entry.policy.rules.value("requireLower").toBool())
                requirements << "строчные";
            if (entry.policy.rules.value("requireDigit").toBool())
                requirements << "цифры";
            if (entry.policy.rules.value("requireSpecial").toBool())
                requirements << "спецсимволы";

            const QString typeText =
                entry.custom
                    ? "Пользовательская политика"
                    : "Базовая политика";

            const QString requirementsText =
                requirements.isEmpty()
                    ? "без дополнительных требований"
                    : requirements.join(", ");

            const QString details =
                QString("%1 · минимум %2 символов · %3")
                    .arg(typeText)
                    .arg(minLength)
                    .arg(requirementsText);

            auto *item = new QListWidgetItem;
            item->setData(Qt::UserRole, entry.policy.name);
            item->setData(Qt::UserRole + 1, entry.custom);
            item->setSizeHint(QSize(0, 68));
            m_policyList->addItem(item);

            auto *card = new QFrame;
            card->setObjectName("PolicyCard");
            card->setProperty("active", false);

            auto *cardLayout = new QVBoxLayout(card);
            cardLayout->setContentsMargins(12, 8, 12, 8);
            cardLayout->setSpacing(2);

            auto *nameLabel = new QLabel(entry.policy.name);
            nameLabel->setObjectName("PolicyCardName");
            nameLabel->setFont(QFont("Open Sans", 10, QFont::DemiBold));

            auto *detailsLabel = new QLabel(details);
            detailsLabel->setObjectName("PolicyCardDetails");
            detailsLabel->setWordWrap(true);

            cardLayout->addWidget(nameLabel);
            cardLayout->addWidget(detailsLabel);

            m_policyList->setItemWidget(item, card);
        }

        if (m_policyList->count() > 0)
            m_policyList->setCurrentRow(0);

        updatePolicyCardSelection(m_policyList);
    }
}

bool MainWindow::showCreatePolicyDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle("Создание политики");
    dialog.setMinimumWidth(520);

    auto *dialogLayout = new QVBoxLayout(&dialog);
    dialogLayout->setContentsMargins(24, 24, 24, 20);
    dialogLayout->setSpacing(14);

    auto *form = new QFormLayout;
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(12);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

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

    auto *rulesGroup = new QGroupBox("Требования к символам");
    auto *rulesLayout = new QVBoxLayout(rulesGroup);
    rulesLayout->setContentsMargins(12, 18, 12, 12);
    rulesLayout->setSpacing(6);
    rulesLayout->addWidget(requireUpper);
    rulesLayout->addWidget(requireLower);
    rulesLayout->addWidget(requireDigit);
    rulesLayout->addWidget(requireSpecial);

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
    form->addRow("", rulesGroup);
    form->addRow("Минимальная энтропия:", minEntropyInput);
    form->addRow("Минимальная оценка:", minScoreInput);

    auto *buttonsLayout = new QHBoxLayout;
    buttonsLayout->addStretch();

    auto *cancelButton = new QPushButton("Отмена");
    auto *createButton = new QPushButton("Создать");

    setButtonVariant(cancelButton, "secondary");
    setButtonVariant(createButton, "primary");

    buttonsLayout->addWidget(cancelButton);
    buttonsLayout->addWidget(createButton);

    dialogLayout->addLayout(form);
    dialogLayout->addLayout(buttonsLayout);

    connect(cancelButton, &QPushButton::clicked,
            &dialog, &QDialog::reject);

    connect(createButton, &QPushButton::clicked,
            &dialog, &QDialog::accept);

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
    } catch (const exception &error) {
        showStyledMessage(
            this,
            "Политика не создана",
            QString::fromUtf8(error.what()),
            QMessageBox::Warning);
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
        showStyledMessage(
            this,
            "Удаление политики",
            "Базовую политику удалить нельзя.",
            QMessageBox::Information);
        return;
    }

    QMessageBox confirmation(this);
    confirmation.setWindowTitle("Удаление политики");
    confirmation.setIcon(QMessageBox::Question);
    confirmation.setText(
        QString("Удалить пользовательскую политику «%1» и все записи "
                "истории, второго файла и резервных копий, созданные "
                "по этой политике?")
            .arg(name));

    QPushButton *deleteButton =
        qobject_cast<QPushButton *>(
            confirmation.addButton(
                "Удалить",
                QMessageBox::DestructiveRole));

    confirmation.addButton("Отмена", QMessageBox::RejectRole);
    styleMessageBox(confirmation);
    confirmation.exec();

    if (confirmation.clickedButton() != deleteButton)
        return;

    try {
        m_storage.removeRecordsByPolicy(name);
        m_policyManager.removeCustom(name);
        refreshPolicyControls();
        showHistory();

        showStyledMessage(
            this,
            "Политика удалена",
            "Политика и связанные записи удалены из истории, "
            "второго файла и резервных копий.",
            QMessageBox::Information);
    } catch (...) {
        showFailure(this, "удаление политики и связанных данных");
    }
}

void MainWindow::buildMainPage()
{
    auto *root = new QWidget;
    auto *rootLayout = new QHBoxLayout(root);
    rootLayout->setContentsMargins(16, 16, 16, 16);
    rootLayout->setSpacing(16);

    auto *sidebar = new QFrame;
    sidebar->setObjectName("Sidebar");
    sidebar->setFixedWidth(225);

    auto *sidebarLayout = new QVBoxLayout(sidebar);
    sidebarLayout->setContentsMargins(10, 12, 10, 12);
    sidebarLayout->setSpacing(6);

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
            question.setIcon(QMessageBox::Question);
            question.setText(
                "Выберите, что сделать: завершить работу программы "
                "или выйти только из учётной записи.");

            QPushButton *exitProgramButton =
                qobject_cast<QPushButton *>(
                    question.addButton(
                        "Выйти из программы",
                        QMessageBox::DestructiveRole));

            QPushButton *logoutButton =
                qobject_cast<QPushButton *>(
                    question.addButton(
                        "Выйти из учётной записи",
                        QMessageBox::ActionRole));

            question.addButton("Отмена", QMessageBox::RejectRole);
            styleMessageBox(question);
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

    auto *checkPage = new QWidget;
    auto *checkLayout = new QVBoxLayout(checkPage);
    checkLayout->setContentsMargins(24, 24, 24, 24);
    checkLayout->setSpacing(14);

    auto *checkTitle = new QLabel("Проверка пароля");
    checkTitle->setObjectName("Title");

    m_policyCombo = new QComboBox;

    auto *createPolicyButton = new QPushButton("+");
    createPolicyButton->setFixedSize(42, 42);
    createPolicyButton->setToolTip("Создать политику");
    createPolicyButton->setAccessibleName("Создать политику");
    setButtonVariant(createPolicyButton, "primary");

    auto *policyRow = new QHBoxLayout;
    policyRow->setSpacing(8);
    policyRow->addWidget(
        makeDropdownControl(
            m_policyCombo,
            checkPage,
            "Показать доступные политики"),
        1);
    policyRow->addWidget(createPolicyButton);

    auto *loginInput = new QLineEdit;
    loginInput->setMaxLength(64);
    loginInput->setPlaceholderText(
        "Логин, к которому относится проверка");

    auto *passwordInput = new QLineEdit;
    passwordInput->setMaxLength(4096);
    passwordInput->setEchoMode(QLineEdit::Password);
    passwordInput->setPlaceholderText(
        "Пароль проверяется в памяти и не сохраняется");

    auto *checkButton = new QPushButton("Проверить пароль");
    setButtonVariant(checkButton, "primary");

    m_resultLabel = new QLabel;
    m_resultLabel->setObjectName("ResultCard");
    m_resultLabel->setWordWrap(true);
    m_resultLabel->setTextFormat(Qt::PlainText);
    m_resultLabel->setVisible(false);

    checkLayout->addWidget(checkTitle);
    checkLayout->addWidget(new QLabel(
        "Выберите политику, затем введите логин и пароль. "
        "Каждая проверка сохраняется в личной истории; "
        "сам пароль не сохраняется."));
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
            this, [this] {
        showCreatePolicyDialog();
    });

    connect(checkButton, &QPushButton::clicked, this,
            [this, loginInput, passwordInput] {
        const QString login = loginInput->text().trimmed();
        QString secret = passwordInput->text();
        passwordInput->clear();

        if (login.isEmpty()) {
            secret.fill(QChar(0));
            showStyledMessage(
                this,
                "Проверьте ввод",
                "Введите логин.",
                QMessageBox::Warning);
            return;
        }

        try {
            const auto selected =
                m_policyManager.find(m_policyCombo->currentData().toString());

            if (!selected)
                throw runtime_error("Выберите доступную политику.");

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
                adviceText =
                    "Советы по улучшению:\n• " +
                    record.advice.join("\n• ");
            }

            const QString resultText =
                QString(
                    "Результат сохранён в истории.\n\n"
                    "Политика: %1\n\n"
                    "Логин: %2\n\n"
                    "Оценка: %3/100\n\n"
                    "Длина: %4 символов\n\n"
                    "Желаемая минимальная длина: %5 символов\n\n"
                    "Классы: %6\n\n"
                    "Оценочная энтропия: %7 бит\n\n"
                    "Сложность: %8\n\n"
                    "%9")
                    .arg(record.policyName)
                    .arg(record.label)
                    .arg(record.score)
                    .arg(record.length)
                    .arg(minLength)
                    .arg(classNames(record.classMask))
                    .arg(record.entropyBits, 0, 'f', 1)
                    .arg(Evaluator::complexityName(record.score))
                    .arg(adviceText);

            m_resultLabel->setText(resultText);
            m_resultLabel->setVisible(true);

            showHistory();
        } catch (...) {
            secret.fill(QChar(0));
            showFailure(this, "проверка и сохранение результата");
        }
    });

    auto *historyPage = new QWidget;
    auto *historyLayout = new QVBoxLayout(historyPage);
    historyLayout->setContentsMargins(24, 24, 24, 24);
    historyLayout->setSpacing(12);

    auto *historyTitle = new QLabel("История проверок");
    historyTitle->setObjectName("Title");

    auto *historyHint = new QLabel(
        "Здесь отображаются оценки по введённому логину и применённой "
        "политике. Каждая проверка является отдельной записью.");
    historyHint->setObjectName("Hint");
    historyHint->setWordWrap(true);

    auto *loginSearch = new QLineEdit;
    loginSearch->setMaxLength(64);
    loginSearch->setPlaceholderText("Введите полный логин");
    loginSearch->setToolTip("Точный поиск по логину без учёта регистра");
    addSearchIcon(loginSearch);

    auto *searchButton = new QPushButton("Найти по логину");
    setButtonVariant(searchButton, "primary");

    auto *searchLayout = new QHBoxLayout;
    searchLayout->addWidget(loginSearch, 1);
    searchLayout->addWidget(searchButton);

    auto *loginFilter = new QLineEdit;
    loginFilter->setPlaceholderText("Часть логина (фильтр)");
    addSearchIcon(loginFilter);

    auto *policyFilter = new QLineEdit;
    policyFilter->setPlaceholderText("Политика (фильтр)");
    addSearchIcon(policyFilter);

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
    auto *editCheckButton = new QPushButton("Изменить логин");
    auto *deleteCheckButton = new QPushButton("Удалить проверку");

    setButtonVariant(editCheckButton, "secondary");

    setButtonVariant(deleteCheckButton, "danger");

    m_historyEmptyLabel = new QLabel("Проверок пока нет.");
    m_historyEmptyLabel->setObjectName("Hint");

    m_historyTable = makeHistoryTable(historyPage);

    auto *filterLayout = new QHBoxLayout;
    filterLayout->setSpacing(8);
    filterLayout->addWidget(loginFilter, 1);
    filterLayout->addWidget(policyFilter, 1);
    filterLayout->addWidget(
        makeDropdownControl(
            sortCombo,
            historyPage,
            "Показать варианты сортировки"),
        1);
    filterLayout->addWidget(
        makeDropdownControl(
            complexityFilter,
            historyPage,
            "Показать фильтры сложности"),
        1);

    auto *historyControls = new QHBoxLayout;
    historyControls->addWidget(showHistoryButton);
    historyControls->addWidget(editCheckButton);
    historyControls->addWidget(deleteCheckButton);
    historyControls->addStretch();

    historyLayout->addWidget(historyTitle);
    historyLayout->addWidget(historyHint);
    historyLayout->addLayout(searchLayout);
    historyLayout->addLayout(filterLayout);
    historyLayout->addLayout(historyControls);
    historyLayout->addWidget(m_historyEmptyLabel);
    historyLayout->addWidget(m_historyTable, 1);

    m_pages->addWidget(historyPage);

    //поиск по ключу - отдельная файловая операция, не сортировка и не фильтрация массива, в таблицу поступают только совпадения
    const auto searchHistory = [this, loginSearch] {
        const QString login = loginSearch->text().trimmed();
        if (login.isEmpty()) {
            showStyledMessage(
                this, "Поиск", "Введите полный логин.",
                QMessageBox::Warning);
            return;
        }

        m_historyTable->setRowCount(0);
        m_historyTable->setUpdatesEnabled(false);

        try {
            const qsizetype count = m_storage.searchByLogin(
                login, [this](const Record &record) {
                    appendHistoryRow(m_historyTable, record);
                });

            m_historyEmptyLabel->setText(
                count == 0
                    ? QStringLiteral("Совпадений не найдено.")
                    : QString("Найдено записей: %1").arg(count));
            m_historyEmptyLabel->setVisible(true);
            m_historyTable->setVisible(count != 0);
            m_historyTable->setUpdatesEnabled(true);
        } catch (const exception &error) {
            //при повреждении файла не оставляем частичные результат
            m_historyTable->setRowCount(0);
            m_historyTable->setUpdatesEnabled(true);
            m_historyTable->setVisible(false);
            m_historyEmptyLabel->setText("Поиск не выполнен.");
            m_historyEmptyLabel->setVisible(true);
            showStorageError(this, error);
        } catch (...) {
            m_historyTable->setRowCount(0);
            m_historyTable->setUpdatesEnabled(true);
            m_historyTable->setVisible(false);
            m_historyEmptyLabel->setText("Поиск не выполнен.");
            m_historyEmptyLabel->setVisible(true);
            showFailure(this, "поиск по логину");
        }
    };

    connect(searchButton, &QPushButton::clicked, this, searchHistory);
    connect(loginSearch, &QLineEdit::returnPressed, this, searchHistory);

    connect(showHistoryButton, &QPushButton::clicked, this,
            [this, loginFilter, policyFilter, sortCombo, complexityFilter] {
        try {
            QVector<Record> records = m_storage.all();

            const QString filterText =
                loginFilter->text().trimmed().toCaseFolded();
            const QString policyText =
                policyFilter->text().trimmed().toCaseFolded();

            records.erase(
                remove_if(
                    records.begin(),
                    records.end(),
                    [&filterText, &policyText, complexityFilter](
                        const Record &record) {
                        if (!filterText.isEmpty() &&
                            !record.label.toCaseFolded().contains(filterText)) {
                            return true;
                        }

                        if (!policyText.isEmpty() &&
                            !record.policyName.toCaseFolded().contains(
                                policyText)) {
                            return true;
                        }

                        const int filterIndex =
                            complexityFilter->currentIndex();

                        if (filterIndex == 1)
                            return record.score >= 40;

                        if (filterIndex == 2) {
                            return record.score < 40 ||
                                   record.score >= 70;
                        }

                        if (filterIndex == 3)
                            return record.score < 70;

                        return false;
                    }),
                records.end());

            const int sortIndex = sortCombo->currentIndex();

            if (sortIndex == 0) {
                sort(records.begin(), records.end(),
                          [](const Record &a, const Record &b) {
                    return a.checkedAt > b.checkedAt;
                });
            } else if (sortIndex == 1) {
                sort(records.begin(), records.end(),
                          [](const Record &a, const Record &b) {
                    return a.checkedAt < b.checkedAt;
                });
            } else if (sortIndex == 2) {
                sort(records.begin(), records.end(),
                          [](const Record &a, const Record &b) {
                    return a.score < b.score;
                });
            } else {
                sort(records.begin(), records.end(),
                          [](const Record &a, const Record &b) {
                    return a.score > b.score;
                });
            }

            refreshHistory(records);
        } catch (...) {
            showFailure(this, "чтение истории проверок");
        }
    });

    connect(editCheckButton, &QPushButton::clicked, this, [this] {
        const int row = m_historyTable->currentRow();

        if (row < 0 || !m_historyTable->item(row, 0)) {
            showStyledMessage(
                this, "Изменение записи",
                "Сначала выберите запись в истории.",
                QMessageBox::Information);
            return;
        }

        const QString key =
            m_historyTable->item(row, 0)->data(Qt::UserRole).toString();

        try {
            //повторно читаем запись по её уникальному ключу, а не по номеру строки, который может измениться при сортировке
            const auto selected = m_storage.find(key);
            if (!selected)
                throw runtime_error("Запись не найдена.");

            QString newLabel = selected->label;
            while (true) {
                bool accepted = false;
                newLabel = QInputDialog::getText(
                    this, "Изменение записи",
                    "Введите новый логин (от 1 до 64 символов):",
                    QLineEdit::Normal, newLabel, &accepted).trimmed();

                if (!accepted)
                    return;

                if (!newLabel.isEmpty() && newLabel.size() <= 64)
                    break;

                showStyledMessage(
                    this, "Проверьте ввод",
                    "Логин должен содержать от 1 до 64 символов.",
                    QMessageBox::Warning);
            }

            if (newLabel == selected->label) {
                showStyledMessage(
                    this, "Изменение записи", "Логин не изменился.",
                    QMessageBox::Information);
                return;
            }

            QMessageBox confirmation(this);
            confirmation.setWindowTitle("Подтверждение изменения");
            confirmation.setIcon(QMessageBox::Question);
            confirmation.setTextFormat(Qt::PlainText);
            confirmation.setText(
                QString("Изменить логин выбранной проверки?\n\n"
                        "Старый логин: %1\nНовый логин: %2")
                    .arg(selected->label, newLabel));

            auto *saveButton = confirmation.addButton(
                "Сохранить", QMessageBox::AcceptRole);
            auto *cancelButton = confirmation.addButton(
                "Отмена", QMessageBox::RejectRole);
            confirmation.setDefaultButton(cancelButton);
            styleMessageBox(confirmation);
            confirmation.exec();

            if (confirmation.clickedButton() != saveButton)
                return;

            m_storage.updateLabel(key, newLabel);
            showHistory();

            showStyledMessage(
                this, "Готово", "Логин выбранной проверки изменён.",
                QMessageBox::Information);
        } catch (const exception &error) {
            showStorageError(this, error);
        } catch (...) {
            showFailure(this, "изменение записи");
        }
    });

    connect(deleteCheckButton, &QPushButton::clicked, this, [this] {
        const int row = m_historyTable->currentRow();

        if (row < 0) {
            showStyledMessage(
                this,
                "Удаление проверки",
                "Сначала выберите запись в истории.",
                QMessageBox::Information);
            return;
        }

        QMessageBox question(this);
        question.setWindowTitle("Подтверждение");
        question.setIcon(QMessageBox::Question);
        question.setText("Удалить выбранную проверку из истории?");

        QPushButton *deleteButton =
            qobject_cast<QPushButton *>(
                question.addButton(
                    "Удалить",
                    QMessageBox::DestructiveRole));

        question.addButton("Отмена", QMessageBox::RejectRole);
        styleMessageBox(question);
        question.exec();

        if (question.clickedButton() != deleteButton)
            return;

        const QString key =
            m_historyTable->item(row, 0)->data(Qt::UserRole).toString();

        try {
            m_storage.remove(key);
            showHistory();

            showStyledMessage(
                this,
                "Готово",
                "Проверка удалена из истории.",
                QMessageBox::Information);
        } catch (...) {
            showFailure(this, "удаление проверки");
        }
    });

    auto *exportPage = new QWidget;
    auto *exportLayout = new QVBoxLayout(exportPage);
    exportLayout->setContentsMargins(24, 24, 24, 24);
    exportLayout->setSpacing(14);

    auto *exportTitle = new QLabel("Экспорт и резервная копия");
    exportTitle->setObjectName("Title");

    auto *jsonButton = new QPushButton("Экспортировать JSON");
    auto *textButton = new QPushButton("Экспортировать TXT");
    auto *backupButton = new QPushButton("Создать резервную копию");
    auto *restoreButton =
        new QPushButton("Восстановить последнюю копию");

    auto *exportGroup = new QGroupBox("Экспорт данных");
    auto *exportGroupLayout = new QHBoxLayout(exportGroup);
    exportGroupLayout->setContentsMargins(12, 20, 12, 12);
    exportGroupLayout->addStretch();
    exportGroupLayout->addWidget(jsonButton);
    exportGroupLayout->addWidget(textButton);
    exportGroupLayout->addStretch();

    auto *backupGroup = new QGroupBox("Резервное копирование");
    auto *backupGroupLayout = new QHBoxLayout(backupGroup);
    backupGroupLayout->setContentsMargins(12, 20, 12, 12);
    backupGroupLayout->addStretch();
    backupGroupLayout->addWidget(backupButton);
    backupGroupLayout->addWidget(restoreButton);
    backupGroupLayout->addStretch();

    auto *selectionGroup = new QGroupBox("Второй бинарный файл");
    auto *selectionLayout = new QVBoxLayout(selectionGroup);
    selectionLayout->setContentsMargins(12, 20, 12, 12);

    auto *selectionHint = new QLabel(
        "Отбор проверок, не соответствующих парольной политике. "
        "Файл содержит результат последнего формирования; "
        "для обновления сформируйте его повторно.");
    selectionHint->setWordWrap(true);
    selectionHint->setObjectName("Hint");

    auto *createSelectionButton = new QPushButton("Сформировать второй файл");
    auto *viewSelectionButton = new QPushButton("Просмотреть второй файл");

    auto *selectionButtons = new QHBoxLayout;
    selectionButtons->addWidget(createSelectionButton);
    selectionButtons->addWidget(viewSelectionButton);
    selectionLayout->addWidget(selectionHint);
    selectionLayout->addLayout(selectionButtons);

    exportLayout->addWidget(exportTitle);
    exportLayout->addWidget(exportGroup);
    exportLayout->addWidget(backupGroup);
    exportLayout->addWidget(selectionGroup);
    exportLayout->addWidget(new QLabel(
        "В отчёты включается история проверок, но не сами пароли."));
    exportLayout->addStretch();

    m_pages->addWidget(exportPage);

    connect(createSelectionButton, &QPushButton::clicked, this, [this] {
        try {
            const qsizetype count = m_storage.createNoncompliantFile();

            showStyledMessage(
                this, "Второй файл сформирован",
                QString("Отобрано записей: %1.\n"
                        "Содержимое исходного файла не изменилось.")
                    .arg(count),
                QMessageBox::Information);
        } catch (const exception &error) {
            showStorageError(this, error);
        } catch (...) {
            showFailure(this, "формирование второго файла");
        }
    });

    connect(viewSelectionButton, &QPushButton::clicked, this, [this] {
        try {
            //читаем второй файл с диска, а не фильтруем текущую историю
            const QVector<Record> records = m_storage.readNoncompliantFile();

            QDialog dialog(this);
            dialog.setWindowTitle("Второй бинарный файл");
            dialog.resize(1000, 550);

            auto *layout = new QVBoxLayout(&dialog);
            auto *hint = new QLabel(
                records.isEmpty()
                    ? QStringLiteral("Во втором файле нет записей.")
                    : QString("Записей во втором файле: %1. "
                              "Все проверки не соответствуют политике.")
                          .arg(records.size()),
                &dialog);
            hint->setWordWrap(true);
            layout->addWidget(hint);

            auto *table = makeHistoryTable(&dialog);
            fillHistoryTable(table, records);
            table->setVisible(!records.isEmpty());
            layout->addWidget(table, 1);

            auto *closeButton = new QPushButton("Закрыть", &dialog);
            layout->addWidget(closeButton);
            connect(closeButton, &QPushButton::clicked,
                    &dialog, &QDialog::accept);

            dialog.exec();
        } catch (const exception &error) {
            showStorageError(this, error);
        } catch (...) {
            showFailure(this, "просмотр второго файла");
        }
    });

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
            showStyledMessage(
                this,
                "Недопустимый путь",
                "Путь находится вне разрешённого каталога.",
                QMessageBox::Warning);
            return;
        }

        try {
            const QVector<Record> records = m_storage.all();

            if (asJson)
                Exporter::writeJson(path, records);
            else
                Exporter::writeText(path, records);

            showStyledMessage(
                this,
                "Экспорт",
                "Отчёт сохранён.",
                QMessageBox::Information);
        } catch (...) {
            showFailure(this, asJson ? "экспорт JSON" : "экспорт TXT");
        }
    };

    connect(jsonButton, &QPushButton::clicked, this,
            [exportHistory] {
        exportHistory(true);
    });

    connect(textButton, &QPushButton::clicked, this,
            [exportHistory] {
        exportHistory(false);
    });

    connect(backupButton, &QPushButton::clicked, this, [this] {
        if (!backupDirectoryAllowed()) {
            showStyledMessage(
                this,
                "Недопустимый путь",
                "Путь находится вне разрешённого каталога.",
                QMessageBox::Warning);
            return;
        }

        try {
            m_storage.backupAll();

            showStyledMessage(
                this,
                "Резервная копия",
                "Резервная копия истории создана.",
                QMessageBox::Information);
        } catch (...) {
            showFailure(this, "создание резервной копии");
        }
    });

    connect(restoreButton, &QPushButton::clicked, this, [this] {
        QMessageBox confirmation(this);
        confirmation.setWindowTitle("Подтверждение");
        confirmation.setIcon(QMessageBox::Question);
        confirmation.setText(
            "Заменить текущую историю последней резервной копией?");

        QPushButton *yesButton =
            qobject_cast<QPushButton *>(
                confirmation.addButton("Да", QMessageBox::YesRole));

        confirmation.addButton("Нет", QMessageBox::NoRole);
        styleMessageBox(confirmation);
        confirmation.exec();

        if (confirmation.clickedButton() != yesButton)
            return;

        try {
            m_storage.restoreLatestBackup();
            showHistory();

            showStyledMessage(
                this,
                "Восстановление",
                "История восстановлена из резервной копии.",
                QMessageBox::Information);
        } catch (...) {
            showFailure(this, "восстановление резервной копии");
        }
    });

    auto *policyPage = new QWidget;
    auto *policyLayout = new QVBoxLayout(policyPage);
    policyLayout->setContentsMargins(24, 24, 24, 24);
    policyLayout->setSpacing(12);

    auto *policyTitle = new QLabel("Управление политиками");
    policyTitle->setObjectName("Title");

    auto *policyHint = new QLabel(
        "Базовые политики доступны для выбора, но не удаляются. "
        "При удалении пользовательской политики удаляются также связанные "
        "записи истории, второго файла и резервных копий.");
    policyHint->setObjectName("Hint");
    policyHint->setWordWrap(true);

    m_policyList = new QListWidget;
    m_policyList->setSpacing(4);
    m_policyList->setUniformItemSizes(false);

    auto *createManagedPolicyButton =
        new QPushButton("Создать новую политику");

    m_deletePolicyButton =
        new QPushButton("Удалить выбранную политику");
    m_deletePolicyButton->setEnabled(false);

    setButtonVariant(createManagedPolicyButton, "primary");
    setButtonVariant(m_deletePolicyButton, "secondary");

    auto *policyButtons = new QHBoxLayout;
    policyButtons->addWidget(createManagedPolicyButton);
    policyButtons->addWidget(m_deletePolicyButton);
    policyButtons->addStretch();

    policyLayout->addWidget(policyTitle);
    policyLayout->addWidget(policyHint);
    policyLayout->addWidget(m_policyList, 1);
    policyLayout->addLayout(policyButtons);

    m_pages->addWidget(policyPage);

    connect(createManagedPolicyButton, &QPushButton::clicked,
            this, [this] {
        showCreatePolicyDialog();
    });

    connect(m_policyList, &QListWidget::currentItemChanged,
            this, [this](QListWidgetItem *current, QListWidgetItem *) {
        m_deletePolicyButton->setEnabled(
            current && current->data(Qt::UserRole + 1).toBool());

        updatePolicyCardSelection(m_policyList);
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
    m_historyEmptyLabel->setText("Проверок пока нет или нет совпадений по фильтру.");
    m_historyEmptyLabel->setVisible(empty);
    m_historyTable->setVisible(!empty);
}

void MainWindow::showHistory()
{
    if (!m_historyTable)
        return;

    try {
        QVector<Record> records = m_storage.all();

        sort(records.begin(), records.end(),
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
    for (int current = 0;
         current < m_navigationButtons.size();
         ++current) {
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
    confirmation.setIcon(QMessageBox::Question);
    confirmation.setText(
        "Удалить учётную запись, всю её историю проверок "
        "и второй бинарный файл? Это действие нельзя отменить.");

    QPushButton *deleteButton =
        qobject_cast<QPushButton *>(
            confirmation.addButton(
                "Удалить",
                QMessageBox::DestructiveRole));

    confirmation.addButton("Отмена", QMessageBox::RejectRole);
    styleMessageBox(confirmation);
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

        showStyledMessage(
            this,
            "Готово",
            "Учётная запись и её история удалены.",
            QMessageBox::Information);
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
    question.setIcon(QMessageBox::Question);
    question.setText(
        "Выберите, что сделать: завершить работу программы "
        "или выйти только из учётной записи.");

    QPushButton *exitProgramButton =
        qobject_cast<QPushButton *>(
            question.addButton(
                "Выйти из программы",
                QMessageBox::DestructiveRole));

    QPushButton *logoutButton =
        qobject_cast<QPushButton *>(
            question.addButton(
                "Выйти из учётной записи",
                QMessageBox::ActionRole));

    question.addButton("Отмена", QMessageBox::RejectRole);
    styleMessageBox(question);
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
