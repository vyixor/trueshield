#ifndef DRIVEMONITOR_H
#define DRIVEMONITOR_H

#include <QObject>
#include <QThread>
#include <QTimer>
#include <QStorageInfo>
#include <QDirIterator>
#include <QMap>
#include <QStringList>

class DriveMonitor : public QObject
{
    Q_OBJECT
public:
    explicit DriveMonitor(QObject *parent = nullptr);
    ~DriveMonitor();

signals:
    // Emitted to send a file to the ScanQueueManager
    void fileDetected(const QString &filePath);
    // NEW: USB Status Signals
    void driveConnected(const QString &driveLetter, const QString &label);
   // void driveScanCompleted(const QString &driveLetter);
    void driveScanClean(const QString &driveLetter);
    void driveScanThreatsFound(const QString &driveLetter);

    void driveDisconnected(const QString &driveLetter);


public slots:
    void startMonitoring();
    
    // Triggered when ScanQueueManager finishes its current workload
    void onEngineIdle();

    void onThreatDetected(const QString &filePath, const QString &threatName);

private slots:
    void checkForNewDrives();

private:
    int extractNextBatch(const QString &driveRoot);

    QThread m_workerThread;
    QTimer *m_pollTimer;

    // Baseline of drives that were already plugged in
    QStringList m_knownDrives;
    
    // Maps a drive root (e.g., "E:/") to its active paused/resumed iterator
    QMap<QString, QDirIterator*> m_activeScanners;

    QSet<QString> m_infectedDrives;
};

#endif // DRIVEMONITOR_H