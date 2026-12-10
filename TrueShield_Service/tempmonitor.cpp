#include "tempmonitor.h"
#include <QDir>
#include <QFileInfo>
#include <QDebug>
#include "scanqueuemanager.h"

TempMonitor::TempMonitor(QObject *parent) : QObject(parent)
{
    m_watcher = new QFileSystemWatcher(this);
    m_targetExtensions << "exe" << "lnk" << "bat" << "ps1" << "msi";

    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, &TempMonitor::onDirectoryChanged);
}

void TempMonitor::startMonitoring()
{
    m_tempRoots.clear();

    QString currentTemp = QDir::cleanPath(QDir::tempPath());
    QString systemTemp = QDir::cleanPath("C:/Windows/Temp");

    // 1. Check if current temp is already the system root temp (C:/Windows/Temp)
    if (currentTemp.compare(systemTemp, Qt::CaseInsensitive) == 0) {
        m_tempRoots.insert(currentTemp);
    } else {
        // Not root temp -> explicitly enforce system root temp first
        if (QDir(systemTemp).exists()) {
            m_tempRoots.insert(systemTemp);
        }
        if (QDir(currentTemp).exists()) {
            m_tempRoots.insert(currentTemp);
        }
    }

    // 2. Scan and collect remaining user profile temp folders
    QDir usersDir("C:/Users");
    if (usersDir.exists()) {
        QFileInfoList userFolders = usersDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
        for (const QFileInfo &folder : userFolders) {
            QString folderName = folder.fileName();
            if (folderName.contains("Public", Qt::CaseInsensitive) ||
                folderName.contains("Default", Qt::CaseInsensitive) ||
                folderName.contains("All Users", Qt::CaseInsensitive)) {
                continue;
            }

            QString uTemp = QDir::cleanPath(folder.absoluteFilePath() + "/AppData/Local/Temp");
            if (QDir(uTemp).exists()) {
                m_tempRoots.insert(uTemp);
            }
        }
    }

    // 3. Register all verified Temp roots and pick top base directories
    for (const QString &rootPath : m_tempRoots) {
        m_watcher->addPath(rootPath);
        takeSnapshot(rootPath);

        QDir rootDir(rootPath);
        QFileInfoList baseDirs = rootDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);

        int baseCount = 0;
        for (const QFileInfo &baseInfo : baseDirs) {
            if (baseCount >= MAX_BASE_DIRS) break;
            watchBaseDirectory(QDir::cleanPath(baseInfo.absoluteFilePath()));
            baseCount++;
        }
    }

    qDebug() << "🔥 TempMonitor Started on isolated thread. Watching" 
             << m_tempRoots.size() << "Temp roots and" 
             << m_baseQueue.size() << "base Temp folders.";
}

void TempMonitor::watchBaseDirectory(const QString &path)
{
    QString cleanPath = QDir::cleanPath(path);
    if (m_watcher->directories().contains(cleanPath)) return;

    m_watcher->addPath(cleanPath);
    takeSnapshot(cleanPath);
    m_baseQueue.enqueue(cleanPath);

    // Pick top 20 newest subdirectories for this base folder
    QDir dir(cleanPath);
    QFileInfoList subDirs = dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
    
    int subCount = 0;
    QQueue<QString> subQueue;
    for (const QFileInfo &subInfo : subDirs) {
        if (subCount >= MAX_SUB_DIRS) break;
        
        QString subDirPath = QDir::cleanPath(subInfo.absoluteFilePath());
        m_watcher->addPath(subDirPath);
        takeSnapshot(subDirPath);
        subQueue.enqueue(subDirPath);
        subCount++;
    }
    
    m_subDirQueues.insert(cleanPath, subQueue);
}

void TempMonitor::unwatchBaseDirectory(const QString &path)
{
    QString cleanPath = QDir::cleanPath(path);

    if (m_subDirQueues.contains(cleanPath)) {
        for (const QString &subDir : m_subDirQueues[cleanPath]) {
            unwatchDirectory(subDir);
        }
        m_subDirQueues.remove(cleanPath);
    }
    unwatchDirectory(cleanPath);
}

