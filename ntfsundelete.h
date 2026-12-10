#ifndef NTFSUNDELETE_H
#define NTFSUNDELETE_H

#include <QString>
#include <QList>
#include <QDateTime>
#include <cstdint>

// One data run: a contiguous span of clusters on disk. lcn == -1 means
// "sparse" (no real data, just zero-filled space) rather than a real
// cluster location.
struct NtfsDataRun {
    int64_t lcn;    // logical cluster number where this run starts (-1 = sparse)
    uint64_t length; // number of clusters in this run
};

// One recoverable entry found in the MFT: a file whose record is marked
// "not in use" (deleted) but whose data hasn't been overwritten yet.
struct NtfsDeletedEntry {
    QString name;
    uint64_t mftRecordNumber = 0;
    uint64_t parentRecordNumber = 0; // MFT record of the containing folder -- lets a caller walk up to build a full path
    uint64_t sizeBytes = 0;
    QDateTime modifiedTime;
    bool isResident = false;
    QByteArray residentData;       // used when isResident is true
    QList<NtfsDataRun> dataRuns;   // used when isResident is false
    bool recoverable = true;       // false if we couldn't parse enough to recover it
};

// Everything needed to translate cluster numbers into byte offsets on
// the volume, read straight from the boot sector.
struct NtfsVolumeLayout {
    uint32_t bytesPerSector = 0;
    uint32_t sectorsPerCluster = 0;
    uint32_t bytesPerCluster = 0;
    uint32_t bytesPerFileRecord = 0;
    uint64_t mftStartCluster = 0;
    bool valid = false;
};

class NtfsUndelete {
public:
    // Parses the 512-byte NTFS boot sector (sector 0 of the volume).
    static NtfsVolumeLayout parseBootSector(const QByteArray &sector0);

    // Applies the "fixup" (Update Sequence Array) to a raw MFT record
    // buffer in place. Must be called before reading anything else out
    // of the record. Returns false if the record fails its own
    // consistency check (torn write / not actually an MFT record).
    static bool applyFixup(QByteArray &record);

    // True if the record's magic number is "FILE" (a valid record) as
    // opposed to "BAAD" (marked corrupt by NTFS itself) or garbage.
    static bool hasValidMagic(const QByteArray &record);

    // Bit 0 of the flags field: whether NTFS currently considers this
    // record "in use". A deleted-but-not-yet-overwritten file has this
    // bit cleared while its data and name are often still fully intact.
    static bool isRecordInUse(const QByteArray &record);
    static bool isRecordDirectory(const QByteArray &record);

    // Walks a fixed-up record's attribute list and extracts whatever we
    // can find: filename from $FILE_NAME (0x30), size/content from
    // $DATA (0x80). Returns false if no usable filename was found.
    static bool parseRecord(const QByteArray &record, uint64_t recordNumber,
                             NtfsDeletedEntry &outEntry);

    // Decodes a data-run byte sequence (as found after a non-resident
    // attribute's data-runs offset) into a list of NtfsDataRun entries.
    static QList<NtfsDataRun> decodeDataRuns(const uint8_t *data, int maxLen);

private:
    static QString utf16leToQString(const uint8_t *data, int charCount);
};

#endif // NTFSUNDELETE_H
