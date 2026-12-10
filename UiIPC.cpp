#include "UiIPC.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <QDebug>

UiIPC::UiIPC(DriveToast *toast, ThreatWindow *threatWin, QObject *parent) 
    : QObject(parent), m_toast(toast), m_threatWin(threatWin)
{
    m_socket = new QLocalSocket(this);
    connect(m_socket, &QLocalSocket::readyRead, this, &UiIPC::onReadyRead);
    connect(m_socket, &QLocalSocket::disconnected, this, &UiIPC::onDisconnected);
}

void UiIPC::connectToService()
{

    // Abort previous dangling connection state before retrying
    if (m_socket->state() != QLocalSocket::UnconnectedState) {
        m_socket->abort();
    }

    m_socket->connectToServer("TrueShield_IPC");
    
    if (m_socket->waitForConnected(1000)) {
        qDebug() << "✅ Successfully connected to TrueShield Background Service!";
    } else {
        qDebug() << "⚠️ Service not running. Retrying in 5 seconds...";
        // Auto-reconnect if the service isn't up yet
        QTimer::singleShot(5000, this, &UiIPC::connectToService);
    }
}

void UiIPC::onDisconnected()
{
    qDebug() << "🔌 Disconnected from service. Attempting to reconnect...";
    QTimer::singleShot(3000, this, &UiIPC::connectToService);
}

void UiIPC::onReadyRead()
{
    while (m_socket->canReadLine()) {
        QByteArray data = m_socket->readLine();
        QJsonDocument doc = QJsonDocument::fromJson(data);
        
        if (doc.isObject()) {
            processMessage(doc.object());
        }
    }
}

void UiIPC::requestPathScan(const QString &targetPath)
{
    if (m_socket && m_socket->state() == QLocalSocket::ConnectedState) {
        QJsonObject msg;
        msg["command"] = "SCAN_PATH";
        msg["path"] = targetPath;

        m_socket->write(QJsonDocument(msg).toJson(QJsonDocument::Compact) + "\n");
        m_socket->flush();
        qDebug() << "🎯 [ON-DEMAND SCAN REQUEST SENT]:" << targetPath;
    } else {
        qDebug() << "⚠️ Cannot request scan: Not connected to TrueShield Background Service.";
    }
}


void UiIPC::processMessage(const QJsonObject &msg)
{
    QString event = msg["event"].toString();

    // 1. Threat Found
    if (event == "THREAT_DETECTED") {
        QString path = msg["file_path"].toString();
        QString threat = msg["threat_name"].toString();
        
        // This safely triggers the UI window we built earlier
        m_threatWin->addThreat(path, threat);
    } 
    // 2. USB Connected
    else if (event == "USB_SCANNING") {
        QString drive = msg["drive"].toString();
        QString label = msg["label"].toString();
        m_toast->showScanning(drive, label);
    }
    // 2. USB Connected No Scanning (used when protection is disabled)
    else if (event == "USB_CONNECTED") {
        QString drive = msg["drive"].toString();
        QString label = msg["label"].toString();
        m_toast->showNewDevice(drive, label);
    }

    // 3. USB Clean
    else if (event == "USB_CLEAN") {
        QString drive = msg["drive"].toString();
        m_toast->showClean(drive);
    }
    //4. USB Disconnected
    else if (event == "USB_DISCONNECTED") {
        QString drive = msg["drive"].toString();
        m_toast->showDisconnected(drive);
    }
    //4. USB Threat Detected
    else if (event == "USB_THREAT_DETECTED") {
        QString drive = msg["drive"].toString();
        m_toast->showThreatDetected(drive);
    }
}