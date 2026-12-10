#ifndef DRIVETOAST_H
#define DRIVETOAST_H

#include <QWidget>
#include <QLabel>
#include <QPushButton>
#include <QPropertyAnimation>
#include <QTimer>

class DriveToast : public QWidget
{
    Q_OBJECT
public:
    explicit DriveToast(QWidget *parent = nullptr);

    void showScanning(const QString &driveLetter, const QString &label);
    void showNewDevice(const QString &driveLetter, const QString &label);
    void showClean(const QString &driveLetter);
    void showDisconnected(const QString &driveLetter);

    void showThreatDetected(const QString &driveLetter);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void slideUp();
    void slideDownAndClose();

    QLabel *m_titleLabel;
    QLabel *m_statusLabel;
    QPushButton *m_closeBtn;
    QPropertyAnimation *m_animation;
    QTimer *m_autoCloseTimer;
};

#endif // DRIVETOAST_H