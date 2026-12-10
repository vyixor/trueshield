#include "scanworker.h"
#include <QDirIterator>
#include <QFileInfo>
#include <QTemporaryFile>
#include <QTextStream>
#include <QThread>
#include <QDebug>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include <QCoreApplication>
#include <QMutex>
#include <QMutexLocker>
#include <QDateTime>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <signal.h>
#include <unistd.h>
#endif

// ---------- Thread-Safe Independent Logger ----------
static void scanLog(const QString &msg)
{
    //static QMutex mutex;
    //QMutexLocker locker(&mutex);

    //QString logDirPath = QCoreApplication::applicationDirPath() + "/logs";
    //QDir().mkpath(logDirPath);

    //QFile logFile(logDirPath + "/scanworker.log");
    //if (logFile.open(QIODevice::Append | QIODevice::Text)) {
    //    QTextStream out(&logFile);
    //    QString timestamp = QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss.zzz");
    //    out << "[" << timestamp << "] " << msg << "\n";
    //}

    qDebug() << msg;
}

// ---------- Helper: Safe File Removal with Handle Release Grace Period ----------
static void safeDeleteTempFile(const QString &filePath)
{
    if (filePath.isEmpty() || !QFile::exists(filePath)) return;

    // Wait 2 seconds for clamscan process / Windows OS handles to close
    QThread::sleep(2);

    if (!QFile::remove(filePath)) {
        // Retry one last time after 3 seconds if locked
        QThread::sleep(3);
        if (!QFile::remove(filePath)) {
            scanLog("⚠️ [ScanWorker] Failed to remove temp scan list file after retry: " + filePath);
        }
    } else {
        scanLog("Successfully cleaned up temp list file: " + filePath);
    }
}

ScanWorker::ScanWorker(QObject *parent) : QObject(parent) {}

// ---------- Stop / Pause / Resume ----------

void ScanWorker::requestStop() {
    scanLog("[ScanWorker] Stop requested.");
    m_stopRequested.storeRelaxed(1);
    m_paused.storeRelaxed(0);
    QProcess *proc = m_activeProcess.loadRelaxed();
    if (proc) {
        proc->kill();
    }
}

void ScanWorker::requestPause() {
    scanLog("[ScanWorker] Pause requested.");
    m_paused.storeRelaxed(1);
    QProcess *proc = m_activeProcess.loadRelaxed();
    if (proc && proc->state() == QProcess::Running) {
        suspendProcess(proc->processId());
        emit statusChanged("Paused");
    }
}

void ScanWorker::requestResume() {
    scanLog("[ScanWorker] Resume requested.");
    m_paused.storeRelaxed(0);
    QProcess *proc = m_activeProcess.loadRelaxed();
    if (proc && proc->state() == QProcess::Running) {
        resumeProcess(proc->processId());
        emit statusChanged("Scanning");
    }
}

void ScanWorker::waitWhilePaused() {
    while (m_paused.loadRelaxed() && !m_stopRequested.loadRelaxed()) {
        QThread::msleep(150);
    }
}

void ScanWorker::suspendProcess(qint64 pid) {
#ifdef Q_OS_WIN
    typedef LONG(NTAPI *NtSuspendProcessFn)(HANDLE);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) return;
    auto fn = reinterpret_cast<NtSuspendProcessFn>(GetProcAddress(ntdll, "NtSuspendProcess"));
    if (!fn) return;
    HANDLE h = OpenProcess(PROCESS_SUSPEND_RESUME, FALSE, static_cast<DWORD>(pid));
    if (h) { fn(h); CloseHandle(h); }
#else
    kill(static_cast<pid_t>(pid), SIGSTOP);
#endif
}

void ScanWorker::resumeProcess(qint64 pid) {
#ifdef Q_OS_WIN
    typedef LONG(NTAPI *NtResumeProcessFn)(HANDLE);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) return;
    auto fn = reinterpret_cast<NtResumeProcessFn>(GetProcAddress(ntdll, "NtResumeProcess"));
    if (!fn) return;
    HANDLE h = OpenProcess(PROCESS_SUSPEND_RESUME, FALSE, static_cast<DWORD>(pid));
    if (h) { fn(h); CloseHandle(h); }
#else
    kill(static_cast<pid_t>(pid), SIGCONT);
#endif
}

// ---------- File collection ----------

