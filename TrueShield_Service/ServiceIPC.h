#ifndef SERVICEIPC_H
#define SERVICEIPC_H

#include <QObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QJsonObject>
#include <QJsonDocument>
#include "scanqueuemanager.h"

class ServiceIPC : public QObject
{
    Q_OBJECT
public:
    explicit ServiceIPC(QObject *parent = nullptr);
    ~ServiceIPC();

    void startServer();
    //void setScanQueueManager(ScanQueueManager *manager);

public slots:
    // Slots to connect to your ScanQueueManager and DriveMonitor
    void broadcastThreat(const QString &filePath, const QString &threatName);
    void broadcastUsbScanning(const QString &driveLetter, const QString &label);
    void broadcastUsbClean(const QString &driveLetter);
    void broadcastUsbDisconnected(const QString &driveLetter);
    void broadcastUsbThreatsFound(const QString &driveLetter);

private slots:
    void onNewConnection();
    void onClientDisconnected();

private:
    void sendToClients(const QJsonObject &payload);

    QLocalServer *m_server;
    QList<QLocalSocket*> m_clients;

    //ScanQueueManager *m_scanQueueManager = nullptr;
};

#endif // SERVICEIPC_H