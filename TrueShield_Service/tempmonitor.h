#ifndef TEMPMONITOR_H
#define TEMPMONITOR_H

#include <QObject>
#include <QFileSystemWatcher>
#include <QStringList>
#include <QMap>
#include <QQueue>
#include <QDateTime>

class TempMonitor : public QObject
{
    Q_OBJECT
public:
    explicit TempMonitor(QObject *parent = nullptr);

public slots:
    void startMonitoring();

private slots:
    void onDirectoryChanged(const QString &dirPath);
signals:
    void fileDetected(const QString &filePath);

private:
    void watchBaseDirectory(const QString &path);
    void unwatchBaseDirectory(const QString &path);
    void unwatchDirectory(const QString &path);
    void takeSnapshot(const QString &dirPath);

    QFileSystemWatcher *m_watcher;
    QStringList m_targetExtensions;
    QSet<QString> m_tempRoots;

    // Strict Limit Constants
    const int MAX_BASE_DIRS = 100;
    const int MAX_SUB_DIRS = 20;

    // FIFO Queues for One-In, One-Out Logic
    QQueue<QString> m_baseQueue; 
    QMap<QString, QQueue<QString>> m_subDirQueues; // Maps a Base Dir -> Queue of its Sub Dirs

    // Snapshot state mapping
    QMap<QString, QMap<QString, QDateTime>> m_states;
};

#endif // TEMPMONITOR_H