QStringList ScanWorker::collectFilesToScan(const QStringList &targetPaths) {
    scanLog(QString("[ScanWorker] Collecting files across %1 target paths...").arg(targetPaths.size()));
    QStringList files;
    int scannedDirs = 0;
    QElapsedTimer progressTimer;
    progressTimer.start();

    for (const QString &path : targetPaths) {
        if (m_stopRequested.loadRelaxed()) return files;
        waitWhilePaused();

        QFileInfo info(path);

        if (info.isFile()) {
            files << info.absoluteFilePath();
            continue;
        }
        if (!info.isDir()) {
            scanLog("⚠️ [ScanWorker] Target path does not exist or is invalid: " + path);
            continue;
        }

        QDirIterator it(path, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            if (m_stopRequested.loadRelaxed()) return files;
            waitWhilePaused();

            it.next();
            QString ext = it.fileInfo().suffix();

            bool matches = m_extensions.isEmpty();
            for (const QString &allowed : m_extensions) {
                if (ext.compare(allowed, Qt::CaseInsensitive) == 0) { matches = true; break; }
            }
            if (matches) files << it.fileInfo().absoluteFilePath();

            scannedDirs++;
            if (progressTimer.elapsed() > 150) {
                emit statusChanged(QString("Searching for files... %1 found so far").arg(files.size()));
                progressTimer.restart();
            }
        }
    }

    scanLog(QString("[ScanWorker] Total files collected: %1").arg(files.size()));
    return files;
}


static QString resolveClamscanPath(const QString &providedPath)
{
    // 1. Check if provided path is already valid and absolute
    if (!providedPath.isEmpty()) {
        QFileInfo info(providedPath);
        if (info.isAbsolute() && info.exists()) {
            return QDir::cleanPath(providedPath);
        }
    }

    // 2. Main Strategy: Resolve relative to tssvc.exe's actual install directory
    QString appDir = QCoreApplication::applicationDirPath();

    // Check <AppDir>/cav/clamscan.exe
    QString appCavPath = QDir::cleanPath(appDir + "/cav/clamscan.exe");
    if (QFile::exists(appCavPath)) {
        return appCavPath;
    }

    // Check <AppDir>/<providedPath> (e.g., if providedPath is "/cav/clamscan.exe")
    if (!providedPath.isEmpty()) {
        QString relativeAppPath = QDir::cleanPath(appDir + "/" + providedPath);
        if (QFile::exists(relativeAppPath)) {
            return relativeAppPath;
        }
    }

    // 3. Fallback checks for standard installation locations
    static const QStringList fallbackPaths = {
        "C:/Program Files/TrueShield/cav/clamscan.exe",
        "C:/Program Files (x86)/TrueShield/cav/clamscan.exe",
        "C:/TrueShield/cav/clamscan.exe",
        "C:/cav/clamscan.exe"
    };

    for (const QString &path : fallbackPaths) {
        if (QFile::exists(path)) {
            return path;
        }
    }

    return QDir::cleanPath(providedPath);
}


// ---------- Main scan ----------

