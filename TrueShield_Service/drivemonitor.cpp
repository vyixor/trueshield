#include "drivemonitor.h"
#include "scanqueuemanager.h"
#include <QDebug>
#include <QFileInfo>

DriveMonitor::DriveMonitor(QObject *parent) : QObject(parent)
{
    this->moveToThread(&m_workerThread);
    
    connect(&m_workerThread, &QThread::started, this, [this]() {
        m_pollTimer = new QTimer(this);
        connect(m_pollTimer, &QTimer::timeout, this, &DriveMonitor::checkForNewDrives);
    });
    
    connect(&m_workerThread, &QThread::finished, this, &QObject::deleteLater);
}

DriveMonitor::~DriveMonitor()
{
    m_workerThread.quit();
    m_workerThread.wait();
    
    for (QDirIterator *it : std::as_const(m_activeScanners)) {
        delete it;
    }
    m_activeScanners.clear();
}

void DriveMonitor::startMonitoring()
{
    // 1. Take a baseline of currently plugged in drives on launch
    for (const QStorageInfo &storage : QStorageInfo::mountedVolumes()) {
        if (storage.isValid() && storage.isReady()) {
            m_knownDrives.append(storage.rootPath());
        }
    }
    
    m_workerThread.start();
    
    // Safely start the timer inside the new thread
    QMetaObject::invokeMethod(this, [this]() { m_pollTimer->start(3000); });
    qDebug() << "🔌 USB Drive Monitor Active! Waiting for new devices...";
}

void DriveMonitor::checkForNewDrives()
{
    QStringList currentDrives;

    for (const QStorageInfo &storage : QStorageInfo::mountedVolumes()) {
        if (storage.isValid() && storage.isReady()) {
            QString rootPath = storage.rootPath();
            currentDrives.append(rootPath);

            // New Drive Plugged In!
            if (!m_knownDrives.contains(rootPath)) {
                qDebug() << "💾 [NEW DRIVE DETECTED]:" << rootPath;
                m_knownDrives.append(rootPath);

                emit driveConnected(rootPath, storage.name());

                // GUARD: Do not scan new drives if protection is disabled
                if (ScanQueueManager::instance()->isDropScans()) {
                    continue;
                }

                QStringList filters;
                filters << "*.exe" << "*.bat" << "*.ps1" << "*.vbs" << "*.msi" << "*.cmd";

                QDirIterator *it = new QDirIterator(
                    rootPath, filters, QDir::Files | QDir::NoSymLinks,
                    QDirIterator::Subdirectories
                    );
                m_activeScanners.insert(rootPath, it);

                // Extract the first chunk of files
                int extractedCount = extractNextBatch(rootPath);

                // ONLY mark complete immediately IF 0 scannable files were found!
                if (extractedCount == 0 && !it->hasNext()) {
                    qDebug() << "✅ [DRIVE SCAN COMPLETE]: No scannable files on" << rootPath;
                    emit driveScanClean(rootPath);
                    delete m_activeScanners[rootPath];
                    m_activeScanners.remove(rootPath);
                }
            }
        }
    }

    // Drive Disconnection Handling
    auto it = m_knownDrives.begin();
    while (it != m_knownDrives.end()) {
        if (!currentDrives.contains(*it)) {
            qDebug() << "🔌 [DRIVE DISCONNECTED]:" << *it;
            emit driveDisconnected(*it);

            if (m_activeScanners.contains(*it)) {
                delete m_activeScanners[*it];
                m_activeScanners.remove(*it);
                m_infectedDrives.remove(*it);
            }
            it = m_knownDrives.erase(it);

        } else {
            ++it;
        }
    }
}

void DriveMonitor::onThreatDetected(const QString &filePath, const QString &threatName) {
    Q_UNUSED(threatName);
    for (const QString &root : m_knownDrives) {
        if (filePath.startsWith(root, Qt::CaseInsensitive)) {
            m_infectedDrives.insert(root);
            break;
        }
    }
}

void DriveMonitor::onEngineIdle()
{
    // GUARD: Do not feed next batches if protection is disabled
    if (ScanQueueManager::instance()->isDropScans()) {
        return;
    }

    // ScanQueueManager queue is completely empty and clamscan.exe is done!
    QStringList completedDrives;

    for (auto it = m_activeScanners.begin(); it != m_activeScanners.end(); ++it) {
        int extractedCount = extractNextBatch(it.key());

        // If no more files were extracted AND iterator is finished, drive is officially complete!
        if (extractedCount == 0 && !it.value()->hasNext()) {
            completedDrives.append(it.key());
        }
    }

    // Clean up finished drives and notify UI
    for (const QString &root : completedDrives) {
        if (m_infectedDrives.contains(root)) {
            qDebug() << "🚨 [DRIVE SCAN COMPLETE]: Threats found on" << root;
            emit driveScanThreatsFound(root);
            m_infectedDrives.remove(root); // Clear flag
        } else {
            qDebug() << "✅ [DRIVE SCAN COMPLETE]: Drive clean" << root;
            emit driveScanClean(root);
        }
        delete m_activeScanners[root];
        m_activeScanners.remove(root);
    }
}

int DriveMonitor::extractNextBatch(const QString &driveRoot)
{
    if (!m_activeScanners.contains(driveRoot)) return 0;

    QDirIterator *it = m_activeScanners[driveRoot];
    int count = 0;

    qDebug() << "📂 [DRIVE SCAN]: Extracting next chunk of files from" << driveRoot;

    while (it->hasNext() && count < 100) {
        QString filePath = it->next();

        if (QFile::exists(filePath)) {
            emit fileDetected(filePath);
            count++;
        }
    }

    return count; // Return how many files were queued
}