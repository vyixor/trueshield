#ifndef CHKDSKWORKER_H
#define CHKDSKWORKER_H

#include <QObject>
#include <QProcess>
#include <QMutex>
#include <QMutexLocker>
#include <QString>

// Runs `chkdsk <drive>: /r /x` in the background and keeps track of the
// most recent line of output in a thread-safe way. The UI polls
// latestLine() on its own 2-second timer rather than being pushed every
// line -- that's a deliberate design choice (matches what was asked for):
// chkdsk's own output can update many times per second via '\r', and the
// UI only ever wants to show "what's the newest thing chkdsk said" at a
// slower, calmer cadence.
class ChkdskWorker : public QObject {
    Q_OBJECT

public:
    explicit ChkdskWorker(QObject *parent = nullptr) : QObject(parent) {}

    // Safe to call from any thread.
    QString latestLine() const;
    bool isRunning() const { return m_running.loadRelaxed() == 1; }

    static bool isRunningElevated();

public slots:
    void setExecutablePath(const QString &path) { m_executablePath = path; }
    void runRepair(const QString &driveLetter);
    void cancel();

signals:
    void repairFinished(int exitCode, bool scheduledAtNextBoot);
    void repairError(const QString &message);

private:
    void setLatestLine(const QString &line);

    mutable QMutex m_mutex;
    QString m_latestLine;
    QAtomicInt m_running{0};
    QProcess *m_activeProcess = nullptr;
    QString m_executablePath = "chkdsk";
};

#endif // CHKDSKWORKER_H
