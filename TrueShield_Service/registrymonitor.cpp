#include "registrymonitor.h"
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QDebug>
#include "scanqueuemanager.h"

RegistryMonitor::RegistryMonitor(QObject *parent) : QObject(parent)
{
    m_pollTimer = new QTimer(this);

    // Startup & Persistence Keys
    m_startupPaths << "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"
                   << "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce"
                   << "HKEY_LOCAL_MACHINE\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"
                   << "HKEY_LOCAL_MACHINE\\Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce"
                   << "HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Run"
                   << "HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\RunOnce";

    // Installed Software Keys
    m_uninstallPaths << "HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall"
                     << "HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall"
                     << "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall";

    connect(m_pollTimer, &QTimer::timeout, this, &RegistryMonitor::checkRegistry);
}

void RegistryMonitor::startMonitoring()
{
    // Take baseline snapshot silently on first launch
    scanStartupKeys();
    scanUninstallKeys();

    // Start active polling
    m_pollTimer->start(2000);
    qDebug() << "🛡️ Registry Protection Active! Tracking Startup & Uninstall keys.";
}

void RegistryMonitor::checkRegistry()
{
    scanStartupKeys();
    scanUninstallKeys();
}

QString RegistryMonitor::extractExecutablePath(const QString &commandLine)
{
    QString trimmed = commandLine.trimmed();
    if (trimmed.isEmpty()) return QString();

    // 1. Strip Icon Indices (e.g., "C:\Path\App.exe,0" -> "C:\Path\App.exe")
    if (trimmed.contains(',')) {
        int commaIdx = trimmed.lastIndexOf(',');
        bool isNumber = false;
        trimmed.mid(commaIdx + 1).trimmed().toInt(&isNumber);
        if (isNumber) {
            trimmed = trimmed.left(commaIdx).trimmed();
        }
    }

    // 2. Handle Quoted Paths (e.g., "C:\Program Files\App\app.exe" /arg)
    if (trimmed.startsWith('"')) {
        int nextQuote = trimmed.indexOf('"', 1);
        if (nextQuote != -1) {
            QString extracted = trimmed.mid(1, nextQuote - 1);
            extracted = QDir::cleanPath(extracted);

            if (QFile::exists(extracted) && QFileInfo(extracted).isFile()) {
                return extracted;
            }
        }
    }

    // 3. Handle Unquoted Paths with Spaces or Arguments
    QStringList parts = trimmed.split(' ', Qt::SkipEmptyParts);
    QString candidate;
    for (int i = 0; i < parts.size(); ++i) {
        candidate = candidate.isEmpty() ? parts[i] : candidate + " " + parts[i];

        QString cleanCandidate = candidate;
        cleanCandidate.remove('"');
        cleanCandidate = QDir::cleanPath(cleanCandidate);

        if (QFile::exists(cleanCandidate) && QFileInfo(cleanCandidate).isFile()) {
            return cleanCandidate;
        }
    }

    return QString();
}

void RegistryMonitor::scanStartupKeys()
{
    for (const QString &regPath : m_startupPaths) {
        QSettings reg(regPath, QSettings::NativeFormat);
        QMap<QString, QString> currentEntries;

        const QStringList keys = reg.allKeys();
        for (const QString &keyName : keys) {
            currentEntries.insert(keyName, reg.value(keyName).toString());
        }

        // FIX: Check if we already have a baseline BEFORE touching the map
        if (m_startupSnapshots.contains(regPath)) {
            QMap<QString, QString> previousEntries = m_startupSnapshots.value(regPath);

            for (auto it = currentEntries.constBegin(); it != currentEntries.constEnd(); ++it) {
                const QString &name = it.key();
                const QString &command = it.value();

                bool isNew = !previousEntries.contains(name);
                bool isModified = previousEntries.contains(name) && previousEntries[name] != command;

                if (isNew || isModified) {
                    qDebug() << "🚨 [STARTUP PERSISTENCE" << (isNew ? "ADDED]" : "MODIFIED]") << "Key:" << regPath;
                    qDebug() << "   └─ Name:" << name << "| Command:" << command;

                    QString targetExe = extractExecutablePath(command);
                    if (!targetExe.isEmpty() && QFile::exists(targetExe) && QFileInfo(targetExe).isFile()) {
                        // GUARD: Only emit if protection is enabled
                        if (!ScanQueueManager::instance()->isDropScans()) {
                        qDebug() << "   └─ 🎯 Verified existing file sent to scanner:" << targetExe;
                        emit fileDetected(targetExe);
                        }else{
                            qDebug() << "REALTIME PROTECTION DISABLED";
                        }
                    }
                }
            }

            for (auto it = previousEntries.constBegin(); it != previousEntries.constEnd(); ++it) {
                if (!currentEntries.contains(it.key())) {
                    qDebug() << "🗑️ [STARTUP PERSISTENCE REMOVED] Key:" << regPath;
                    qDebug() << "   └─ Name:" << it.key();
                }
            }
        }

        // Save current snapshot
        m_startupSnapshots[regPath] = currentEntries;
    }
}

void RegistryMonitor::scanUninstallKeys()
{
    for (const QString &regPath : m_uninstallPaths) {
        QSettings reg(regPath, QSettings::NativeFormat);
        QMap<QString, QString> currentApps;

        const QStringList appGroups = reg.childGroups();

        // FIX: Verify baseline exists upfront
        bool hasBaseline = m_uninstallSnapshots.contains(regPath);
        QMap<QString, QString> previousApps;
        if (hasBaseline) {
            previousApps = m_uninstallSnapshots.value(regPath);
        }

        for (const QString &appGroup : appGroups) {
            reg.beginGroup(appGroup);
            QString displayName = reg.value("DisplayName").toString();

            if (!displayName.isEmpty()) {
                currentApps.insert(appGroup, displayName);

                if (hasBaseline && !previousApps.contains(appGroup)) {
                    qDebug() << "📦 [NEW APP INSTALLED]:" << displayName << "(" << appGroup << ")";

                    QString iconPath = reg.value("DisplayIcon").toString();
                    QString uninstallCmd = reg.value("UninstallString").toString();

                    QString exeToScan = extractExecutablePath(iconPath);
                    if (exeToScan.isEmpty()) exeToScan = extractExecutablePath(uninstallCmd);

                    if (!exeToScan.isEmpty() && QFile::exists(exeToScan) && QFileInfo(exeToScan).isFile()) {
                        // GUARD: Only emit if protection is enabled
                        if (!ScanQueueManager::instance()->isDropScans()) {
                          qDebug() << "   └─ 🎯 Verified binary sent to scanner:" << exeToScan;
                          emit fileDetected(exeToScan);
                        }else{
                            qDebug() << "REALTIME PROTECTION DISABLED";
                        }
                    }
                }
            }
            reg.endGroup();
        }

        if (hasBaseline) {
            for (auto it = previousApps.constBegin(); it != previousApps.constEnd(); ++it) {
                if (!currentApps.contains(it.key())) {
                    qDebug() << "❌ [APP UNINSTALLED]:" << it.value();
                }
            }
        }

        // Save current snapshot
        m_uninstallSnapshots[regPath] = currentApps;
    }
}