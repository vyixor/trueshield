#include "chkdskworker.h"
#include <QThread>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <unistd.h>
#endif

bool ChkdskWorker::isRunningElevated() {
#ifdef Q_OS_WIN
    // Real Windows elevation check via the process token -- chkdsk /r /x
    // needs this, and it fails with "Access is denied" otherwise. Checking
    // up front means the user gets one clear message instead of a cryptic
    // failure buried in chkdsk's own output.
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;

    TOKEN_ELEVATION elevation;
    DWORD size = sizeof(TOKEN_ELEVATION);
    bool elevated = false;
    if (GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size)) {
        elevated = elevation.TokenIsElevated != 0;
    }
    CloseHandle(token);
    return elevated;
#else
    // POSIX stand-in for local dev/testing: root == "elevated".
    return geteuid() == 0;
#endif
}

QString ChkdskWorker::latestLine() const {
    QMutexLocker locker(&m_mutex);
    return m_latestLine;
}

void ChkdskWorker::setLatestLine(const QString &line) {
    QMutexLocker locker(&m_mutex);
    m_latestLine = line;
}

void ChkdskWorker::cancel() {
    if (m_activeProcess) {
        m_activeProcess->kill();
    }
}

void ChkdskWorker::runRepair(const QString &driveLetter) {
    if (!isRunningElevated()) {
        emit repairError(
            "Disk repair needs Administrator rights. Restart TrueShield as "
            "Administrator and try again.");
        return;
    }

    m_running.storeRelaxed(1);
    setLatestLine("Starting chkdsk...");

    QProcess process;
    m_activeProcess = &process;

    QStringList args = { driveLetter + ":", "/r", "/x" };
    process.setProcessChannelMode(QProcess::MergedChannels); // chkdsk writes progress to stdout
    process.start(m_executablePath, args);

    if (!process.waitForStarted(5000)) {
        emit repairError(QString("Could not start chkdsk (%1).").arg(m_executablePath));
        m_activeProcess = nullptr;
        m_running.storeRelaxed(0);
        return;
    }

    // chkdsk may ask "Would you like to schedule this volume to be
    // checked the next time the system restarts? (Y/N)" if the drive is
    // currently in use (true for the system/boot drive in almost every
    // case). Answering Y is always the right call here -- it's harmless
    // to send even when nothing prompts for it.
    process.write("Y\n");

    bool scheduledAtNextBoot = false;
    QByteArray carry; // holds a partial line until the next '\r' or '\n' arrives

    while (process.state() != QProcess::NotRunning) {
        if (process.waitForReadyRead(200)) {
            QByteArray chunk = process.readAll();
            carry += chunk;

            // chkdsk rewrites its own progress using '\r' far more often
            // than it emits real '\n' newlines, so both count as line
            // breaks here -- otherwise the "latest line" would barely
            // ever update during the long percentage-complete phases.
            int splitPos;
            while ((splitPos = carry.indexOf('\r')) != -1 || (splitPos = carry.indexOf('\n')) != -1) {
                QString line = QString::fromLocal8Bit(carry.left(splitPos)).trimmed();
                carry.remove(0, splitPos + 1);
                if (!line.isEmpty()) {
                    setLatestLine(line);
                    if (line.contains("scheduled to be checked", Qt::CaseInsensitive) ||
                        line.contains("checked the next time", Qt::CaseInsensitive)) {
                        scheduledAtNextBoot = true;
                    }
                }
            }
        }
    }

    process.waitForFinished(-1);

    // Drain whatever's left after the process exits -- without this, the
    // final chunk of output (often the actual "no problems found" or
    // error summary) can arrive right as the process closes and never
    // get processed, since the main loop above only acts while the
    // process is still reported as running.
    carry += process.readAll();
    int splitPos;
    while ((splitPos = carry.indexOf('\r')) != -1 || (splitPos = carry.indexOf('\n')) != -1) {
        QString line = QString::fromLocal8Bit(carry.left(splitPos)).trimmed();
        carry.remove(0, splitPos + 1);
        if (!line.isEmpty()) {
            setLatestLine(line);
            if (line.contains("scheduled to be checked", Qt::CaseInsensitive) ||
                line.contains("checked the next time", Qt::CaseInsensitive)) {
                scheduledAtNextBoot = true;
            }
        }
    }
    // Anything left over with no trailing delimiter is still a real,
    // final line (the process is closed now, so nothing more is coming).
    QString finalLine = QString::fromLocal8Bit(carry).trimmed();
    if (!finalLine.isEmpty()) {
        setLatestLine(finalLine);
        if (finalLine.contains("scheduled to be checked", Qt::CaseInsensitive) ||
            finalLine.contains("checked the next time", Qt::CaseInsensitive)) {
            scheduledAtNextBoot = true;
        }
    }

    int exitCode = process.exitCode();
    m_activeProcess = nullptr;
    m_running.storeRelaxed(0);

    emit repairFinished(exitCode, scheduledAtNextBoot);
}
