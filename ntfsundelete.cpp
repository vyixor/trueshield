#include "ntfsundelete.h"
#include <cstring>

// ---------- Helpers for reading little-endian fields ----------
static uint16_t rd16(const uint8_t *p) { return p[0] | (p[1] << 8); }
static uint32_t rd32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
static uint64_t rd64(const uint8_t *p) {
    uint64_t lo = rd32(p);
    uint64_t hi = rd32(p + 4);
    return lo | (hi << 32);
}
static int8_t rdSigned8(const uint8_t *p) { return static_cast<int8_t>(p[0]); }

NtfsVolumeLayout NtfsUndelete::parseBootSector(const QByteArray &sector0) {
    NtfsVolumeLayout layout;
    if (sector0.size() < 512) return layout;

    const uint8_t *b = reinterpret_cast<const uint8_t*>(sector0.constData());

    // "NTFS    " signature lives at offset 0x03, 8 bytes. Confirms this
    // is actually an NTFS boot sector before we trust anything else in it.
    if (std::memcmp(b + 0x03, "NTFS    ", 8) != 0) return layout;

    layout.bytesPerSector = rd16(b + 0x0B);
    layout.sectorsPerCluster = b[0x0D];
    layout.bytesPerCluster = layout.bytesPerSector * layout.sectorsPerCluster;
    layout.mftStartCluster = rd64(b + 0x30);

    int8_t clustersPerRecord = rdSigned8(b + 0x40);
    if (clustersPerRecord >= 0) {
        layout.bytesPerFileRecord = static_cast<uint32_t>(clustersPerRecord) * layout.bytesPerCluster;
    } else {
        // Negative means "2^abs(value) bytes" -- the common case is -10,
        // meaning 1024-byte file records, regardless of cluster size.
        layout.bytesPerFileRecord = 1u << (-clustersPerRecord);
    }

    layout.valid = layout.bytesPerSector > 0 && layout.sectorsPerCluster > 0 &&
                    layout.bytesPerFileRecord > 0;
    return layout;
}

bool NtfsUndelete::hasValidMagic(const QByteArray &record) {
    if (record.size() < 4) return false;
    return std::memcmp(record.constData(), "FILE", 4) == 0;
}

bool NtfsUndelete::applyFixup(QByteArray &record) {
    if (!hasValidMagic(record)) return false;

    uint8_t *b = reinterpret_cast<uint8_t*>(record.data());
    uint16_t usaOfs = rd16(b + 0x04);
    uint16_t usaCount = rd16(b + 0x06); // includes the USN itself as entry 0

    if (usaCount == 0 || usaOfs == 0 || usaOfs + usaCount * 2 > record.size()) {
        return false; // malformed -- don't touch the buffer further
    }

    uint16_t usn = rd16(b + usaOfs);

    // Entries 1..usaCount-1 hold the real bytes that belong at the end of
    // each 512-byte sector within this record; those positions currently
    // hold a copy of usn instead (that's how NTFS detects torn writes).
    for (int i = 1; i < usaCount; i++) {
        int sectorEndOffset = i * 512 - 2;
        if (sectorEndOffset + 2 > record.size()) break;

        uint16_t placeholder = rd16(b + sectorEndOffset);
        if (placeholder != usn) {
            // Torn write detected. We still proceed (many recovery tools
            // do) since the rest of the record is very likely still
            // usable, but this record is a lower-confidence recovery.
        }
        uint16_t realBytes = rd16(b + usaOfs + i * 2);
        b[sectorEndOffset] = realBytes & 0xFF;
        b[sectorEndOffset + 1] = (realBytes >> 8) & 0xFF;
    }
    return true;
}

bool NtfsUndelete::isRecordInUse(const QByteArray &record) {
    if (record.size() < 0x18) return false;
    uint16_t flags = rd16(reinterpret_cast<const uint8_t*>(record.constData()) + 0x16);
    return (flags & 0x0001) != 0;
}

bool NtfsUndelete::isRecordDirectory(const QByteArray &record) {
    if (record.size() < 0x18) return false;
    uint16_t flags = rd16(reinterpret_cast<const uint8_t*>(record.constData()) + 0x16);
    return (flags & 0x0002) != 0;
}

QString NtfsUndelete::utf16leToQString(const uint8_t *data, int charCount) {
    QString result;
    result.reserve(charCount);
    for (int i = 0; i < charCount; i++) {
        uint16_t ch = rd16(data + i * 2);
        result.append(QChar(ch));
    }
    return result;
}

