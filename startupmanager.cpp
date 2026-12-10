#include "startupmanager.h"
#include <QSettings>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileIconProvider>
#include <QTextStream>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#ifdef Q_OS_WIN

// ---------- Windows: real Run keys via QSettings, real StartupApproved
//            flag via RAW Win32 registry calls ----------
//
// Windows stores two independent things per startup item:
//   1. The actual command to run (Run key value, or a .lnk in the Startup
//      folder) -- this is what we display and NEVER touch on disable.
//      Plain strings, so QSettings is fine here.
//   2. Whether it's currently approved to run (a small binary blob under
//      ...\Explorer\StartupApproved\Run, keyed by the SAME value name).
//      Byte 0 of that blob is the flag Windows itself checks: 0x02 = enabled,
//      0x03 = disabled.
//
// IMPORTANT: the approved-flag blob is read/written with raw RegOpenKeyExW /
// RegSetValueExW / RegQueryValueExW, NOT QSettings. QSettings can wrap or
// re-encode QByteArray values for its own cross-format bookkeeping rather
// than writing an untagged REG_BINARY -- which would mean our own read-back
// verification passes (since it reads through the same encoding it wrote),
// while Explorer/Task Manager -- which reads the raw bytes directly -- never
// sees the change. Using the real Win32 API here removes that ambiguity
// entirely: what we write is byte-for-byte what Explorer reads.

static const char *kHKCURun = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const char *kHKLMRun = "HKEY_LOCAL_MACHINE\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t *kApprovedRunPath =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
static const wchar_t *kApprovedFolderPath =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\StartupFolder";

// Reads the raw binary value. Returns true and fills `outBlob` if the value
// exists; returns false if it doesn't (which just means "never toggled").
static bool readApprovedBlob(const wchar_t *subKey, const QString &valueName, QByteArray &outBlob) {
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, subKey, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }

    BYTE buffer[64];
    DWORD size = sizeof(buffer);
    DWORD type = 0;
    LONG result = RegQueryValueExW(key, reinterpret_cast<const wchar_t*>(valueName.utf16()),
                                   nullptr, &type, buffer, &size);
    RegCloseKey(key);

    if (result != ERROR_SUCCESS || type != REG_BINARY) return false;
    outBlob = QByteArray(reinterpret_cast<char*>(buffer), static_cast<int>(size));
    return true;
}

// Writes the raw binary value, creating the key path if it doesn't exist yet.
static bool writeApprovedBlob(const wchar_t *subKey, const QString &valueName, const QByteArray &blob) {
    HKEY key;
    DWORD disposition;
    LONG openResult = RegCreateKeyExW(HKEY_CURRENT_USER, subKey, 0, nullptr,
                                      REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr,
                                      &key, &disposition);
    if (openResult != ERROR_SUCCESS) return false;

    LONG setResult = RegSetValueExW(key, reinterpret_cast<const wchar_t*>(valueName.utf16()),
                                    0, REG_BINARY,
                                    reinterpret_cast<const BYTE*>(blob.constData()),
                                    static_cast<DWORD>(blob.size()));
    RegCloseKey(key);
    return setResult == ERROR_SUCCESS;
}

static bool isApprovedEnabled(const wchar_t *subKey, const QString &valueName) {
    QByteArray blob;
    if (!readApprovedBlob(subKey, valueName, blob)) return true; // never toggled = Windows' default
    if (blob.isEmpty()) return true;
    return static_cast<unsigned char>(blob.at(0)) == 0x02;
}

static bool setApprovedEnabled(const wchar_t *subKey, const QString &valueName, bool enable) {
    QByteArray blob;
    if (!readApprovedBlob(subKey, valueName, blob) || blob.size() < 12) {
        blob = QByteArray(12, char(0)); // fresh entry: real 12-byte layout, zeroed timestamp
    }
    blob[0] = enable ? char(0x02) : char(0x03);
    return writeApprovedBlob(subKey, valueName, blob);
}

static QString extractExePath(const QString &command) {
    QString exePath = command;
    if (exePath.startsWith('"')) {
        int endQuote = exePath.indexOf('"', 1);
        if (endQuote != -1) exePath = exePath.mid(1, endQuote - 1);
    } else {
        exePath = exePath.split(' ').first();
    }
    return exePath;
}

QList<StartupEntry> StartupManager::listEntries() {
    QList<StartupEntry> result;
    QFileIconProvider iconProvider;

    auto readRunKey = [&](const char *keyPath, StartupSource src, const QString &label) {
        QSettings settings(keyPath, QSettings::NativeFormat);
        for (const QString &name : settings.allKeys()) {
            StartupEntry entry;
            entry.name = name;
            entry.command = settings.value(name).toString();
            entry.source = src;
            entry.sourceLabel = label;
            entry.uniqueId = QString("run::%1").arg(name);
            entry.icon = iconProvider.icon(QFileInfo(extractExePath(entry.command)));
            entry.enabled = isApprovedEnabled(kApprovedRunPath, name);
            result.append(entry);
        }
    };

    readRunKey(kHKCURun, StartupSource::HKCURun, "Registry (Current User)");
    readRunKey(kHKLMRun, StartupSource::HKLMRun, "Registry (All Users)");

    QString startupFolder = QDir::homePath() +
                            "/AppData/Roaming/Microsoft/Windows/Start Menu/Programs/Startup";
    QDir dir(startupFolder);
    for (const QFileInfo &fi : dir.entryInfoList(QDir::Files)) {
        StartupEntry entry;
        entry.name = fi.completeBaseName();
        entry.command = fi.absoluteFilePath();
        entry.source = StartupSource::StartupFolder;
        entry.sourceLabel = "Startup Folder";
        entry.filePath = fi.absoluteFilePath();
        entry.uniqueId = QString("folder::%1").arg(fi.fileName());
        entry.icon = iconProvider.icon(fi);
        entry.enabled = isApprovedEnabled(kApprovedFolderPath, fi.fileName());
        result.append(entry);
    }

    return result;
}

