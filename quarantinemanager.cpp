#include "quarantinemanager.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>

#ifdef Q_OS_WIN
#include <windows.h>
#include <tlhelp32.h>
#else
#include <QStringList>
#include <signal.h>
#include <unistd.h>
#endif

QString QuarantineManager::quarantineFolderPath() {
    return QCoreApplication::applicationDirPath() + "/quarantine";
}

QString QuarantineManager::indexFilePath() {
    return quarantineFolderPath() + "/index.json";
}

void QuarantineManager::ensureQuarantineFolderExists() {
    QDir().mkpath(quarantineFolderPath());
}

QList<QuarantineEntry> QuarantineManager::loadIndex() {
    QList<QuarantineEntry> result;

    QFile file(indexFilePath());
    if (!file.open(QIODevice::ReadOnly)) return result; // no index yet = empty list, not an error

    QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isArray()) return result;

    for (const QJsonValue &val : doc.array()) {
        QJsonObject obj = val.toObject();
        QuarantineEntry entry;
        entry.originalPath = obj.value("original_path").toString();
        entry.filename = obj.value("filename").toString();
        entry.threatName = obj.value("threat_name").toString();
        entry.quarantinePath = obj.value("quarantine_path").toString();
        entry.quarantinedAt = obj.value("quarantined_at").toString();
        result.append(entry);
    }
    return result;
}

