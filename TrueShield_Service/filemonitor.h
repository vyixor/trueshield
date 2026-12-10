#ifndef FILEMONITOR_H
#define FILEMONITOR_H

#include <QObject>
#include <QFileSystemWatcher>
#include <QStringList>
#include <QMap>
#include <QDateTime>
#include <QQueue>
#include <QTimer>
#include <QList>

class FileMonitor : public QObject
{
    Q_OBJECT
public:
    explicit FileMonitor(QObject *parent = nullptr);

public slots:
    void startMonitoring();

signals:
    void fileDetected(const QString &filePath);

private slots:
    void onDirectoryChanged(const QString &dirPath);
    void processQueueBatch();

private:
    void watchDirectory(const QString &path);
    void enqueueSubdirectories(const QString &basePath, int limit = 50);
    void takeSnapshot(const QString &dirPath);

    // Memory Cap & Eviction Methods
    void enforceWatchLimit();
    void unwatchDirectory(const QString &path);

    QFileSystemWatcher *m_watcher;
    QStringList m_targetExtensions;

    // Background Queue System
    QQueue<QString> m_dirQueue;
    QTimer *m_queueTimer;

    // Snapshot state mapping
    QMap<QString, QMap<QString, QDateTime>> m_states;

    // Memory Safety & Priority Tracking
    int m_maxWatchLimit;
    QStringList m_baseDirs;          // Immune from eviction
    QList<QString> m_watchedUserDirs;// Medium Priority (Evicted Last)
};

#endif // FILEMONITOR_H