#ifndef REGISTRYMONITOR_H
#define REGISTRYMONITOR_H

#include <QObject>
#include <QSettings>
#include <QTimer>
#include <QMap>
#include <QStringList>

class RegistryMonitor : public QObject
{
    Q_OBJECT
public:
    explicit RegistryMonitor(QObject *parent = nullptr);

signals:
    // Emitted whenever a new or modified executable/file is found in registry entries
    void fileDetected(const QString &filePath);

public slots:
    void startMonitoring();

private slots:
    void checkRegistry();

private:
    void scanStartupKeys();
    void scanUninstallKeys();

    // Parses raw registry command strings into clean, existing file paths
    QString extractExecutablePath(const QString &commandLine);

    QTimer *m_pollTimer;

    QStringList m_startupPaths;
    QStringList m_uninstallPaths;

    // Snapshot Maps: Path -> (Item Name -> Command / App Name)
    QMap<QString, QMap<QString, QString>> m_startupSnapshots;
    QMap<QString, QMap<QString, QString>> m_uninstallSnapshots;
};

#endif // REGISTRYMONITOR_H