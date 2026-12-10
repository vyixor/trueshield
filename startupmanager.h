#ifndef STARTUPMANAGER_H
#define STARTUPMANAGER_H

#include <QString>
#include <QList>
#include <QIcon>

enum class StartupSource { HKCURun, HKLMRun, StartupFolder, PosixAutostart };

struct StartupEntry {
    QString name;
    QString command;
    StartupSource source;
    QString sourceLabel;   // human-readable, shown in the UI
    QString filePath;      // only used for StartupFolder (.lnk) / PosixAutostart (.desktop)
    QString uniqueId;      // internal id for the dialog to find this entry again -- not parsed
    bool enabled = true;
    QIcon icon;
};

// IMPORTANT DESIGN NOTE: disable/enable NEVER delete or move the original
// entry. On Windows this mirrors exactly what Task Manager's own Startup
// tab does -- it flips a flag in
// HKCU\...\Explorer\StartupApproved\Run (or \StartupFolder), leaving the
// real Run value / shortcut completely untouched. Nothing to lose, nothing
// to "recreate" on re-enable, and no way for it to desync into duplicates.
// On Linux (dev/test builds), the equivalent real mechanism is the
// freedesktop-standard "X-GNOME-Autostart-enabled=false" line inside the
// .desktop file itself -- same idea, different platform's real API.
class StartupManager {
public:
    static QList<StartupEntry> listEntries();
    static bool disableEntry(const StartupEntry &entry, QString &error);
    static bool enableEntry(const StartupEntry &entry, QString &error);
};

#endif // STARTUPMANAGER_H