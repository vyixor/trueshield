#include <QApplication>
#include <QFileInfo>
#include <QCommandLineParser>
#include <QCommandLineOption>
#include <QLocalServer>
#include <QLocalSocket>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <QDebug>
#include <QTranslator>
#include <QIcon>
#include <QDir>
#include "mainwindow.h"
#include "drivetoast.h"
#include "threatwindow.h"
#include "UiIPC.h"
#include "langsettings.h"

const QString SINGLE_INSTANCE_KEY = "TrueShield_GUI_SingleInstance";

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);

    //get app path
    QString appDir = QCoreApplication::applicationDirPath();
    app.setWindowIcon(QIcon(appDir + "/icons/TrueShield.ico"));

    //translate
    QString lang = loadOrCreateLangSetting(); // "fr" or "en"
    QString transDir = appDir + "/trueshield_fr.qm";
    QTranslator translator;
    if (lang == "fr") {

        if (translator.load(transDir)) {
            app.installTranslator(&translator);
        }
    }
    // "en" = default, no translator needed


    // ---------------------------------------------------------
    // 1. Parse Command Line Arguments
    // ---------------------------------------------------------
    QCommandLineParser parser;
    parser.setApplicationDescription("TrueShield Security UI");
    parser.addHelpOption();
    
    // Add --start-minimized flag option
    QCommandLineOption minimizedOption("start-minimized", "Start application minimized to system tray.");
    parser.addOption(minimizedOption);

    parser.addPositionalArgument("target", "Path to file or folder to scan.");
    parser.process(app);

    const QStringList positionalArgs = parser.positionalArguments();
    QString targetPath = positionalArgs.isEmpty() ? "" : positionalArgs.first();
    bool startMinimized = parser.isSet(minimizedOption);

    // ---------------------------------------------------------
    // 2. Check if TrueShield GUI is already running
    // ---------------------------------------------------------
    QLocalSocket socket;
    socket.connectToServer(SINGLE_INSTANCE_KEY);

    if (socket.waitForConnected(500)) {
        // TrueShield IS running! Forward target path to existing instance & exit immediately
        if (!targetPath.isEmpty()) {
            QJsonObject msg;
            msg["path"] = targetPath;
            socket.write(QJsonDocument(msg).toJson(QJsonDocument::Compact) + "\n");
            socket.flush();
            socket.waitForBytesWritten(1000);
        }
        qDebug() << "ℹ️ TrueShield is already running. Signal forwarded to primary instance.";
        return 0; // Exit this secondary process!
    }

    // ---------------------------------------------------------
    // 3. First Instance Setup
    // ---------------------------------------------------------
    // Clean up leftover server files if previously force-killed
    QLocalServer::removeServer(SINGLE_INSTANCE_KEY);

    QLocalServer guiServer;
    if (!guiServer.listen(SINGLE_INSTANCE_KEY)) {
        qDebug() << "⚠️ Failed to start GUI Single Instance Server:" << guiServer.errorString();
    }

    MainWindow window;
    
    // Show window only if --start-minimized was not passed
    if (!startMinimized) {
        window.show();
    }

    DriveToast *toast = new DriveToast();
    ThreatWindow *threatWin = new ThreatWindow();

    UiIPC ipcListener(toast, threatWin);
    ipcListener.connectToService();

    // Listen for scan paths sent from secondary instances (when user right-clicks while UI is open)
    QObject::connect(&guiServer, &QLocalServer::newConnection, [&]() {
        QLocalSocket *clientSocket = guiServer.nextPendingConnection();
        if (!clientSocket) return;

        // Note: we pass &window into this lambda instead of &ipcListener
        QObject::connect(clientSocket, &QLocalSocket::readyRead, [clientSocket, &window]() {
            while (clientSocket->canReadLine()) {
                QByteArray data = clientSocket->readLine();
                QJsonDocument doc = QJsonDocument::fromJson(data);
                if (doc.isObject()) {
                    QString path = doc.object()["path"].toString();
                    if (!path.isEmpty()) {

                        // Bring window to foreground
                        window.showNormal();
                        window.raise();
                        window.activateWindow();

                        // Trigger the scan directly in the GUI!
                        window.triggerRightClickScan(path);
                    }
                }
            }
        });
    });

    // ---------------------------------------------------------
    // 4. Initial Launch with Scan Argument (Right-click when closed)
    // ---------------------------------------------------------
    if (!targetPath.isEmpty()) {
        QFileInfo info(targetPath);
        if (info.exists()) {
            // If launched via right-click scan while closed, bring UI up
            window.showNormal();
            window.raise();
            window.activateWindow();
            window.triggerRightClickScan(targetPath);
        }
    }

    return app.exec();
}