bool StartupManager::disableEntry(const StartupEntry &entry, QString &error) {
    const wchar_t *subKey = (entry.source == StartupSource::StartupFolder)
    ? kApprovedFolderPath : kApprovedRunPath;
    QString valueName = (entry.source == StartupSource::StartupFolder)
                            ? QFileInfo(entry.filePath).fileName() : entry.name;

    if (!setApprovedEnabled(subKey, valueName, false)) {
        error = "Windows did not accept the change. Try running TrueShield as Administrator.";
        return false;
    }
    // Verify against the raw bytes, not through any abstraction.
    if (isApprovedEnabled(subKey, valueName)) {
        error = "The change did not take effect. Try running TrueShield as Administrator.";
        return false;
    }
    return true;
}

bool StartupManager::enableEntry(const StartupEntry &entry, QString &error) {
    const wchar_t *subKey = (entry.source == StartupSource::StartupFolder)
    ? kApprovedFolderPath : kApprovedRunPath;
    QString valueName = (entry.source == StartupSource::StartupFolder)
                            ? QFileInfo(entry.filePath).fileName() : entry.name;

    if (!setApprovedEnabled(subKey, valueName, true)) {
        error = "Windows did not accept the change. Try running TrueShield as Administrator.";
        return false;
    }
    if (!isApprovedEnabled(subKey, valueName)) {
        error = "The change did not take effect. Try running TrueShield as Administrator.";
        return false;
    }
    return true;
}

#else

// ---------- Linux/macOS dev build: the real freedesktop autostart flag ----------
// X-GNOME-Autostart-enabled=false inside the .desktop file itself is the
// actual mechanism GNOME/KDE/etc. use to skip an autostart entry without
// removing it -- same "flag, don't delete" idea, different platform's real API.

static QStringList readDesktopFileLines(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    QStringList lines;
    QTextStream stream(&f);
    while (!stream.atEnd()) lines << stream.readLine();
    return lines;
}

static bool writeDesktopFileLines(const QString &path, const QStringList &lines) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) return false;
    QTextStream stream(&f);
    for (const QString &line : lines) stream << line << '\n';
    return true;
}

QList<StartupEntry> StartupManager::listEntries() {
    QList<StartupEntry> result;
    QFileIconProvider iconProvider;

    QDir dir(QDir::homePath() + "/.config/autostart");
    for (const QFileInfo &fi : dir.entryInfoList({"*.desktop"}, QDir::Files)) {
        QStringList lines = readDesktopFileLines(fi.absoluteFilePath());

        QString name, exec, iconName;
        bool enabled = true;
        for (const QString &line : lines) {
            if (line.startsWith("Name=") && name.isEmpty()) name = line.mid(5);
            else if (line.startsWith("Exec=")) exec = line.mid(5);
            else if (line.startsWith("Icon=")) iconName = line.mid(5);
            else if (line.startsWith("X-GNOME-Autostart-enabled=")) {
                enabled = line.mid(26).trimmed().compare("false", Qt::CaseInsensitive) != 0;
            }
        }
        if (name.isEmpty()) name = fi.completeBaseName();

        StartupEntry entry;
        entry.name = name;
        entry.command = exec;
        entry.source = StartupSource::PosixAutostart;
        entry.sourceLabel = "Autostart";
        entry.filePath = fi.absoluteFilePath();
        entry.uniqueId = QString("autostart::%1").arg(fi.absoluteFilePath());
        entry.enabled = enabled;

        QString exePath = exec.split(' ').first();
        entry.icon = iconProvider.icon(QFileInfo(exePath));
        if (entry.icon.isNull()) entry.icon = QIcon::fromTheme(iconName);

        result.append(entry);
    }
    return result;
}

static bool setAutostartEnabled(const QString &filePath, bool enabled, QString &error) {
    QStringList lines = readDesktopFileLines(filePath);
    if (lines.isEmpty()) {
        error = "Could not read the autostart entry.";
        return false;
    }

    bool foundKey = false;
    for (QString &line : lines) {
        if (line.startsWith("X-GNOME-Autostart-enabled=")) {
            line = QString("X-GNOME-Autostart-enabled=%1").arg(enabled ? "true" : "false");
            foundKey = true;
            break;
        }
    }
    if (!foundKey) {
        lines.append(QString("X-GNOME-Autostart-enabled=%1").arg(enabled ? "true" : "false"));
    }

    if (!writeDesktopFileLines(filePath, lines)) {
        error = "Could not save the change to the autostart entry.";
        return false;
    }

    QStringList reread = readDesktopFileLines(filePath);
    for (const QString &line : reread) {
        if (line.startsWith("X-GNOME-Autostart-enabled=")) {
            bool nowEnabled = line.mid(26).trimmed().compare("false", Qt::CaseInsensitive) != 0;
            if (nowEnabled == enabled) return true;
        }
    }
    error = "Change did not save correctly.";
    return false;
}

bool StartupManager::disableEntry(const StartupEntry &entry, QString &error) {
    return setAutostartEnabled(entry.filePath, false, error);
}

bool StartupManager::enableEntry(const StartupEntry &entry, QString &error) {
    return setAutostartEnabled(entry.filePath, true, error);
}

#endif