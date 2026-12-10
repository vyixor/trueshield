#include "filemonitor.h"
#include <QFileSystemWatcher>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QDebug>


#include "scanqueuemanager.h"

FileMonitor::FileMonitor(QObject *parent) : QObject(parent)
{
    m_watcher = new QFileSystemWatcher(this);
    m_queueTimer = new QTimer(this);

    m_targetExtensions << "exe" << "lnk" << "bat" << "ps1" << "msi";

    // Set our safe memory cap
    m_maxWatchLimit = 500;


    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, &FileMonitor::onDirectoryChanged);
    connect(m_queueTimer, &QTimer::timeout, this, &FileMonitor::processQueueBatch);
}


void FileMonitor::startMonitoring()
{
    m_baseDirs.clear();

    // 1. Target the root Users directory
    QDir usersDir("C:/Users");
    if (usersDir.exists()) {
        QStringList userFolders = usersDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);

        // System/Windows default profiles to skip
        static const QStringList ignoredProfiles = {
            "Public", "Default", "Default User", "All Users",
            "systemprofile", "LocalService", "NetworkService"
        };

        // Standard user locations to protect
        static const QStringList targetSubDirs = {
            "Desktop", "Downloads", "Documents", "Videos", "Music"
        };

        // 2. Scan every real user account on the machine
        for (const QString &userName : userFolders) {
            if (ignoredProfiles.contains(userName, Qt::CaseInsensitive)) {
                continue;
            }

            QString userBasePath = usersDir.absoluteFilePath(userName);

            for (const QString &subDir : targetSubDirs) {
                QString fullPath = QDir::cleanPath(userBasePath + "/" + subDir);
                if (QDir(fullPath).exists()) {
                    m_baseDirs << fullPath;
                }
            }
        }
    }

    // 3. Register watches for all discovered base directories
    for (const QString &baseDir : m_baseDirs) {
        if (!baseDir.isEmpty() && QDir(baseDir).exists()) {
            watchDirectory(baseDir);
            enqueueSubdirectories(baseDir, 50);
        }
    }

    qDebug() << "🚀 Instant Protection Active across" << m_baseDirs.size()
             << "user directory targets! Max Memory Cap:" << m_maxWatchLimit << "directories.";

    m_queueTimer->start(10);
}


void FileMonitor::watchDirectory(const QString &path)
{
    if (!m_watcher->directories().contains(path)) {

        // 1. Check our limits and make room if necessary
        enforceWatchLimit();

        // 2. Add the path safely
        m_watcher->addPath(path);
        takeSnapshot(path);

        // 3. Track its priority for future eviction (Base dirs are ignored/protected)
        if (!m_baseDirs.contains(path)) {
            // CaseInsensitive check because Windows paths don't care about casing

                m_watchedUserDirs.append(path); // Medium Priority

        }
    }
}

// Memory Manager: Removes old paths to respect the limit cap
void FileMonitor::enforceWatchLimit()
{
    while (m_watcher->directories().size() >= m_maxWatchLimit) {
        if (!m_watchedUserDirs.isEmpty()) {
            // If all Temp folders are gone, evict oldest User folder
            unwatchDirectory(m_watchedUserDirs.takeFirst());
        }
        else {
            // Only Base Directories remain (we never evict these). Break out.
            break;
        }
    }
}

void FileMonitor::unwatchDirectory(const QString &path)
{
    m_watcher->removePath(path);
    m_states.remove(path);
    //qDebug() << "🗑️ [MEMORY CAP]: Evicted old directory to make room ->" << path;
}

void FileMonitor::enqueueSubdirectories(const QString &basePath, int limit)
{
    QDir dir(basePath);
    QFileInfoList subDirs = dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);

    int count = 0;
    for (const QFileInfo &info : subDirs) {
        if (count >= limit) break;

        QString subDirPath = info.absoluteFilePath();
        if (!m_watcher->directories().contains(subDirPath) && !m_dirQueue.contains(subDirPath)) {
            m_dirQueue.enqueue(subDirPath);
            count++;
        }
    }
}

void FileMonitor::processQueueBatch()
{
    int batchSize = 5;

    while (!m_dirQueue.isEmpty() && batchSize > 0) {
        QString dirToWatch = m_dirQueue.dequeue();
        watchDirectory(dirToWatch);
        batchSize--;
    }

    if (m_dirQueue.isEmpty()) {
        m_queueTimer->stop();
        qDebug() << "✅ Queue complete. Currently watching" << m_watcher->directories().size() << "directories.";
    }
}

void FileMonitor::onDirectoryChanged(const QString &dirPath)
{
    QDir dir(dirPath);

    // If the directory was deleted by the user, clean up our tracking lists!
    if (!dir.exists()) {
        m_states.remove(dirPath);
        m_watchedUserDirs.removeAll(dirPath);
        return;
    }

    QStringList currentSubDirs = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &subDirName : currentSubDirs) {
        QString fullSubDirPath = dirPath + "/" + subDirName;
        if (!m_watcher->directories().contains(fullSubDirPath)) {
            //qDebug() << "📂 [NEW FOLDER]:" << fullSubDirPath;
            watchDirectory(fullSubDirPath);
            enqueueSubdirectories(fullSubDirPath, 50);

            if (!m_queueTimer->isActive()) {
                m_queueTimer->start(10);
            }
        }
    }

    QFileInfoList currentFiles = dir.entryInfoList(QDir::Files);
    QMap<QString, QDateTime> currentState;

    for (const QFileInfo &info : currentFiles) {
        QString ext = info.suffix().toLower();
        if (m_targetExtensions.contains(ext)) {
            currentState.insert(info.absoluteFilePath(), info.lastModified());
        }
    }

    QMap<QString, QDateTime> previousState = m_states[dirPath];

    for (auto it = currentState.constBegin(); it != currentState.constEnd(); ++it) {
        const QString &filePath = it.key();
        // Verify file exists on disk and is a file (not a folder)
        if (QFile::exists(filePath) && QFileInfo(filePath).isFile()) {
         // GUARD: Only emit if protection is enabled
         if (!ScanQueueManager::instance()->isDropScans()) {
         if (!previousState.contains(filePath)) {
            qDebug() << "🟢 [NEW/COPIED] :" << filePath;
            emit fileDetected(filePath); // Send to scanner queue
         } else if (previousState[filePath] != it.value()) {
            qDebug() << "🟡 [MODIFIED]   :" << filePath;
            emit fileDetected(filePath); // Send to scanner queue
        }
         }else{
             qDebug() << "REALTIME PROTECTION DISABLED";
         }
       }
    }

    for (auto it = previousState.constBegin(); it != previousState.constEnd(); ++it) {
        if (!currentState.contains(it.key())) {
            qDebug() << "🔴 [REMOVED/MOVED]:" << it.key();
        }
    }

    m_states[dirPath] = currentState;
}

void FileMonitor::takeSnapshot(const QString &dirPath)
{
    QDir dir(dirPath);
    QFileInfoList currentFiles = dir.entryInfoList(QDir::Files);
    QMap<QString, QDateTime> state;

    for (const QFileInfo &info : currentFiles) {
        if (m_targetExtensions.contains(info.suffix().toLower())) {
            state.insert(info.absoluteFilePath(), info.lastModified());
        }
    }
    m_states[dirPath] = state;
}