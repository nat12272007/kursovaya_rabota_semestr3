#include "mainwindow.h"

#include <QApplication>
#include <QCoreApplication>
#include <QIcon>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    QCoreApplication::setOrganizationName("Tenzor");
    QCoreApplication::setApplicationName("PasswordPolicyChecker");

    QApplication::setApplicationDisplayName(
        "Проверка парольных политик");

    QCoreApplication::setApplicationVersion("1.0");

    app.setWindowIcon(QIcon(":/icons/app-icon.png"));
    app.setDesktopFileName("password-policy-checker");

    MainWindow window;
    window.show();

    return app.exec();
}