bool QuarantineManager::saveIndex(const QList<QuarantineEntry> &entries) {
    ensureQuarantineFolderExists();

    QJsonArray arr;
    for (const QuarantineEntry &entry : entries) {
        QJsonObject obj;
        obj["original_path"] = entry.originalPath;
        obj["filename"] = entry.filename;
        obj["threat_name"] = entry.threatName;
        obj["quarantine_path"] = entry.quarantinePath;
        obj["quarantined_at"] = entry.quarantinedAt;
        arr.append(obj);
    }

    QFile file(indexFilePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    file.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    return true;
}

bool QuarantineManager::quarantineFile(const QString &originalPath, const QString &threatName,
                                       QuarantineEntry &outEntry, QString &error) {
    ensureQuarantineFolderExists();

    QFileInfo info(originalPath);
    if (!info.exists()) {
        error = "File no longer exists at its original location.";
        return false;
    }

    // Avoid collisions: if "malware.exe" is already in the quarantine
    // folder, try "malware.exe.1", "malware.exe.2", etc.
    QString baseName = info.fileName();
    QString destPath = quarantineFolderPath() + "/" + baseName;
    int suffix = 1;
    while (QFile::exists(destPath)) {
        destPath = quarantineFolderPath() + "/" + baseName + "." + QString::number(suffix);
        suffix++;
    }

    // rename() is an atomic move when possible; fall back to copy+delete
    // for cross-volume moves (e.g. quarantine folder on a different drive).
    bool moved = QFile::rename(originalPath, destPath);
    if (!moved) {
        if (QFile::copy(originalPath, destPath)) {
            moved = QFile::remove(originalPath);
            if (!moved) {
                // Copy succeeded but couldn't remove the original --
                // clean up the copy so we don't end up with two copies.
                QFile::remove(destPath);
                error = "Could not remove the original file (it may be locked or in use).";
                return false;
            }
        } else {
            error = "Could not move the file into quarantine.";
            return false;
        }
    }

    outEntry.originalPath = originalPath;
    outEntry.filename = baseName;
    outEntry.threatName = threatName;
    outEntry.quarantinePath = destPath;
    outEntry.quarantinedAt = QDateTime::currentDateTime().toString("MMM d, hh:mm");

    QList<QuarantineEntry> entries = loadIndex();
    entries.append(outEntry);
    saveIndex(entries);

    return true;
}

bool QuarantineManager::restoreFile(const QuarantineEntry &entry, QString &error) {
    QDir().mkpath(QFileInfo(entry.originalPath).absolutePath());

    bool moved = QFile::rename(entry.quarantinePath, entry.originalPath);
    if (!moved) {
        if (QFile::copy(entry.quarantinePath, entry.originalPath)) {
            moved = QFile::remove(entry.quarantinePath);
        }
    }
    if (!moved) {
        error = "Could not restore the file to its original location.";
        return false;
    }

    QList<QuarantineEntry> entries = loadIndex();
    entries.removeIf([&](const QuarantineEntry &e) { return e.quarantinePath == entry.quarantinePath; });
    saveIndex(entries);
    return true;
}

bool QuarantineManager::deleteQuarantinedFile(const QuarantineEntry &entry, QString &error) {
    if (!QFile::remove(entry.quarantinePath)) {
        error = "Could not delete the quarantined file.";
        return false;
    }

    QList<QuarantineEntry> entries = loadIndex();
    entries.removeIf([&](const QuarantineEntry &e) { return e.quarantinePath == entry.quarantinePath; });
    saveIndex(entries);
    return true;
}

// ---------- Force-close a running instance before quarantining ----------

#ifdef Q_OS_WIN

QString QuarantineManager::closeProcessTreeForPath(const QString &path) {
    QString normalizedTarget = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return "";

    PROCESSENTRY32W entry;
    entry.dwSize = sizeof(entry);

    QList<DWORD> matchedPids;
    QList<QPair<DWORD, DWORD>> allProcesses; // pid, parentPid -- for tree walking

    if (Process32FirstW(snap, &entry)) {
        do {
            allProcesses.append({entry.th32ProcessID, entry.th32ParentProcessID});

            HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
            if (proc) {
                WCHAR imagePath[MAX_PATH];
                DWORD size = MAX_PATH;
                if (QueryFullProcessImageNameW(proc, 0, imagePath, &size)) {
                    QString procPath = QString::fromWCharArray(imagePath);
                    if (procPath.compare(normalizedTarget, Qt::CaseInsensitive) == 0) {
                        matchedPids.append(entry.th32ProcessID);
                    }
                }
                CloseHandle(proc);
            }
        } while (Process32NextW(snap, &entry));
    }
    CloseHandle(snap);

    if (matchedPids.isEmpty()) return "";

    // Walk the tree: also collect any child processes of each matched PID
    // (recursively), so a launcher + its worker processes all get closed.
    QList<DWORD> toKill = matchedPids;
    for (int i = 0; i < toKill.size(); i++) {
        DWORD pid = toKill[i];
        for (const auto &p : allProcesses) {
            if (p.second == pid && !toKill.contains(p.first)) {
                toKill.append(p.first);
            }
        }
    }

    int killedCount = 0;
    for (DWORD pid : toKill) {
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (h) {
            if (TerminateProcess(h, 1)) killedCount++;
            CloseHandle(h);
        }
    }

    if (killedCount == 0) return "";
    return QString("Closed %1 running process(es) using this file.").arg(killedCount);
}

#else

// POSIX fallback (Linux/macOS): used for local development and testing.
// Scans /proc to find any process whose executable matches `path`, then
// walks /proc/*/stat parent-pid chains to also close its children.
QString QuarantineManager::closeProcessTreeForPath(const QString &path) {
    QString target = QFileInfo(path).absoluteFilePath();

    QDir procDir("/proc");
    QStringList pidDirs = procDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);

    QList<qint64> matchedPids;
    QList<QPair<qint64, qint64>> allProcesses; // pid, parentPid

    for (const QString &pidStr : pidDirs) {
        bool ok = false;
        qint64 pid = pidStr.toLongLong(&ok);
        if (!ok) continue;

        QFile statFile(QString("/proc/%1/stat").arg(pid));
        if (statFile.open(QIODevice::ReadOnly)) {
            QString stat = QString::fromUtf8(statFile.readAll());
            int closeParen = stat.lastIndexOf(')');
            if (closeParen != -1) {
                QStringList fields = stat.mid(closeParen + 2).split(' ');
                if (fields.size() > 1) {
                    qint64 ppid = fields[1].toLongLong();
                    allProcesses.append({pid, ppid});
                }
            }
        }

        QFileInfo exeLink(QString("/proc/%1/exe").arg(pid));
        QString realTarget = exeLink.symLinkTarget();
        if (!realTarget.isEmpty() && realTarget == target) {
            matchedPids.append(pid);
        }
    }

    if (matchedPids.isEmpty()) return "";

    QList<qint64> toKill = matchedPids;
    for (int i = 0; i < toKill.size(); i++) {
        qint64 pid = toKill[i];
        for (const auto &p : allProcesses) {
            if (p.second == pid && !toKill.contains(p.first)) {
                toKill.append(p.first);
            }
        }
    }

    int killedCount = 0;
    for (qint64 pid : toKill) {
        if (::kill(static_cast<pid_t>(pid), SIGTERM) == 0) killedCount++;
    }

    if (killedCount == 0) return "";
    return QString("Closed %1 running process(es) using this file.").arg(killedCount);
}

#endif
