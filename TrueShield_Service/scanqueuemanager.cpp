#include "scanqueuemanager.h"
#include <QFile>
#include <QTextStream>
#include <QDir>
#include <QDateTime>
#include <QDebug>
#include <QMetaObject>

ScanQueueManager::ScanQueueManager(QObject *parent) : QObject(parent)
{

    // Initialize the idle timer (50ms debounce)
    m_idleTimer = new QTimer(this);
    m_idleTimer->setSingleShot(true);
    m_idleTimer->setInterval(50);
    connect(m_idleTimer, &QTimer::timeout, this, &ScanQueueManager::checkIdleState);


    m_worker = new ScanWorker();
    m_worker->moveToThread(&m_workerThread);

    connect(&m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &ScanWorker::fileScanned, this, &ScanQueueManager::onFileScanned);
    connect(m_worker, &ScanWorker::scanFinished, this, &ScanQueueManager::onScanFinished);

    m_workerThread.start();
}


void ScanQueueManager::scheduleIdleCheck()
{
    if (!m_idleTimer->isActive()) {
        m_idleTimer->start();
    }
}

void ScanQueueManager::checkIdleState()
{
    // If the engine is NOT scanning and has no files left in memory or on disk
    if (!m_isScanning && m_pendingQueue.isEmpty()) {
        qDebug() << "💤 [ENGINE IDLE]: All queued and cached requests processed.";
        emit engineIdle();
    }
}

ScanQueueManager::~ScanQueueManager()
{
    m_workerThread.quit();
    m_workerThread.wait();

    // Final cleanup attempt on shutdown
    cleanupPendingDeletions();
}

void ScanQueueManager::setClamscanPath(const QString &path)
{
    QMetaObject::invokeMethod(m_worker, "setClamscanPath", Q_ARG(QString, path));
}

void ScanQueueManager::setDropScans(bool drop)
{
    m_dropScans = drop;

    if (m_dropScans) {
        qDebug() << "🛡️ [PROTECTION DISABLED]: Requesting immediate stop from ScanWorker...";

        // 1. Call requestStop() DIRECTLY on m_worker (Thread-safe atomic call)
        // This instantly kills the active clamscan process and stops file collection.
        m_worker->requestStop();

        // 2. Wait 1.5 seconds for Windows to finish process termination
        // and release file locks on temporary files.
        QTimer::singleShot(1500, this, [this]() {
            if (m_dropScans) {
                purgeAllQueuesAndTempFiles();
            }
        });
    } else {
        qDebug() << "🛡️ [PROTECTION ENABLED]: Scan intake resumed.";
    }
}

void ScanQueueManager::purgeAllQueuesAndTempFiles()
{
    // 1. Reset state flags
    m_isScanning = false;
    m_currentBatch.clear();

    // 2. Clear in-memory queue
    m_pendingQueue.clear();

    // 3. Collect all registered temp files from List 1 and List 2
    QStringList filesToDelete;
    filesToDelete.append(m_awaitingScanTempFiles);
    filesToDelete.append(m_awaitingDeleteTempFiles);

    m_awaitingScanTempFiles.clear();
    m_awaitingDeleteTempFiles.clear();

    // 4. Scan disk for any additional orphan service temp files
    QDir tempDir(QDir::tempPath());
    QStringList filters;
    filters << "tssvc.*" << "ts_*.tmp";
    QFileInfoList foundTempFiles = tempDir.entryInfoList(filters, QDir::Files);

    for (const QFileInfo &fi : foundTempFiles) {
        filesToDelete.append(fi.absoluteFilePath());
    }

    // 5. Delete all gathered temp files
    for (const QString &path : filesToDelete) {
        if (QFile::exists(path)) {
            if (QFile::remove(path)) {
                qDebug() << "🗑️ [PURGED TEMP FILE]:" << path;
            } else {
                qDebug() << "⏳ [LOCKED TEMP FILE]:" << path;
            }
        }
    }

    qDebug() << "🛑 [PURGE COMPLETE]: All queues reset and temp files cleared.";
}


void ScanQueueManager::enqueueFile(const QString &filePath)
{

    // Block any incoming files while drop scans flag is true
    if (m_dropScans) {
        return;
    }



    QFileInfo info(filePath);

    if (!info.exists() || !info.isFile()) return;

    // 1. Cache Check: If file is already scanned and unchanged
    if (m_scannedCache.contains(filePath) && m_scannedCache[filePath] == info.size()) {
        // Schedule an idle check in case ALL files in this batch are cached!
        scheduleIdleCheck();
        return;
    }

    qint64 currentSize = info.size();
    if (m_scannedCache.contains(filePath) && m_scannedCache[filePath] == currentSize) {
        return; // File size unchanged, skip
    }

    m_pendingQueue.append(filePath);

    if (!m_isScanning) {
        processNextBatch();
    } else if (m_pendingQueue.size() >= MAX_MEMORY_QUEUE) {
        dumpPendingToTempFile();
    }
}

