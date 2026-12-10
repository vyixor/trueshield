#ifndef SCANWORKER_H
#define SCANWORKER_H

#include <QObject>
#include <QProcess>
#include <QStringList>
#include <QAtomicInt>
#include <QAtomicPointer>

// Real engine integration: shells out to clamscan (ClamAV's CLI scanner)
// via QProcess instead of linking libclamav directly.
class ScanWorker : public QObject {
    Q_OBJECT

public:
    explicit ScanWorker(QObject *parent = nullptr);

    // IMPORTANT: these three are plain methods, not slots -- call them
    // DIRECTLY (m_worker->requestStop()), never via QMetaObject::invokeMethod
    // with a queued connection. Reason: while runScan() is running, the
    // worker thread's event loop is blocked inside that call and can't
    // dispatch queued slot invocations until runScan returns -- which is
    // too late. These are safe to call directly from any thread because
    // they only touch atomics (QAtomicInt / QAtomicPointer), which don't
    // need the event loop to be visible across threads.
    void requestStop();
    void requestPause();
    void requestResume();

public slots:
    void setClamscanPath(const QString &path) { m_clamscanPath = path; }
    void setExtensions(const QStringList &extensions) { m_extensions = extensions; }
    void runScan(const QStringList &targetPaths);

signals:
    void progressChanged(int percent);
    void fileScanned(const QString &filename, bool suspicious, const QString &threatName);
    void scanFinished(int threatsFound);
    void engineError(const QString &message);
    void statusChanged(const QString &status);

private:
    QStringList collectFilesToScan(const QStringList &targetPaths);
    void parseClamscanLine(const QString &line, int &threatsFound);
    void waitWhilePaused();
    void suspendProcess(qint64 pid);
    void resumeProcess(qint64 pid);

    QString m_clamscanPath = "clamscan";
    QStringList m_extensions = {"exe", "dll", "bat", "ps1"};
    int m_totalLinesEstimate = 0;

    QAtomicInt m_stopRequested{0};
    QAtomicInt m_paused{0};
    QAtomicPointer<QProcess> m_activeProcess{nullptr}; // atomic: safe to read/write cross-thread
};

#endif // SCANWORKER_H