void TempMonitor::unwatchDirectory(const QString &path)
{
    QString cleanPath = QDir::cleanPath(path);
    m_watcher->removePath(cleanPath);
    m_states.remove(cleanPath);
}

void TempMonitor::onDirectoryChanged(const QString &dirPath)
{
    QString cleanDirPath = QDir::cleanPath(dirPath);
    QDir dir(cleanDirPath);

    if (!dir.exists()) {
        if (m_tempRoots.contains(cleanDirPath)) return; // Keep monitored root list intact
        
        m_baseQueue.removeAll(cleanDirPath);
        m_subDirQueues.remove(cleanDirPath);
        unwatchDirectory(cleanDirPath);
        return;
    }

    QStringList currentDirs = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);

    // Case A: A new Base folder was created in ANY Temp Root
    if (m_tempRoots.contains(cleanDirPath)) {
        for (const QString &dirName : currentDirs) {
            QString fullPath = QDir::cleanPath(cleanDirPath + "/" + dirName);
            if (!m_baseQueue.contains(fullPath)) {
                if (m_baseQueue.size() >= MAX_BASE_DIRS) {
                    QString oldestBase = m_baseQueue.dequeue();
                    unwatchBaseDirectory(oldestBase);
                }
                watchBaseDirectory(fullPath);
            }
        }
    } 
    // Case B: A new Subfolder was created inside a Base folder
    else if (m_baseQueue.contains(cleanDirPath)) {
        for (const QString &dirName : currentDirs) {
            QString fullPath = QDir::cleanPath(cleanDirPath + "/" + dirName);
            if (!m_subDirQueues[cleanDirPath].contains(fullPath)) {
                if (m_subDirQueues[cleanDirPath].size() >= MAX_SUB_DIRS) {
                    QString oldestSub = m_subDirQueues[cleanDirPath].dequeue();
                    unwatchDirectory(oldestSub);
                }
                m_watcher->addPath(fullPath);
                takeSnapshot(fullPath);
                m_subDirQueues[cleanDirPath].enqueue(fullPath);
            }
        }
    }

    // Snapshot File Diff Engine
    QFileInfoList currentFiles = dir.entryInfoList(QDir::Files);
    QMap<QString, QDateTime> currentState;

    for (const QFileInfo &info : currentFiles) {
        QString ext = info.suffix().toLower();
        if (m_targetExtensions.contains(ext)) {
            currentState.insert(QDir::cleanPath(info.absoluteFilePath()), info.lastModified());
        }
    }

    QMap<QString, QDateTime> previousState = m_states[cleanDirPath];

    for (auto it = currentState.constBegin(); it != currentState.constEnd(); ++it) {
        const QString &filePath = it.key();

        if (QFile::exists(filePath) && QFileInfo(filePath).isFile()) {
            if (!previousState.contains(filePath)) {
                if (!ScanQueueManager::instance()->isDropScans()) {
                    qDebug() << "🔴 [TEMP - NEW EXE]:" << filePath;
                    emit fileDetected(filePath);
                } else {
                    qDebug() << "REALTIME PROTECTION DISABLED";
                }
            }
        }
    }

    m_states[cleanDirPath] = currentState;
}

void TempMonitor::takeSnapshot(const QString &dirPath)
{
    QString cleanPath = QDir::cleanPath(dirPath);
    QDir dir(cleanPath);
    QFileInfoList currentFiles = dir.entryInfoList(QDir::Files);
    QMap<QString, QDateTime> state;
    
    for (const QFileInfo &info : currentFiles) {
        if (m_targetExtensions.contains(info.suffix().toLower())) {
            state.insert(QDir::cleanPath(info.absoluteFilePath()), info.lastModified());
        }
    }
    m_states[cleanPath] = state;
}