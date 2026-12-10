#ifndef SCANQUEUEMANAGER_H
#define SCANQUEUEMANAGER_H

#include <QObject>
#include <QStringList>
#include <QMap>
#include <QThread>
#include <QTimer>
#include <QFileInfo>
#include "scanworker.h"

class ScanQueueManager : public QObject
{
    Q_OBJECT
public:
    // Singleton Access
    static ScanQueueManager* instance() {
        static ScanQueueManager s_instance;
        return &s_instance;
    }

    explicit ScanQueueManager(QObject *parent = nullptr);
    ~ScanQueueManager();

    void setClamscanPath(const QString &path);
    void setDropScans(bool drop); // <--- NEW: Flag setter
    bool isDropScans() const { return m_dropScans; }

public slots:
    void enqueueFile(const QString &filePath);

signals:
    void engineIdle(); // Emitted when the queue is completely empty
    void threatDetected(const QString &filePath, const QString &threatName);

private slots:
    void checkIdleState();
    void onScanFinished(int threatsFound);
    void onFileScanned(const QString &filePath, bool suspicious, const QString &threatName);
    void cleanupPendingDeletions(); // Runs 1 second after scan completion

private:
    void processNextBatch();
    void dumpPendingToTempFile();
    void scheduleIdleCheck();
    void purgeAllQueuesAndTempFiles(); // <--- NEW: Complete cleanup helper

    QTimer *m_idleTimer;

    ScanWorker *m_worker;
    QThread m_workerThread;

    bool m_isScanning = false;
    bool m_dropScans = false; // <--- NEW: Drop flag state

    // Cache: FilePath -> FileSize
    QMap<QString, qint64> m_scannedCache; // (Keep existing definition)

    // Current batch passed to ScanWorker
    QStringList m_currentBatch;

    // Active in-memory queue
    QStringList m_pendingQueue;

    // --- TWO TEMP FILE LISTS ---
    QStringList m_awaitingScanTempFiles;   // LIST 1: Flushed queue files awaiting scan
    QStringList m_awaitingDeleteTempFiles; // LIST 2: Scanned/Manifest files awaiting deletion

    const int MAX_MEMORY_QUEUE = 50;
};

#endif // SCANQUEUEMANAGER_H