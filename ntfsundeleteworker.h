#ifndef NTFSUNDELETEWORKER_H
#define NTFSUNDELETEWORKER_H

#include <QObject>
#include <QString>
#include <QMap>
#include <QAtomicInt>
#include "ntfsundelete.h"

// One deleted file as reported to the UI -- adds the reconstructed full
// path on top of what the validated NtfsDeletedEntry gives us.
struct RecoveredFileInfo {
    quint64 mftRecordNumber = 0;
    QString name;
    QString fullPath;
    quint64 size = 0;
    QDateTime modifiedTime;
    bool recoverable = true;
};

Q_DECLARE_METATYPE(RecoveredFileInfo)

// Threads the validated, unit-tested NtfsUndelete:: static parsing methods
// onto a background QThread (same pattern as ScanWorker/ChkdskWorker),
// adds device I/O (with Windows sector-alignment handling), path
// reconstruction across the cached record map, and progress reporting.
class NtfsUndeleteWorker : public QObject {
    Q_OBJECT

public:
    explicit NtfsUndeleteWorker(QObject *parent = nullptr) : QObject(parent) {}

    static bool isRunningElevated();

public slots:
    // devicePath: "\\\\.\\D:" on Windows, or a plain file path to an NTFS
    // image (what this was validated against) for local testing.
    void scanForDeletedFiles(const QString &devicePath);
    void recoverFile(const QString &devicePath, quint64 mftRecordNumber, const QString &destinationPath);
    void cancel();

signals:
    void progressChanged(int percent, const QString &status);
    void scanFinished(QList<RecoveredFileInfo> files);
    void scanError(const QString &message);
    void recoverFinished(bool success, const QString &message);

private:
    QString reconstructPath(quint64 recordNumber, const QMap<quint64, QPair<QString, quint64>> &nameAndParent, int depth = 0) const;

    QAtomicInt m_cancelRequested{0};
    QMap<quint64, NtfsDeletedEntry> m_scannedEntries; // cached from the last scan, for recoverFile() to use
};

#endif // NTFSUNDELETEWORKER_H
