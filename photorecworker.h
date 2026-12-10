#ifndef PHOTORECWORKER_H
#define PHOTORECWORKER_H

#include <QObject>
#include <QProcess>
#include <QString>
#include <QFileSystemWatcher>
#include <QTimer>
#include <QMap>
#include <QDateTime>

struct RecoveryStats {
    qint64 totalFiles = 0;
    qint64 totalSize = 0;
    qint64 elapsedMs = 0;
    double speedFilesPerSec = 0;
    double speedMBPerSec = 0;
    QString currentFolder;
    QMap<QString, int> fileTypeCounts;
    QStringList recentFiles;
};

class PhotoRecWorker : public QObject {
    Q_OBJECT

public:
    explicit PhotoRecWorker(QObject *parent = nullptr);
    ~PhotoRecWorker();

public slots:
    void setExecutablePath(const QString &path) { m_executablePath = path; }
    void runRecovery(const QString &device, const QString &destinationDir);
    void cancel();

signals:
    void statusChanged(const QString &status);
    void recoveryFinished(int filesRecovered, const QString &destinationDir);
    void recoveryError(const QString &message);
    void statsUpdated(const RecoveryStats &stats);
    void fileRecovered(const QString &filePath);

private slots:
    void onDirectoryChanged(const QString &path);
    void onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void emitStats();

private:
    void setupWatcher(const QString &baseDir);
    void scanExistingFolders(const QString &baseDir);
    void addWatchedDirectory(const QString &dirPath);
    void updateStatsForFile(const QString &filePath);
    QString getExtension(const QString &fileName);

    QString m_executablePath = "tools/testdisk/photorec_win.exe";
    QProcess *m_activeProcess = nullptr;
    QFileSystemWatcher *m_watcher = nullptr;
    QTimer *m_statsTimer = nullptr;

    QString m_destinationBase;
    QSet<QString> m_processedFiles;
    QSet<QString> m_watchedDirs;
    RecoveryStats m_stats;
    QDateTime m_startTime;
    bool m_cancelled = false;


};

// Declare struct to Qt's meta-object system for cross-thread signals
Q_DECLARE_METATYPE(RecoveryStats);

#endif // PHOTORECWORKER_H

