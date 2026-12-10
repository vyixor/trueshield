#include <QCoreApplication>
#include <QRandomGenerator>
#include <QTcpSocket>
#include <QProcess>
#include <QFile>
#include <QDebug>
#include <QDir>

#include "scanqueuemanager.h"
#include "filemonitor.h"
#include "tempmonitor.h"
#include "registrymonitor.h"
#include "drivemonitor.h"
#include "ServiceIPC.h"

static QString exeDir;

void startServices(QCoreApplication *app)
{
    // --- VIRUS DATABASE UPDATE (Asynchronous/Non-blocking) ---
    int roll = QRandomGenerator::global()->bounded(1, 4);
    if (roll == 3) {
        QTcpSocket *socket = new QTcpSocket(app);

        QObject::connect(socket, &QTcpSocket::connected, [socket, app]() {
            qDebug() << "🌐 [INTERNET CONNECTED]: Running freshclam update...";

            // Database update
            QString freshclamPath = exeDir + "/cav/freshclam.exe";
            if (QFile::exists(freshclamPath)) {
                QProcess::startDetached(freshclamPath, QStringList(), exeDir + "/cav");
            }

            socket->deleteLater();
        });

        QObject::connect(socket, &QAbstractSocket::errorOccurred, [socket](QAbstractSocket::SocketError) {
            qDebug() << "🔌 [NO INTERNET]: Skipping database update.";
            socket->deleteLater();
        });

        socket->connectToHost("8.8.8.8", 53);
    }

    // 1. Core Engine & IPC Server
    ScanQueueManager *queueManager = new ScanQueueManager(app);
    queueManager->setClamscanPath(exeDir + "/cav/clamscan.exe");

    ServiceIPC *ipcServer = new ServiceIPC(app);
    ipcServer->startServer();

    // 2. Monitors (Must NOT have a parent object because they internally use moveToThread)
    FileMonitor    *fileMon  = new FileMonitor();
    TempMonitor    *tempMon  = new TempMonitor();
    RegistryMonitor *regMon  = new RegistryMonitor();
    DriveMonitor   *driveMon = new DriveMonitor();

    // --- PIPELINES ---
    QObject::connect(fileMon,  &FileMonitor::fileDetected,     queueManager, &ScanQueueManager::enqueueFile);
    QObject::connect(tempMon,  &TempMonitor::fileDetected,     queueManager, &ScanQueueManager::enqueueFile);
    QObject::connect(regMon,   &RegistryMonitor::fileDetected, queueManager, &ScanQueueManager::enqueueFile);
    QObject::connect(driveMon, &DriveMonitor::fileDetected,    queueManager, &ScanQueueManager::enqueueFile);

    QObject::connect(queueManager, &ScanQueueManager::engineIdle,     driveMon,  &DriveMonitor::onEngineIdle);
    QObject::connect(queueManager, &ScanQueueManager::threatDetected, ipcServer, &ServiceIPC::broadcastThreat);

    QObject::connect(driveMon, &DriveMonitor::driveConnected,        ipcServer, &ServiceIPC::broadcastUsbScanning);
    QObject::connect(driveMon, &DriveMonitor::driveScanClean,        ipcServer, &ServiceIPC::broadcastUsbClean);
    QObject::connect(driveMon, &DriveMonitor::driveScanThreatsFound, ipcServer, &ServiceIPC::broadcastUsbThreatsFound);
    QObject::connect(driveMon, &DriveMonitor::driveDisconnected,     ipcServer, &ServiceIPC::broadcastUsbDisconnected);
    QObject::connect(queueManager, &ScanQueueManager::threatDetected, driveMon,  &DriveMonitor::onThreatDetected);

    // 3. Start Tasks
    fileMon->startMonitoring();
    tempMon->startMonitoring();
    regMon->startMonitoring();
    driveMon->startMonitoring();

    qDebug() << "🚀 TrueShield Background Security Service operational!";
}

int main(int argc, char *argv[])
{


    QCoreApplication a(argc, argv);

    exeDir = QCoreApplication::applicationDirPath();

    qDebug() << "service temp path =" + QDir::tempPath();
    startServices(&a);
    return a.exec();
}
