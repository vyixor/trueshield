#ifndef UIIPC_H
#define UIIPC_H

#include <QObject>
#include <QLocalSocket>
#include "drivetoast.h"
#include "threatwindow.h"

class UiIPC : public QObject
{
    Q_OBJECT
public:
    explicit UiIPC(DriveToast *toast, ThreatWindow *threatWin, QObject *parent = nullptr);

    void connectToService();

    void requestPathScan(const QString &targetPath);

private slots:
    void onReadyRead();
    void onDisconnected();

private:
    void processMessage(const QJsonObject &msg);

    QLocalSocket *m_socket;
    DriveToast *m_toast;
    ThreatWindow *m_threatWin;
};

#endif // UIIPC_H