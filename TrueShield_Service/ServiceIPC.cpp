#include "ServiceIPC.h"
#include "quarantinemanager.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDebug>

// Win32 headers required for cross-session pipe security override
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>

ServiceIPC::ServiceIPC(QObject *parent) : QObject(parent)
{
    m_server = new QLocalServer(this);
    connect(m_server, &QLocalServer::newConnection, this, &ServiceIPC::onNewConnection);
}

ServiceIPC::~ServiceIPC()
{
    m_server->close();
}

void ServiceIPC::startServer()
{
    // Remove any dead pipe left over from a previous crash
    QLocalServer::removeServer("TrueShield_IPC");

    // Keep the default pipe ACL: only SYSTEM and Administrators can send commands.
    // The UI runs elevated (see app.manifest). Do not open this pipe to Everyone,
    // the service deletes files as SYSTEM on request.
    if (m_server->listen("TrueShield_IPC")) {
        qDebug() << "📡 IPC Server started. Waiting for TrueShield UI to connect...";
    } else {
        qDebug() << "❌ Failed to start IPC Server:" << m_server->errorString();
    }
}


//void ServiceIPC::setScanQueueManager(ScanQueueManager *manager)
//{
//    m_scanQueueManager = manager;
//}


void ServiceIPC::onNewConnection()
{
    QLocalSocket *client = m_server->nextPendingConnection();
    connect(client, &QLocalSocket::disconnected, this, &ServiceIPC::onClientDisconnected);

    // Listen for incoming commands from the UI (Quarantine / Delete actions)
    connect(client, &QLocalSocket::readyRead, this, [this, client]() {
        while (client->canReadLine()) {
            QByteArray data = client->readLine();
            QJsonDocument doc = QJsonDocument::fromJson(data);
            if (!doc.isObject()) continue;

            QJsonObject cmd = doc.object();
            QString action = cmd["command"].toString();
            QString filePath = cmd["file_path"].toString();
            QString threatName = cmd["threat_name"].toString();

            if (action == "QUARANTINE_FILE") {
                QuarantineManager qm;
                QuarantineEntry entry;
                QString error;

                // Force close process & quarantine as SYSTEM
                qm.closeProcessTreeForPath(filePath);
                if (qm.quarantineFile(filePath, threatName, entry, error)) {
                    qDebug() << "🛡️ [IPC ACTION]: Successfully Quarantined ->" << filePath;
                } else {
                    qDebug() << "❌ [IPC ACTION FAILED]:" << error;
                }
            }
            else if (action == "DELETE_FILE") {
                QuarantineManager qm;
                qm.closeProcessTreeForPath(filePath); // Kill running process first

                if (QFile::remove(filePath)) {
                    qDebug() << "🗑️ [IPC ACTION]: Permanently Deleted ->" << filePath;
                } else {
                    qDebug() << "❌ [IPC ACTION FAILED]: Could not delete ->" << filePath;
                }
            }
            else if (action == "DISABLE_PROTECTION") {
                qDebug() << "🛡️ [IPC ACTION]: Real-time protection disabled. Dropping scans & purging queues.";
                ScanQueueManager::instance()->setDropScans(true);
            }
            else if (action == "ENABLE_PROTECTION") {
                qDebug() << "🛡️ [IPC ACTION]: Real-time protection enabled. Resuming scan intake.";
                ScanQueueManager::instance()->setDropScans(false);
            }
            // --- ADD SCAN_PATH HANDLER if on-demand scan via UI is wired to this side ---
            else if (action == "SCAN_PATH") {
                QString targetPath = cmd["path"].toString();
                qDebug() << "🎯 [IPC ACTION]: On-demand scan requested for ->" << targetPath;
                // TODO: emit signal or enqueue into ScanQueueManager
            }
        }
    });

    m_clients.append(client);
    qDebug() << "💻 TrueShield UI connected to Background Service!";
}

void ServiceIPC::onClientDisconnected()
{
    QLocalSocket *client = qobject_cast<QLocalSocket*>(sender());
    if (client) {
        m_clients.removeAll(client);
        client->deleteLater();
        qDebug() << "💻 TrueShield UI disconnected.";
    }
}

void ServiceIPC::sendToClients(const QJsonObject &payload)
{
    if (m_clients.isEmpty()) return; // If UI is closed, do nothing!

    QJsonDocument doc(payload);
    QByteArray data = doc.toJson(QJsonDocument::Compact) + "\n"; // Newline as delimiter

    for (QLocalSocket *client : std::as_const(m_clients)) {
        if (client->state() == QLocalSocket::ConnectedState) {
            client->write(data);
            client->flush();
        }
    }
}

// --- Trigger these from your Scanners ---

void ServiceIPC::broadcastThreat(const QString &filePath, const QString &threatName)
{
    QJsonObject msg;
    msg["event"] = "THREAT_DETECTED";
    msg["file_path"] = filePath;
    msg["threat_name"] = threatName;
    sendToClients(msg);
}

void ServiceIPC::broadcastUsbScanning(const QString &driveLetter, const QString &label)
{
    QJsonObject msg;
    msg["event"] = "USB_SCANNING";

    // GUARD: Broadcast a different message if protection is disabled
    if (ScanQueueManager::instance()->isDropScans()) {
        msg["event"] = "USB_CONNECTED";
    }
    msg["drive"] = driveLetter;
    msg["label"] = label;
    sendToClients(msg);
}

void ServiceIPC::broadcastUsbClean(const QString &driveLetter)
{
    QJsonObject msg;
    msg["event"] = "USB_CLEAN";
    msg["drive"] = driveLetter;
    sendToClients(msg);
}

void ServiceIPC::broadcastUsbDisconnected(const QString &driveLetter)
{
    QJsonObject msg;
    msg["event"] = "USB_DISCONNECTED";
    msg["drive"] = driveLetter;
    sendToClients(msg);
}

void ServiceIPC::broadcastUsbThreatsFound(const QString &driveLetter) {
    QJsonObject msg;
    msg["event"] = "USB_THREAT_DETECTED";
    msg["drive"] = driveLetter;
    sendToClients(msg);
}