void ScanWorker::runScan(const QStringList &targetPaths) {
    scanLog("=================== NEW SCAN STARTED ===================");
    // Resolve relative or missing paths to absolute location near tssvc.exe
    m_clamscanPath = resolveClamscanPath(m_clamscanPath);

    scanLog("Target Paths: " + targetPaths.join(", "));
    scanLog("ClamScan Executable Path: " + m_clamscanPath);

    m_stopRequested.storeRelaxed(0);
    m_paused.storeRelaxed(0);

    emit statusChanged("Searching for files...");
    QStringList filesToScan = collectFilesToScan(targetPaths);

    if (m_stopRequested.loadRelaxed()) {
        scanLog("[ScanWorker] Scan stopped during file collection.");
        emit statusChanged("Stopped");
        emit scanFinished(0);
        return;
    }

    if (filesToScan.isEmpty()) {
        scanLog("⚠️ [ScanWorker] No files matched the scan settings. Aborting engine launch.");
        emit engineError("No files matched the current scan settings in the selected location(s).");
        emit scanFinished(0);
        return;
    }

    m_totalLinesEstimate = qMax(1, filesToScan.size());
    emit statusChanged("Preparing files for scan");

    QTemporaryFile listFile;
    listFile.setAutoRemove(false);
    if (!listFile.open()) {
        scanLog("❌ [ScanWorker] Failed to create temporary file list on disk.");
        emit engineError("Could not create temporary scan list file.");
        emit scanFinished(0);
        return;
    }
    {
        QTextStream out(&listFile);
        for (const QString &f : filesToScan) out << f << '\n';
    }
    const QString listFileName = listFile.fileName();
    listFile.close();
    scanLog("Created temp target list: " + listFileName);

    QProcess process;
    m_activeProcess.storeRelaxed(&process);

    // 1. Resolve working directory
    QDir clamDir = QFileInfo(m_clamscanPath).absoluteDir();
    process.setWorkingDirectory(clamDir.absolutePath());
    scanLog("Process working directory set to: " + clamDir.absolutePath());

    // 2. Create engine temp directory
    QString engineTempDir = QDir::cleanPath(clamDir.absolutePath() + "/EngineTemp");
    QDir().mkpath(engineTempDir);

    // 3. Build argument list
    QStringList args;
    args << "--no-summary"
         << QString("--file-list=%1").arg(listFileName)
         << QString("--tempdir=%1").arg(engineTempDir);

    QString dbDir = QDir::cleanPath(clamDir.absolutePath() + "/database");
    if (!QDir(dbDir).exists()) {
        dbDir = QDir::cleanPath(clamDir.absolutePath() + "/db");
    }
    if (QDir(dbDir).exists()) {
        args << QString("--database=%1").arg(dbDir);
        scanLog("Database directory attached: " + dbDir);
    } else {
        scanLog("⚠️ [ScanWorker] Warning: No database directory found adjacent to binary!");
    }

    args << "--detect-pua=yes"
         << "--algorithmic-detection=yes"
         << "--bytecode=yes"
         << "--max-filesize=100M"
         << "--max-scansize=400M"
         << "--max-files=10000"
         << "--max-recursion=16";

    scanLog("Launching ClamScan process with args: " + args.join(" "));

    emit statusChanged("Scanning");
    process.start(m_clamscanPath, args);

    if (!process.waitForStarted(5000)) {
        scanLog("❌ [ScanWorker] Process failed to start within timeout! Error: " + process.errorString());
        emit engineError(QString("Could not start scan engine at: %1").arg(m_clamscanPath));
        emit scanFinished(0);
        m_activeProcess.storeRelaxed(nullptr);
        safeDeleteTempFile(listFileName);
        return;
    }

    scanLog(QString("[ScanWorker] Process started successfully. PID: %1").arg(process.processId()));

    #ifdef Q_OS_WIN
        HANDLE hProc = OpenProcess(PROCESS_SET_INFORMATION, FALSE,
                               static_cast<DWORD>(process.processId()));
        if (hProc) {
            SetPriorityClass(hProc, BELOW_NORMAL_PRIORITY_CLASS);
            CloseHandle(hProc);
        }
    #endif

    int threatsFound = 0;
    int linesProcessed = 0;

    while (process.state() != QProcess::NotRunning) {
        if (m_stopRequested.loadRelaxed()) {
            scanLog("[ScanWorker] Killing active scan process due to stop request.");
            process.kill();
            process.waitForFinished(2000);
            break;
        }

        if (m_paused.loadRelaxed()) {
            QThread::msleep(150);
            continue;
        }

        if (process.waitForReadyRead(200)) {
            while (process.canReadLine()) {
                QString line = QString::fromUtf8(process.readLine()).trimmed();
                if (line.isEmpty()) continue;

                parseClamscanLine(line, threatsFound);
                linesProcessed++;

                int percent = static_cast<int>(
                    qMin(100.0, (linesProcessed * 100.0) / m_totalLinesEstimate));
                emit progressChanged(percent);
            }
        }
    }

    if (!m_stopRequested.loadRelaxed()) {
        process.waitForFinished(-1);
        while (process.canReadLine()) {
            QString line = QString::fromUtf8(process.readLine()).trimmed();
            if (!line.isEmpty()) parseClamscanLine(line, threatsFound);
        }
    }

    m_activeProcess.storeRelaxed(nullptr);

    // Capture execution output details
    if (process.exitCode() != 0 && process.exitCode() != 1) {
        QString errOutput = QString::fromUtf8(process.readAllStandardError());
        scanLog(QString("❌ [ScanWorker] Clamscan exited with error code %1: %2")
                    .arg(process.exitCode())
                    .arg(errOutput));
    } else {
        scanLog(QString("[ScanWorker] Clamscan finished successfully with exit code %1. Threats found: %2")
                    .arg(process.exitCode())
                    .arg(threatsFound));
    }

    safeDeleteTempFile(listFileName);

    if (m_stopRequested.loadRelaxed()) {
        emit statusChanged("Stopped");
        emit scanFinished(threatsFound);
        return;
    }

    emit progressChanged(100);
    emit scanFinished(threatsFound);
    scanLog("=================== SCAN ROUTINE ENDED ===================");
}

void ScanWorker::parseClamscanLine(const QString &line, int &threatsFound) {
    int splitIndex = line.lastIndexOf(": ");
    if (splitIndex == -1) return;

    QString filePath = line.left(splitIndex);
    QString result = line.mid(splitIndex + 2);

    static const QString foundSuffix = " FOUND";
    bool suspicious = result.endsWith("FOUND");

    QString threatName;
    if (suspicious) {
        threatsFound++;
        threatName = result.left(result.length() - foundSuffix.length()).trimmed();
        scanLog("⚠️ [THREAT DETECTED] File: " + filePath + " | Threat: " + threatName);
    }

    emit fileScanned(filePath, suspicious, threatName);
}