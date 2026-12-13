#pragma once

#include "auth.h"
#include "model.h"
#include "policymanager.h"
#include "storage.h"

#include <QMainWindow>
#include <QVector>

class QCloseEvent;
class QComboBox;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QStackedWidget;
class QTableWidget;

class MainWindow : public QMainWindow {
public:
    MainWindow();

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    QString m_dataDirectory;
    Auth m_auth;
    Storage m_storage;
    PolicyManager m_policyManager;
    Policy m_policy;
    AccountInfo m_currentAccount;

    bool m_authenticated = false;
    bool m_allowClose = false;

    QStackedWidget *m_pages = nullptr;
    QTableWidget *m_historyTable = nullptr;
    QLabel *m_resultLabel = nullptr;
    QLabel *m_historyEmptyLabel = nullptr;
    QComboBox *m_policyCombo = nullptr;
    QListWidget *m_policyList = nullptr;
    QPushButton *m_deletePolicyButton = nullptr;
    QVector<QPushButton *> m_navigationButtons;

    void loadPolicy();
    void showAuthChoice();
    void showLoginDialog();
    void showRegistrationDialog(const QString &prefilledLogin = QString());
    void finishLogin(const AccountInfo &account);

    void buildMainPage();
    void refreshHistory(const QVector<Record> &records);
    void showHistory();
    void navigate(int page);
    void setActiveNavigation(int index);

    void refreshPolicyControls(const QString &preferredName = QString());
    bool showCreatePolicyDialog();
    void deleteSelectedPolicy();

    bool exportPathAllowed(const QString &path) const;
    bool backupDirectoryAllowed() const;
    void deleteCurrentAccount();
};
