#ifndef QUARANTINEMANAGER_H
#define QUARANTINEMANAGER_H

#include <QString>
#include <QList>
#include <QDateTime>

// One entry in the persistent quarantine index (quarantine/index.json).
// This is what lets TrueShield reload the list of quarantined files
// after a restart, and what Restore uses to put a file back exactly
// where it came from.
struct QuarantineEntry {
    QString originalPath;
    QString filename;
    QString threatName;
    QString quarantinePath;  // where the isolated copy actually lives on disk
    QString quarantinedAt;
};

class QuarantineManager {
public:
    // Folder lives next to the app: <appDir>/quarantine/
    static QString quarantineFolderPath();
    static QString indexFilePath();

    static QList<QuarantineEntry> loadIndex();
    static bool saveIndex(const QList<QuarantineEntry> &entries);

    // Moves the file into the quarantine folder (renaming on collision),
    // appends a record to index.json. On failure, error is filled in
    // and the original file is left untouched.
    static bool quarantineFile(const QString &originalPath, const QString &threatName,
                                QuarantineEntry &outEntry, QString &error);

    // Moves the file back to entry.originalPath and removes it from the index.
    static bool restoreFile(const QuarantineEntry &entry, QString &error);

    // Permanently deletes the isolated copy and removes it from the index.
    static bool deleteQuarantinedFile(const QuarantineEntry &entry, QString &error);

    // Best-effort: if a process is currently running from `path`, terminate
    // it and its child process tree before we try to move/lock the file.
    // Returns a short human-readable summary ("" if nothing was running).
    static QString closeProcessTreeForPath(const QString &path);

private:
    static void ensureQuarantineFolderExists();
};

#endif // QUARANTINEMANAGER_H
