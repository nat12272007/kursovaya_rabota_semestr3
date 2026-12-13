#pragma once

#include <QDialog>

class QLabel;
class QPushButton;

class QrCodeDialog : public QDialog {
public:
    explicit QrCodeDialog(QWidget *parent = nullptr);

private:
    QLabel *m_qrLabel = nullptr;
    QLabel *m_statusLabel = nullptr;
    QPushButton *m_openLinkButton = nullptr;
    QString m_downloadUrl;
};
