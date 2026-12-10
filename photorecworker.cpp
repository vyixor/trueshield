#include "photorecworker.h"
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QDebug>
#include <QTimer>
#include <QFileSystemWatcher>
#include <algorithm>
#include <QThread>
#include <QRegularExpression>
#include <QApplication>

PhotoRecWorker::PhotoRecWorker(QObject *parent) : QObject(parent)
{
}

PhotoRecWorker::~PhotoRecWorker()
{
    cancel();
}

void PhotoRecWorker::cancel()
{
    m_cancelled = true;

    // If called from the GUI thread, safely delegate execution to the worker thread
    if (thread() != QThread::currentThread()) {
        QMetaObject::invokeMethod(this, "cancel", Qt::QueuedConnection);
        return;
    }

    if (m_activeProcess) {
        m_activeProcess->kill();
        m_activeProcess = nullptr;
    }
    if (m_statsTimer) {
        m_statsTimer->stop(); // Guaranteed to run on the worker thread now!
        m_statsTimer->deleteLater();
        m_statsTimer = nullptr;
    }
    if (m_watcher) {
        m_watcher->deleteLater();
        m_watcher = nullptr;
    }
}

void PhotoRecWorker::runRecovery(const QString &device, const QString &destinationDir)
{
    m_cancelled = false;
    m_processedFiles.clear();
    m_watchedDirs.clear();
    m_stats = RecoveryStats();
    m_startTime = QDateTime::currentDateTime();
    m_watcher = new QFileSystemWatcher(this);
    m_statsTimer = new QTimer(this);
    m_statsTimer->setInterval(500);
    connect(m_statsTimer, &QTimer::timeout, this, &PhotoRecWorker::emitStats);
    m_statsTimer->start();

    QString prArg = destinationDir + QDir::separator() + "TSrecover";
    m_destinationBase = destinationDir;

    QProcess *process = new QProcess(this);
    m_activeProcess = process;
    process->setProcessChannelMode(QProcess::MergedChannels);

    QStringList args = {
        "/log", "/d", prArg,
        "/cmd", device,
        "partition_none,options,fileopt,everything,enable,search"
    };

    emit statusChanged("Starting deep scan...");
    //set correct photorec path before proceeding
    QString exeDir = QCoreApplication::applicationDirPath();
    m_executablePath = exeDir + "/tools/testdisk/photorec_win.exe";

    process->start(m_executablePath, args);

    if (!process->waitForStarted(5000)) {
        emit recoveryError(QString("Could not start recovery engine (%1).").arg(m_executablePath));
        m_activeProcess = nullptr;
        return;
    }

    setupWatcher(m_destinationBase);
    connect(process, &QProcess::finished, this, &PhotoRecWorker::onProcessFinished);
}



void PhotoRecWorker::setupWatcher(const QString &baseDir)
{
    if (m_watcher->addPath(baseDir)) {
        m_watchedDirs.insert(baseDir);
    }
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, &PhotoRecWorker::onDirectoryChanged);

    // Initial sweep in case PhotoRec instantly created a folder
    scanExistingFolders(baseDir);
}

void PhotoRecWorker::scanExistingFolders(const QString &baseDir)
{
    if (baseDir.isEmpty() || !QDir(baseDir).exists()) return;

    QDir dir(baseDir);
    // Find all folders starting with TSrecover.
    QStringList subDirs = dir.entryList(QStringList() << "TSrecover.*", QDir::Dirs | QDir::NoDotAndDotDot);

    for (const QString &sub : subDirs) {
        QString fullPath = baseDir + QDir::separator() + sub;
        addWatchedDirectory(fullPath);

        // Iterate through files inside TSrecover.X
        QDirIterator it(fullPath, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            updateStatsForFile(it.filePath());
        }
    }
}

void PhotoRecWorker::onDirectoryChanged(const QString &path)
{
    if (path == m_destinationBase) {
        // The main destination directory changed (a new TSrecover.X folder was created)
        QDir base(path);
        QStringList subDirs = base.entryList(QStringList() << "TSrecover.*", QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &sub : subDirs) {
            QString fullPath = path + QDir::separator() + sub;
            if (!m_watchedDirs.contains(fullPath)) {
                addWatchedDirectory(fullPath);
            }
        }
    } else {
        // A file was added directly into one of the watched TSrecover.X folders
        QDir dir(path);
        QStringList files = dir.entryList(QDir::Files | QDir::NoSymLinks);
        for (const QString &file : files) {
            QString fullPath = path + QDir::separator() + file;
            if (!m_processedFiles.contains(fullPath)) {
                updateStatsForFile(fullPath);
            }
        }
    }
}

void PhotoRecWorker::addWatchedDirectory(const QString &dirPath)
{
    if (m_watchedDirs.contains(dirPath)) return;
    if (m_watcher->addPath(dirPath)) {
        m_watchedDirs.insert(dirPath);
        m_stats.currentFolder = QFileInfo(dirPath).fileName();

        QDir dir(dirPath);
        QStringList files = dir.entryList(QDir::Files | QDir::NoSymLinks);
        for (const QString &file : files) {
            QString fullPath = dirPath + QDir::separator() + file;
            if (!m_processedFiles.contains(fullPath)) {
                updateStatsForFile(fullPath);
            }
        }
    }
}

void PhotoRecWorker::updateStatsForFile(const QString &filePath)
{
    if (m_processedFiles.contains(filePath)) return;
    m_processedFiles.insert(filePath);

    QFileInfo info(filePath);
    qint64 size = info.size();
    m_stats.totalFiles++;
    m_stats.totalSize += size;

    QString ext = getExtension(info.fileName());
    if (ext.isEmpty()) ext = "Unknown";
    m_stats.fileTypeCounts[ext]++;

    m_stats.recentFiles.prepend(filePath);
    if (m_stats.recentFiles.size() > 5)
        m_stats.recentFiles.removeLast();

    m_stats.currentFolder = info.absoluteDir().dirName();

    emit fileRecovered(filePath);
}

void PhotoRecWorker::emitStats()
{
    scanExistingFolders(m_destinationBase);

    qint64 elapsed = m_startTime.msecsTo(QDateTime::currentDateTime());
    m_stats.elapsedMs = elapsed;

    double seconds = elapsed / 1000.0;
    if (seconds > 0) {
        m_stats.speedFilesPerSec = m_stats.totalFiles / seconds;
        m_stats.speedMBPerSec = (m_stats.totalSize / (1024.0 * 1024.0)) / seconds;
    } else {
        m_stats.speedFilesPerSec = 0;
        m_stats.speedMBPerSec = 0;
    }

    emit statsUpdated(m_stats);
}


QString PhotoRecWorker::getExtension(const QString &fileName)
{
    int dot = fileName.lastIndexOf('.');
    if (dot == -1 || dot == fileName.length() - 1)
        return QString();
    return fileName.mid(dot + 1).toLower();
}

void PhotoRecWorker::onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    if (m_statsTimer) m_statsTimer->stop();
    if (m_watcher) m_watcher->removePaths(m_watcher->directories());

    // Final sweep to guarantee 100% accuracy on completion
    scanExistingFolders(m_destinationBase);
    emitStats();

    int fileCount = m_processedFiles.size();
    emit statusChanged("Deep scan complete.");
    emit recoveryFinished(fileCount, m_destinationBase);

    m_activeProcess = nullptr;
}