QList<NtfsDataRun> NtfsUndelete::decodeDataRuns(const uint8_t *data, int maxLen) {
    QList<NtfsDataRun> runs;
    int pos = 0;
    int64_t currentLcn = 0; // data runs store LCN as a DELTA from the previous run

    while (pos < maxLen) {
        uint8_t header = data[pos];
        if (header == 0x00) break; // end of run list
        pos++;

        int lengthBytes = header & 0x0F;
        int offsetBytes = (header >> 4) & 0x0F;
        if (pos + lengthBytes + offsetBytes > maxLen) break; // malformed, stop safely

        uint64_t length = 0;
        for (int i = 0; i < lengthBytes; i++) {
            length |= static_cast<uint64_t>(data[pos + i]) << (8 * i);
        }
        pos += lengthBytes;

        NtfsDataRun run;
        run.length = length;

        if (offsetBytes == 0) {
            // Sparse run -- these clusters are logically zero, no LCN.
            run.lcn = -1;
        } else {
            // Signed little-endian delta -- must sign-extend from
            // however many bytes are actually present.
            int64_t delta = 0;
            for (int i = 0; i < offsetBytes; i++) {
                delta |= static_cast<int64_t>(data[pos + i]) << (8 * i);
            }
            // Sign-extend if the top bit of the last byte is set.
            uint8_t topByte = data[pos + offsetBytes - 1];
            if (topByte & 0x80) {
                for (int i = offsetBytes; i < 8; i++) {
                    delta |= (static_cast<int64_t>(0xFF) << (8 * i));
                }
            }
            currentLcn += delta;
            run.lcn = currentLcn;
        }
        pos += offsetBytes;

        runs.append(run);
    }
    return runs;
}

bool NtfsUndelete::parseRecord(const QByteArray &record, uint64_t recordNumber,
                                NtfsDeletedEntry &outEntry) {
    if (!hasValidMagic(record)) return false;

    const uint8_t *b = reinterpret_cast<const uint8_t*>(record.constData());
    uint16_t attrsOffset = rd16(b + 0x14);
    uint32_t bytesInUse = rd32(b + 0x18);

    if (attrsOffset == 0 || attrsOffset >= record.size()) return false;

    bool foundName = false;
    int pos = attrsOffset;

    // Prefer the Win32 (or Win32&DOS) name if multiple $FILE_NAME
    // attributes exist (a file can have both a long name and an
    // 8.3 DOS alias) -- the Win32 one is what the user actually saw.
    QString bestName;
    int bestNamespaceRank = -1;

    while (pos + 8 <= static_cast<int>(bytesInUse) && pos + 8 <= record.size()) {
        uint32_t attrType = rd32(b + pos);
        if (attrType == 0xFFFFFFFF) break; // end-of-attributes marker

        uint32_t attrLen = rd32(b + pos + 0x04);
        if (attrLen == 0 || pos + static_cast<int>(attrLen) > record.size()) break;

        uint8_t nonResident = b[pos + 0x08];

        if (attrType == 0x30) { // $FILE_NAME
            uint16_t valueOffset = nonResident ? 0 : rd16(b + pos + 0x14);
            if (!nonResident && valueOffset > 0) {
                const uint8_t *val = b + pos + valueOffset;
                uint8_t nameLen = val[0x40];
                uint8_t nameSpace = val[0x41];
                // Rank namespaces so Win32 (1) or Win32&DOS (3) win over
                // a bare DOS 8.3 alias (2) or POSIX (0) if both exist.
                int rank = (nameSpace == 1 || nameSpace == 3) ? 2 : (nameSpace == 0 ? 1 : 0);
                if (rank > bestNamespaceRank && nameLen > 0) {
                    bestName = utf16leToQString(val + 0x42, nameLen);
                    bestNamespaceRank = rank;
                    // Parent directory reference: low 48 bits are the MFT
                    // record number, high 16 bits are a sequence number we
                    // don't need for simple path reconstruction.
                    uint64_t parentRef = rd64(val + 0x00) & 0x0000FFFFFFFFFFFFULL;
                    outEntry.parentRecordNumber = parentRef;
                    outEntry.modifiedTime = QDateTime(); // filled from $STANDARD_INFORMATION if needed later
                }
            }
        } else if (attrType == 0x80) { // $DATA (unnamed = main file content)
            uint8_t nameLength = b[pos + 0x09];
            if (nameLength == 0) { // only care about the unnamed primary stream
                if (nonResident == 0) {
                    uint32_t valueLength = rd32(b + pos + 0x10);
                    uint16_t valueOffset = rd16(b + pos + 0x14);
                    if (pos + valueOffset + valueLength <= record.size()) {
                        outEntry.isResident = true;
                        outEntry.residentData = QByteArray(
                            reinterpret_cast<const char*>(b + pos + valueOffset), valueLength);
                        outEntry.sizeBytes = valueLength;
                    }
                } else {
                    uint64_t realSize = rd64(b + pos + 0x30);
                    uint16_t runsOffset = rd16(b + pos + 0x20);
                    int runsMaxLen = static_cast<int>(attrLen) - runsOffset;
                    if (runsOffset > 0 && runsMaxLen > 0) {
                        outEntry.isResident = false;
                        outEntry.dataRuns = decodeDataRuns(b + pos + runsOffset, runsMaxLen);
                        outEntry.sizeBytes = realSize;
                    }
                }
            }
        }

        pos += attrLen;
    }

    if (bestNamespaceRank >= 0) {
        outEntry.name = bestName;
        outEntry.mftRecordNumber = recordNumber;
        foundName = true;
    }

    return foundName;
}
