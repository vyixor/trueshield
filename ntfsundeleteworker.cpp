#include "ntfsundeleteworker.h"
#include <QFile>
#include <QDir>
#include <QFileInfo>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <unistd.h>
#endif

bool NtfsUndeleteWorker::isRunningElevated() {
#ifdef Q_OS_WIN
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elevation;
    DWORD size = sizeof(elevation);
    bool elevated = false;
    if (GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size)) {
        elevated = elevation.TokenIsElevated != 0;
    }
    CloseHandle(token);
    return elevated;
#else
    return geteuid() == 0;
#endif
}

namespace {

// Hides Windows' sector-alignment requirement for raw volume reads behind
// a plain readAt(offset, length). On non-Windows this is just a QFile --
// what every test in this session has validated the parsing logic against.
class RawReader {
public:
    bool open(const QString &path) {
#ifdef Q_OS_WIN
        m_handle = CreateFileW(reinterpret_cast<const wchar_t*>(path.utf16()),
                                GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                nullptr, OPEN_EXISTING, 0, nullptr);
        return m_handle != INVALID_HANDLE_VALUE;
#else
        m_file.setFileName(path);
        return m_file.open(QIODevice::ReadOnly);
#endif
    }

    QByteArray readAt(quint64 offset, quint64 length, quint32 alignment = 512) {
        quint64 alignedOffset = (offset / alignment) * alignment;
        quint64 alignedEnd = ((offset + length + alignment - 1) / alignment) * alignment;
        quint64 alignedLength = alignedEnd - alignedOffset;

        QByteArray buffer(static_cast<int>(alignedLength), 0);

#ifdef Q_OS_WIN
        LARGE_INTEGER li;
        li.QuadPart = static_cast<LONGLONG>(alignedOffset);
        if (!SetFilePointerEx(m_handle, li, nullptr, FILE_BEGIN)) return {};
        DWORD bytesRead = 0;
        if (!ReadFile(m_handle, buffer.data(), static_cast<DWORD>(alignedLength), &bytesRead, nullptr)) return {};
        buffer.resize(static_cast<int>(bytesRead));
#else
        m_file.seek(static_cast<qint64>(alignedOffset));
        qint64 got = m_file.read(buffer.data(), static_cast<qint64>(alignedLength));
        if (got < 0) return {};
        buffer.resize(static_cast<int>(got));
#endif

        quint64 trimFront = offset - alignedOffset;
        if (trimFront > 0 || buffer.size() > static_cast<int>(length)) {
            buffer = buffer.mid(static_cast<int>(trimFront), static_cast<int>(length));
        }
        return buffer;
    }

    ~RawReader() {
#ifdef Q_OS_WIN
        if (m_handle && m_handle != INVALID_HANDLE_VALUE) CloseHandle(m_handle);
#endif
    }

private:
#ifdef Q_OS_WIN
    HANDLE m_handle = nullptr;
#else
    QFile m_file;
#endif
};

} // namespace

void NtfsUndeleteWorker::cancel() {
    m_cancelRequested.storeRelaxed(1);
}