void ScanQueueManager::dumpPendingToTempFile()
{
    if (m_dropScans || m_pendingQueue.isEmpty()) return; // <--- GUARDED


    if (m_pendingQueue.isEmpty()) return;

    QString tempPath = QString("%1/ts_queue_%2.tmp")
                           .arg(QDir::tempPath())
                           .arg(QDateTime::currentMSecsSinceEpoch());

    QFile file(tempPath);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream out(&file);
        for (const QString &path : m_pendingQueue) {
            if (QFile::exists(path)) {
                out << path << "\n";
            }
        }
        file.close();

        // ADD TO LIST 1: Awaiting Scan
        m_awaitingScanTempFiles.append(tempPath);
        qDebug() << "💾 [QUEUE OVERFLOW]: Flushed" << m_pendingQueue.size() << "files to ->" << tempPath;
    }

    m_pendingQueue.clear();
}

void ScanQueueManager::processNextBatch()
{
    if (m_dropScans) return; // <--- GUARDED


    QStringList filesToScan;

    // 1. Read files from LIST 1 (Awaiting Scan)
    for (const QString &tempPath : m_awaitingScanTempFiles) {
        QFile file(tempPath);
        if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QTextStream in(&file);
            while (!in.atEnd()) {
                QString line = in.readLine().trimmed();
                if (!line.isEmpty() && QFile::exists(line)) {
                    filesToScan.append(line);
                }
            }
            file.close();
        }

        // MOVE TO LIST 2: Awaiting Delete
        m_awaitingDeleteTempFiles.append(tempPath);
    }
    // Clear List 1 now that items have moved to List 2
    m_awaitingScanTempFiles.clear();

    // 2. Read remaining in-memory queue
    for (const QString &path : m_pendingQueue) {
        if (QFile::exists(path) && !filesToScan.contains(path)) {
            filesToScan.append(path);
        }
    }
    m_pendingQueue.clear();

    if (filesToScan.isEmpty()) {
        m_isScanning = false;
        emit engineIdle(); // TELL THE USB MONITOR TO SEND THE NEXT 100 FILES
        return;
    }

    m_isScanning = true;
    m_currentBatch = filesToScan;

    qDebug() << "🛡️ [VIRUS SCAN STARTING]: Batch size" << m_currentBatch.size() << "files.";
    QMetaObject::invokeMethod(m_worker, "runScan", Q_ARG(QStringList, m_currentBatch));
}

void ScanQueueManager::onFileScanned(const QString &filename, bool suspicious, const QString &threatName)
{
    QFileInfo info(filename);

    if (suspicious) {
        qDebug() << "🚨 [THREAT DETECTED]:" << filename << "-> Threat:" << threatName;

        // 🚨 THREAT FOUND: Remove from cache so it is NEVER skipped on replug!
        m_scannedCache.remove(filename);

        // EMIT THREAT TO SERVICE IPC
        emit threatDetected(filename, threatName);
    } else {
        qDebug() << "✅ [CLEAN]:" << filename;

        // ✅ CLEAN FILE: Safe to cache
        if (info.exists()) {
            m_scannedCache[filename] = info.size();
        }
    }
}

void ScanQueueManager::onScanFinished(int threatsFound)
{
    qDebug() << "🏁 [SCAN BATCH COMPLETE] Threats found:" << threatsFound;

    // REMOVED: The loop that cached m_currentBatch wholesale has been removed.
    // Clean files are now cached individually inside onFileScanned().
    m_currentBatch.clear();

    // Catch any leftover temp files created by ScanWorker
    QDir tempDir(QDir::tempPath());
    QStringList filters;
    filters << "tssvc.*" << "ts_*.tmp";
    QFileInfoList foundTempFiles = tempDir.entryInfoList(filters, QDir::Files);

    for (const QFileInfo &fi : foundTempFiles) {
        QString path = fi.absoluteFilePath();
        if (!m_awaitingDeleteTempFiles.contains(path) && !m_awaitingScanTempFiles.contains(path)) {
            m_awaitingDeleteTempFiles.append(path);
        }
    }

    // Schedule deletion 1 second after scan completion
    QTimer::singleShot(1000, this, &ScanQueueManager::cleanupPendingDeletions);

    // Continue processing next batch if more files arrived
    processNextBatch();
}

void ScanQueueManager::cleanupPendingDeletions()
{
    if (m_awaitingDeleteTempFiles.isEmpty()) return;

    qDebug() << "🧹 [CLEANUP RUNNING]: Checking" << m_awaitingDeleteTempFiles.size() << "file(s) in delete queue...";

    auto it = m_awaitingDeleteTempFiles.begin();
    while (it != m_awaitingDeleteTempFiles.end()) {
        const QString &filePath = *it;

        if (!QFile::exists(filePath)) {
            // File is already deleted or gone
            it = m_awaitingDeleteTempFiles.erase(it);
        } else if (QFile::remove(filePath)) {
            qDebug() << "  └─ 🗑️ Deleted:" << filePath;
            it = m_awaitingDeleteTempFiles.erase(it); // Successfully deleted!
        } else {
            qDebug() << "  └─ ⏳ Locked (retained for next cycle):" << filePath;
            ++it; // File is still locked by Windows, keep in list for next turn
        }
    }
}