void NtfsUndeleteWorker::scanForDeletedFiles(const QString &devicePath) {
    m_cancelRequested.storeRelaxed(0);
    m_scannedEntries.clear();

#ifdef Q_OS_WIN
    if (!isRunningElevated()) {
        emit scanError("Reading raw drive data needs Administrator rights. Restart TrueShield as Administrator and try again.");
        return;
    }
#endif

    RawReader reader;
    if (!reader.open(devicePath)) {
        emit scanError("Could not open the drive for reading. Make sure it's not locked by another program.");
        return;
    }

    QByteArray sector0 = reader.readAt(0, 512);
    NtfsVolumeLayout layout = NtfsUndelete::parseBootSector(sector0);
    if (!layout.valid) {
        emit scanError("This drive doesn't look like NTFS. Try Deep Scan instead -- it works on any file system.");
        return;
    }

    quint64 mftOffset = layout.mftStartCluster * layout.bytesPerCluster;
    const quint64 maxRecords = 200000; // generous bound; never loops unboundedly on a corrupt image

    QMap<quint64, QPair<QString, quint64>> nameAndParent; // for every record seen, in-use or not
    QList<RecoveredFileInfo> results;

    for (quint64 i = 0; i < maxRecords; i++) {
        if (m_cancelRequested.loadRelaxed()) {
            emit scanError("Scan cancelled.");
            return;
        }

        QByteArray record = reader.readAt(mftOffset + i * layout.bytesPerFileRecord, layout.bytesPerFileRecord);
        if (record.size() < static_cast<int>(layout.bytesPerFileRecord)) break; // ran off the end of the device

        if (!NtfsUndelete::hasValidMagic(record)) continue;
        if (!NtfsUndelete::applyFixup(record)) continue;

        bool isDir = NtfsUndelete::isRecordDirectory(record);
        bool inUse = NtfsUndelete::isRecordInUse(record);

        NtfsDeletedEntry entry;
        if (!NtfsUndelete::parseRecord(record, i, entry)) continue;

        nameAndParent.insert(i, {entry.name, entry.parentRecordNumber});

        if (!inUse && !isDir) {
            m_scannedEntries.insert(i, entry);

            RecoveredFileInfo info;
            info.mftRecordNumber = i;
            info.name = entry.name;
            info.size = entry.sizeBytes;
            info.modifiedTime = entry.modifiedTime;
            info.recoverable = entry.recoverable;
            results.append(info);
        }

        if (i % 500 == 0) {
            emit progressChanged(static_cast<int>((i * 100) / maxRecords),
                QString("Scanned %1 MFT records, found %2 deleted file(s) so far").arg(i).arg(results.size()));
        }
    }

    // Second pass: now that every record's name+parent is cached, resolve
    // full paths for the deleted files we found.
    for (RecoveredFileInfo &info : results) {
        info.fullPath = reconstructPath(info.mftRecordNumber, nameAndParent);
    }

    emit progressChanged(100, QString("Scan complete: %1 recoverable file(s) found").arg(results.size()));
    emit scanFinished(results);
}

QString NtfsUndeleteWorker::reconstructPath(quint64 recordNumber,
                                             const QMap<quint64, QPair<QString, quint64>> &nameAndParent,
                                             int depth) const {
    if (depth > 64) return "...";
    auto it = nameAndParent.find(recordNumber);
    if (it == nameAndParent.end()) return QString();

    const QString &name = it.value().first;
    quint64 parent = it.value().second;

    if (recordNumber == 5 || parent == recordNumber) return QString(); // record 5 = volume root

    QString parentPath = reconstructPath(parent, nameAndParent, depth + 1);
    return parentPath.isEmpty() ? name : parentPath + "/" + name;
}

void NtfsUndeleteWorker::recoverFile(const QString &devicePath, quint64 mftRecordNumber, const QString &destinationPath) {
    auto it = m_scannedEntries.find(mftRecordNumber);
    if (it == m_scannedEntries.end()) {
        emit recoverFinished(false, "This file's record wasn't found in the last scan. Try scanning again.");
        return;
    }
    const NtfsDeletedEntry &entry = it.value();
    if (!entry.recoverable) {
        emit recoverFinished(false, "This file type isn't supported by Quick Recovery.");
        return;
    }

    QByteArray content;

    if (entry.isResident) {
        content = entry.residentData; // already captured during the scan pass
    } else {
        RawReader reader;
        if (!reader.open(devicePath)) {
            emit recoverFinished(false, "Could not reopen the drive for reading.");
            return;
        }
        QByteArray sector0 = reader.readAt(0, 512);
        NtfsVolumeLayout layout = NtfsUndelete::parseBootSector(sector0);
        if (!layout.valid) {
            emit recoverFinished(false, "Could not re-read the volume layout.");
            return;
        }
        for (const NtfsDataRun &run : entry.dataRuns) {
            if (run.lcn < 0) continue; // sparse -- nothing to read
            content.append(reader.readAt(static_cast<quint64>(run.lcn) * layout.bytesPerCluster,
                                          run.length * layout.bytesPerCluster));
        }
        if (static_cast<quint64>(content.size()) > entry.sizeBytes) content.truncate(static_cast<int>(entry.sizeBytes));
    }

    if (content.isEmpty() && entry.sizeBytes > 0) {
        emit recoverFinished(false, "Could not read this file's data -- the clusters may have been reused already.");
        return;
    }

    QDir().mkpath(QFileInfo(destinationPath).absolutePath());
    QFile out(destinationPath);
    if (!out.open(QIODevice::WriteOnly)) {
        emit recoverFinished(false, "Could not write to the destination folder.");
        return;
    }
    out.write(content);
    out.close();

    emit recoverFinished(true, QString("Recovered %1 bytes to %2").arg(content.size()).arg(destinationPath));
}
