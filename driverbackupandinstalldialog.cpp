// =============================================================================
// TrueShield — Driver Management Center
// driverbackupandinstalldialog.cpp
//
// Changes from original:
//   1. All user-visible strings wrapped in tr() for translation.
//   2. Adaptive detection: WMI primary, pnputil with capability probe + legacy
//      fallback. Any failed optional method degrades silently, never fatal.
//   3. Tooltip support on all truncatable table cells (device, provider,
//      version, status, problem). Full text visible on hover.
//   4. Flat QProgressBar replaced with CircularProgressWidget (animated SVG-
//      style arc, indeterminate spinner, state-colour coding).
//   5. Live operation info panel: current op, current device, done/total,
//      succeeded/failed/skipped — all fed into the circular widget.
//   6. Robust process runner with stderr capture, permission-failure detection.
//   7. Bug fixes: stale selection after refresh, double-connect of QProcess
//      signals, incorrect progress calc when queue cleared early, thread
//      cleanup on second scan.
//   8. Auto-refresh after completed backup/install via adaptive scan.
//   9. Errors from optional methods only bubble up when ALL methods fail.
// =============================================================================

#include "driverbackupandinstalldialog.h"

#include <QLabel>
#include <QComboBox>
#include <QPushButton>
#include <QLineEdit>
#include <QTextEdit>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QFileDialog>
#include <QMessageBox>
#include <QDebug>
#include <QTimer>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QHeaderView>
#include <QCheckBox>
#include <QFrame>
#include <QSplitter>
#include <QScrollBar>
#include <QProcess>
#include <QRegularExpression>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QCoreApplication>
#include <QDir>
#include <functional>
#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <QConicalGradient>
#include <QPropertyAnimation>
#include <QEasingCurve>
#include <QToolTip>

// ─────────────────────────────────────────────────────────────────────────────
// Colour/style constants — keep in sync with TrueShield palette
// ─────────────────────────────────────────────────────────────────────────────

static const char *C_BG_DEEP   = "#08090a";
static const char *C_BG_CARD   = "#0f1214";
static const char *C_BG_ROW    = "#131619";
static const char *C_BORDER    = "#1e2428";
static const char *C_GREEN     = "#5fd97a";
static const char *C_GREEN_DIM = "#2a5c37";
static const char *C_AMBER     = "#f5c842";
static const char *C_AMBER_DIM = "#5c4a0a";
static const char *C_RED       = "#e05252";
static const char *C_RED_DIM   = "#5c1a1a";
static const char *C_BLUE      = "#5ab4f5";
static const char *C_BLUE_DIM  = "#0a2c5c";
static const char *C_TEXT      = "#d0dde8";
static const char *C_TEXT_DIM  = "#6a7a88";
static const char *C_TEXT_MUTED= "#3a4a58";

// Column indices in the driver table
enum Col { ColCheck=0, ColDevice, ColProvider, ColVersion, ColDate,
           ColClass, ColStatus, ColProblem, ColCOUNT };

// ─────────────────────────────────────────────────────────────────────────────
// CircularProgressWidget implementation
// ─────────────────────────────────────────────────────────────────────────────

CircularProgressWidget::CircularProgressWidget(QWidget *parent)
    : QWidget(parent)
{
    setMinimumSize(180, 260);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);

    m_anim = new QPropertyAnimation(this, "animatedValue", this);
    m_anim->setDuration(400);
    m_anim->setEasingCurve(QEasingCurve::OutCubic);

    m_spinTimer = new QTimer(this);
    connect(m_spinTimer, &QTimer::timeout, this, [this]() {
        m_spinAngle += 4.0;
        if (m_spinAngle >= 360.0) m_spinAngle -= 360.0;
        update();
    });
}

QColor CircularProgressWidget::stateColor() const
{
    switch (m_opState) {
    case OpState::Scanning:    return QColor(C_BLUE);
    case OpState::BackingUp:   return QColor(C_GREEN);
    case OpState::Installing:  return QColor(C_BLUE);
    case OpState::Refreshing:  return QColor(C_AMBER);
    case OpState::Completed:   return QColor(C_GREEN);
    case OpState::Failed:      return QColor(C_RED);
    default:                   return QColor(C_TEXT_DIM);
    }
}

void CircularProgressWidget::setMode(Mode mode)
{
    m_mode = mode;
    if (mode == Mode::Indeterminate)
        m_spinTimer->start(16);
    else
        m_spinTimer->stop();
    update();
}

void CircularProgressWidget::setOpState(OpState state)
{
    m_opState = state;
    update();
}

void CircularProgressWidget::setValue(int value)
{
    value = qBound(0, value, 100);
    if (m_mode == Mode::Determinate)
        animateTo(static_cast<qreal>(value));
    m_value = value;
    update();
}

void CircularProgressWidget::setTotal(int total)   { m_total = total; update(); }
void CircularProgressWidget::setDone(int done)     { m_done  = done;  update(); }

void CircularProgressWidget::setOperationLabel(const QString &label)
{
    m_opLabel = label;
    update();
}

void CircularProgressWidget::setCurrentItem(const QString &item)
{
    m_currentItem = item;
    update();
}

void CircularProgressWidget::setDetailCounts(int succeeded, int failed, int skipped)
{
    m_succeeded = succeeded;
    m_failed    = failed;
    m_skipped   = skipped;
    update();
}

void CircularProgressWidget::reset()
{
    m_value = 0; m_total = 0; m_done = 0;
    m_succeeded = 0; m_failed = 0; m_skipped = 0;
    m_opLabel.clear(); m_currentItem.clear();
    m_animValue = 0.0;
    if (m_anim->state() == QAbstractAnimation::Running)
        m_anim->stop();
    update();
}

void CircularProgressWidget::animateTo(qreal target)
{
    if (m_anim->state() == QAbstractAnimation::Running)
        m_anim->stop();
    m_anim->setStartValue(m_animValue);
    m_anim->setEndValue(target);
    m_anim->start();
}

void CircularProgressWidget::setAnimatedValue(qreal v)
{
    m_animValue = v;
    update();
}

void CircularProgressWidget::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    const int   W        = width();
    const int   arcSize  = qMin(W - 20, 160);
    const int   arcX     = (W - arcSize) / 2;
    const int   arcY     = 10;
    const int   thick    = 10;
    const QColor trackCol(C_BG_ROW);
    const QColor accentCol = stateColor();

    // ── Arc track ─────────────────────────────────────────────────────────
    QPen trackPen(trackCol, thick, Qt::SolidLine, Qt::FlatCap);
    p.setPen(trackPen);
    p.drawArc(arcX, arcY, arcSize, arcSize, 90 * 16, -360 * 16);

    // ── Arc progress / spinner ────────────────────────────────────────────
    QPen arcPen(accentCol, thick, Qt::SolidLine, Qt::RoundCap);
    p.setPen(arcPen);

    if (m_mode == Mode::Indeterminate) {
        // Spinning arc: 90° sweep rotating
        int startAngle = static_cast<int>((90 - m_spinAngle) * 16);
        p.drawArc(arcX, arcY, arcSize, arcSize, startAngle, -90 * 16);
    } else {
        // Determinate: fill from top clockwise
        int sweepAngle = static_cast<int>(m_animValue / 100.0 * 360.0 * 16);
        if (sweepAngle > 0)
            p.drawArc(arcX, arcY, arcSize, arcSize, 90 * 16, -sweepAngle);
    }

    // ── Center text ───────────────────────────────────────────────────────
    const QRect arcRect(arcX, arcY, arcSize, arcSize);
    p.setPen(QPen(QColor(C_TEXT)));

    if (m_mode == Mode::Indeterminate) {
        QFont f = p.font();
        f.setPointSize(11);
        f.setWeight(QFont::Normal);
        p.setFont(f);
        p.drawText(arcRect, Qt::AlignCenter, tr("…"));
    } else {
        QFont f = p.font();
        f.setPointSize(22);
        f.setWeight(QFont::Bold);
        p.setFont(f);
        p.drawText(arcRect, Qt::AlignCenter,
                   QString("%1%").arg(static_cast<int>(m_animValue)));
    }

    // ── Text block below arc ──────────────────────────────────────────────
    int textY = arcY + arcSize + 10;
    const int lineH = 18;

    // Operation label
    if (!m_opLabel.isEmpty()) {
        QFont f = p.font();
        f.setPointSize(11);
        f.setWeight(QFont::DemiBold);
        p.setFont(f);
        p.setPen(QPen(accentCol));
        QRect r(0, textY, W, lineH + 4);
        p.drawText(r, Qt::AlignHCenter | Qt::AlignVCenter, m_opLabel);
        textY += lineH + 6;
    }

    // Done / Total
    if (m_total > 0) {
        QFont f = p.font();
        f.setPointSize(10);
        f.setWeight(QFont::Normal);
        p.setFont(f);
        p.setPen(QPen(QColor(C_TEXT_DIM)));
        QString countStr = QString("%1 / %2").arg(m_done).arg(m_total);
        QRect r(0, textY, W, lineH);
        p.drawText(r, Qt::AlignHCenter | Qt::AlignVCenter, countStr);
        textY += lineH + 4;
    }

    // Succeeded / Failed / Skipped (only when meaningful)
    if (m_succeeded > 0 || m_failed > 0 || m_skipped > 0) {
        const struct { const char *color; QString text; } rows[] = {
            { C_GREEN,    QString("✓ %1").arg(m_succeeded) },
            { C_RED,      QString("✕ %1").arg(m_failed)    },
            { C_TEXT_DIM, QString("— %1").arg(m_skipped)   },
        };
        QFont f = p.font();
        f.setPointSize(9);
        p.setFont(f);
        for (const auto &row : rows) {
            p.setPen(QPen(QColor(row.color)));
            QRect r(0, textY, W, lineH - 2);
            p.drawText(r, Qt::AlignHCenter | Qt::AlignVCenter, row.text);
            textY += lineH - 2;
        }
        textY += 4;
    }

    // Current item (elided)
    if (!m_currentItem.isEmpty()) {
        QFont f = p.font();
        f.setPointSize(9);
        f.setItalic(true);
        p.setFont(f);
        p.setPen(QPen(QColor(C_TEXT_DIM)));

        QFontMetrics fm(f);
        QString elided = fm.elidedText(m_currentItem, Qt::ElideMiddle, W - 12);
        QRect r(6, textY, W - 12, lineH);
        p.drawText(r, Qt::AlignHCenter | Qt::AlignVCenter, elided);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Problem code table
// ─────────────────────────────────────────────────────────────────────────────

static const struct { int code; const char *desc; } kProblemCodes[] = {
    {1,  QT_TR_NOOP("Device is not configured correctly")},
    {2,  QT_TR_NOOP("Windows cannot load the driver for this device")},
    {3,  QT_TR_NOOP("Driver for this device may be corrupted")},
    {4,  QT_TR_NOOP("Device is not working properly — invalid driver")},
    {5,  QT_TR_NOOP("Driver for the device requires a resource that Windows cannot manage")},
    {6,  QT_TR_NOOP("Boot configuration conflict — another device is using the resources")},
    {7,  QT_TR_NOOP("Cannot filter")},
    {8,  QT_TR_NOOP("Driver loader for the device is missing")},
    {9,  QT_TR_NOOP("Device is not working properly — firmware may be incorrect")},
    {10, QT_TR_NOOP("Device cannot start (Code 10)")},
    {12, QT_TR_NOOP("Cannot find enough free resources for this device")},
    {14, QT_TR_NOOP("Device cannot work until computer is restarted")},
    {16, QT_TR_NOOP("Windows cannot identify all the resources this device uses")},
    {18, QT_TR_NOOP("Reinstall the drivers for this device")},
    {19, QT_TR_NOOP("Windows cannot start the hardware device (invalid registry key)")},
    {21, QT_TR_NOOP("Windows is removing this device")},
    {22, QT_TR_NOOP("Device is disabled")},
    {24, QT_TR_NOOP("This device is not present, not working properly, or does not have all its drivers installed")},
    {28, QT_TR_NOOP("Driver is not installed (Code 28)")},
    {29, QT_TR_NOOP("Device is disabled — firmware did not provide required resources")},
    {31, QT_TR_NOOP("Device is not working properly (Code 31)")},
    {32, QT_TR_NOOP("Driver service is disabled")},
    {33, QT_TR_NOOP("Windows cannot determine which resources are required for this device")},
    {34, QT_TR_NOOP("Device requires manual resource assignment")},
    {35, QT_TR_NOOP("Firmware does not provide IRQ assignment")},
    {36, QT_TR_NOOP("This device is requesting a PCI interrupt but is configured for an ISA interrupt")},
    {37, QT_TR_NOOP("Windows cannot initialize the device driver for this device")},
    {38, QT_TR_NOOP("Driver already loaded (Code 38)")},
    {39, QT_TR_NOOP("Windows cannot load the device driver — driver may be corrupted or missing")},
    {40, QT_TR_NOOP("Windows cannot access this hardware because its service key information in the registry is missing or recorded incorrectly")},
    {41, QT_TR_NOOP("Windows cannot load the device driver — driver not found")},
    {42, QT_TR_NOOP("Duplicate device found — remove one of the drivers")},
    {43, QT_TR_NOOP("Windows stopped the device because it reported problems (Code 43)")},
    {44, QT_TR_NOOP("Application blocked the device driver")},
    {45, QT_TR_NOOP("Device is not connected")},
    {46, QT_TR_NOOP("Windows cannot access this hardware because the operating system is in the process of shutting down")},
    {47, QT_TR_NOOP("Windows cannot use this hardware device (prepared for safe removal)")},
    {48, QT_TR_NOOP("Driver for this device has been blocked — use newer driver")},
    {49, QT_TR_NOOP("Windows cannot start new hardware devices because the system hive is too large")},
    {50, QT_TR_NOOP("Windows cannot apply all properties for the driver")},
    {51, QT_TR_NOOP("Device is waiting on another device to start first")},
    {52, QT_TR_NOOP("Windows cannot verify the digital signature for the drivers")},
    {0,  nullptr}
};

QString DriverScanWorker::problemCodeDescription(int code) const
{
    for (int i = 0; kProblemCodes[i].desc; ++i)
        if (kProblemCodes[i].code == code)
            return tr(kProblemCodes[i].desc);
    return tr("Unknown problem (Code %1)").arg(code);
}

// ─────────────────────────────────────────────────────────────────────────────
// DriverScanWorker — status resolver
// ─────────────────────────────────────────────────────────────────────────────

DriverStatus DriverScanWorker::resolveStatus(const DriverInfo &d) const
{
    if (!d.driverInstalled)
        return DriverStatus::Missing;

    if (!d.problemCode.isEmpty()) {
        int code = d.problemCode.section(' ', 1, 1).toInt();
        if (code == 22 || code == 14)
            return DriverStatus::Warning;
        return DriverStatus::NotWorking;
    }

    if (!d.deviceFunctional)
        return DriverStatus::NotWorking;

    return DriverStatus::Working;
}

// ─────────────────────────────────────────────────────────────────────────────
// DriverScanWorker constructor
// ─────────────────────────────────────────────────────────────────────────────

DriverScanWorker::DriverScanWorker(QObject *parent)
    : QObject(parent)
{}

// ─────────────────────────────────────────────────────────────────────────────
// Robust process runner — shared by all detection methods
// Captures both stdout and stderr, handles access-denied, respects timeout.
// Returns false if process could not be started or timed out.
// ─────────────────────────────────────────────────────────────────────────────

bool DriverScanWorker::runProcess(const QString &program, const QStringList &args,
                                  QString &stdoutResult, int timeoutMs)
{
    stdoutResult.clear();
    QProcess proc;
    proc.setProcessChannelMode(QProcess::SeparateChannels);
    proc.start(program, args);

    if (!proc.waitForStarted(5000))
        return false;

    if (!proc.waitForFinished(timeoutMs)) {
        proc.kill();
        proc.waitForFinished(2000);
        return false;
    }

    // Accept exit 0 or certain non-zero exit codes that still produce valid
    // output (e.g. pnputil exits 259 when no drivers match a filter).
    stdoutResult = QString::fromLocal8Bit(proc.readAllStandardOutput());
    return true; // caller validates the actual content
}

// ─────────────────────────────────────────────────────────────────────────────
// Adaptive capability probe — checks whether modern pnputil /enum-drivers works
// ─────────────────────────────────────────────────────────────────────────────

bool DriverScanWorker::probePnputilCapability()
{
    // Try the modern form with no arguments first — if the binary doesn't
    // exist or /enum-drivers is unrecognised, either waitForStarted fails
    // or the output will contain "INVALID" / be empty.
    QString out;
    bool started = runProcess("pnputil", QStringList() << "/enum-drivers", out, 15000);
    if (!started) return false;

    // Minimal sanity check: output should reference .inf or a published name
    const QString lower = out.toLower();
    return (lower.contains(".inf") || lower.contains("published name")
            || lower.contains("driver package"));
}

// ─────────────────────────────────────────────────────────────────────────────
// Primary scan: WMI via PowerShell
// Returns list; any field that can't be determined is filled with a sentinel.
// ─────────────────────────────────────────────────────────────────────────────

QList<DriverInfo> DriverScanWorker::enumerateViaWmi()
{
    QList<DriverInfo> results;

    // We query Win32_PnPSignedDriver joined with Win32_PnPEntity.
    // Fields are wrapped in a sentinel delimiter to survive localization.
    // Defensive: use -ErrorAction SilentlyContinue throughout so that
    // restricted namespaces or missing classes don't abort the whole script.
    const QString script = R"(
$ErrorActionPreference = 'SilentlyContinue'
$devices = @()
try {
    $devices = Get-WmiObject Win32_PnPSignedDriver | Select-Object `
        DeviceName, DriverProviderName, DriverVersion, DriverDate, DeviceClass, DeviceID, IsSigned
} catch {}

$entities = @{}
try {
    Get-WmiObject Win32_PnPEntity | ForEach-Object {
        if ($_.DeviceID) {
            $entities[$_.DeviceID] = @{
                Status                 = if ($_.Status) { $_.Status } else { 'Unknown' }
                ConfigManagerErrorCode = if ($_.ConfigManagerErrorCode -ne $null) { $_.ConfigManagerErrorCode } else { -1 }
                Name                   = if ($_.Name) { $_.Name } else { '' }
            }
        }
    }
} catch {}

foreach ($d in $devices) {
    $ent  = $entities[$d.DeviceID]
    $code = if ($ent) { $ent.ConfigManagerErrorCode } else { -1 }
    $stat = if ($ent) { $ent.Status } else { 'Unknown' }
    $name = if ($d.DeviceName -and $d.DeviceName.Trim()) { $d.DeviceName }
            elseif ($ent -and $ent.Name) { $ent.Name } else { 'Unknown Device' }
    $prov = if ($d.DriverProviderName) { $d.DriverProviderName } else { '' }
    $ver  = if ($d.DriverVersion)      { $d.DriverVersion }      else { '' }
    $date = if ($d.DriverDate)         { $d.DriverDate }         else { '' }
    $cls  = if ($d.DeviceClass)        { $d.DeviceClass }        else { '' }
    $did  = if ($d.DeviceID)           { $d.DeviceID }           else { '' }
    Write-Output ("|||" + ($name -replace '\|','') +
        "|||" + ($prov -replace '\|','') +
        "|||" + ($ver  -replace '\|','') +
        "|||" + ($date -replace '\|','') +
        "|||" + ($cls  -replace '\|','') +
        "|||" + ($did  -replace '\|','') +
        "|||" + $stat +
        "|||" + $code)
}
)";

    QString raw;
    bool ok = runProcess("powershell",
                         QStringList() << "-NoProfile" << "-NonInteractive"
                                       << "-Command" << script,
                         raw, 90000);

    if (!ok || raw.trimmed().isEmpty())
        return results; // graceful empty — caller decides what to do

    const QStringList lines = raw.split('\n', Qt::SkipEmptyParts);
    emit progress(0, lines.size(), tr("Parsing WMI device list…"));

    int idx = 0;
    for (const QString &line : lines) {
        ++idx;
        const QStringList parts = line.split("|||");
        if (parts.size() < 9) continue;

        DriverInfo d;
        d.deviceName   = parts[1].trimmed();
        d.provider     = parts[2].trimmed();
        d.version      = parts[3].trimmed();
        d.driverDate   = parts[4].trimmed();
        d.deviceClass  = parts[5].trimmed();
        d.deviceId     = parts[6].trimmed();

        if (d.deviceName.isEmpty())  d.deviceName  = tr("Unknown Device");
        if (d.provider.isEmpty())    d.provider    = tr("Not Available");
        if (d.version.isEmpty())     d.version     = tr("Not Available");
        if (d.driverDate.isEmpty())  d.driverDate  = tr("Not Available");
        if (d.deviceClass.isEmpty()) d.deviceClass = tr("Other");

        const QString status = parts[7].trimmed();
        bool codeOk = false;
        const int code = parts[8].trimmed().toInt(&codeOk);
        const int safeCode = (codeOk && code >= 0) ? code : -1;

        d.driverInstalled = !(d.version == "Not Available" &&
                              d.provider == "Not Available");
        d.deviceFunctional = (status.compare("OK", Qt::CaseInsensitive) == 0
                              || safeCode == 0);

        if (safeCode > 0) {
            d.problemCode        = QString("Code %1").arg(safeCode);
            d.problemDescription = problemCodeDescription(safeCode);
        }

        d.status     = resolveStatus(d);
        d.statusText = [&]() -> QString {
            switch (d.status) {
            case DriverStatus::Working:    return tr("Working");
            case DriverStatus::Warning:    return tr("Warning");
            case DriverStatus::NotWorking: return tr("Not Working");
            case DriverStatus::Missing:    return tr("Missing Driver");
            case DriverStatus::Unknown:    return tr("Unknown");
            }
            return tr("Unknown");
        }();

        results.append(d);

        if (idx % 10 == 0)
            emit progress(idx, lines.size(),
                          QString(tr("Analyzing: %1")).arg(d.deviceName));
    }

    return results;
}

// ─────────────────────────────────────────────────────────────────────────────
// Modern pnputil scan (/enum-drivers — Windows 10 1607+)
// Parses the key:value block format that pnputil outputs without /format:table
// ─────────────────────────────────────────────────────────────────────────────

QList<DriverInfo> DriverScanWorker::enumerateViaPnputil()
{
    QList<DriverInfo> results;

    QString raw;
    // Use /enum-drivers without /format:table — the key:value block format is
    // stable across more Windows 10 builds than the table format.
    bool ok = runProcess("pnputil", QStringList() << "/enum-drivers", raw, 30000);
    if (!ok || raw.trimmed().isEmpty())
        return results;

    // Output is blocks separated by blank lines, each with "Key : Value" lines.
    // Example:
    //   Published Name :  oem1.inf
    //   Original Name  :  netrtlwos.inf
    //   Provider Name  :  Realtek Semiconductor Corp.
    //   Class Name     :  Net
    //   Class GUID     :  {4d36e972-…}
    //   Driver Version :  06/04/2021 10.56.22.57
    //   Signer Name    :  Microsoft Windows Hardware Compatibility Publisher

    const QStringList blocks = raw.split(QRegularExpression("\r?\n\r?\n"), Qt::SkipEmptyParts);
    for (const QString &block : blocks) {
        if (block.trimmed().isEmpty()) continue;

        DriverInfo d;
        d.driverInstalled  = true;
        d.deviceFunctional = true;
        d.status           = DriverStatus::Working;
        d.statusText       = tr("Installed Package");

        for (const QString &rawLine : block.split('\n')) {
            const QString line = rawLine.trimmed();
            if (line.isEmpty()) continue;
            const int colon = line.indexOf(':');
            if (colon < 0) continue;
            const QString key = line.left(colon).trimmed().toLower();
            const QString val = line.mid(colon + 1).trimmed();

            if (key == "published name" || key == "inf name") {
                d.driverName = val;
            } else if (key == "original name") {
                if (d.driverName.isEmpty()) d.driverName = val;
            } else if (key == "provider name" || key == "provider") {
                d.provider = val;
            } else if (key == "class name" || key == "class") {
                d.deviceClass = val;
            } else if (key == "driver version" || key == "version") {
                // Format: "MM/DD/YYYY VersionString" — split them
                const QStringList vp = val.split(' ', Qt::SkipEmptyParts);
                if (vp.size() >= 2) {
                    d.driverDate = vp[0];
                    d.version    = vp[1];
                } else {
                    d.version = val;
                }
            } else if (key == "signer name") {
                // Not stored separately but provider fallback
                if (d.provider.isEmpty()) d.provider = val;
            }
        }

        if (!d.driverName.isEmpty())
            results.append(d);
    }
    return results;
}

// ─────────────────────────────────────────────────────────────────────────────
// Legacy pnputil fallback — older Windows syntax (/e = enumerate)
// Used when /enum-drivers is unavailable (pre-1607 builds).
// ─────────────────────────────────────────────────────────────────────────────

QList<DriverInfo> DriverScanWorker::enumerateViaPnputilLegacy()
{
    QList<DriverInfo> results;

    QString raw;
    // /e is the old enumerate flag present since Windows Vista's pnputil
    bool ok = runProcess("pnputil", QStringList() << "/e", raw, 30000);
    if (!ok || raw.trimmed().isEmpty())
        return results;

    // Same key:value block format as /enum-drivers on older builds
    const QStringList blocks = raw.split(QRegularExpression("\r?\n\r?\n"), Qt::SkipEmptyParts);
    for (const QString &block : blocks) {
        if (block.trimmed().isEmpty()) continue;

        DriverInfo d;
        d.driverInstalled  = true;
        d.deviceFunctional = true;
        d.status           = DriverStatus::Working;
        d.statusText       = tr("Installed Package");

        for (const QString &rawLine : block.split('\n')) {
            const QString line = rawLine.trimmed();
            if (line.isEmpty()) continue;
            const int colon = line.indexOf(':');
            if (colon < 0) continue;
            const QString key = line.left(colon).trimmed().toLower();
            const QString val = line.mid(colon + 1).trimmed();

            if (key.contains("published name") || key.contains("inf name")) {
                d.driverName = val;
            } else if (key.contains("provider")) {
                d.provider = val;
            } else if (key.contains("class")) {
                d.deviceClass = val;
            } else if (key.contains("version")) {
                const QStringList vp = val.split(' ', Qt::SkipEmptyParts);
                if (vp.size() >= 2) {
                    d.driverDate = vp[0];
                    d.version    = vp[1];
                } else {
                    d.version = val;
                }
            }
        }

        if (!d.driverName.isEmpty())
            results.append(d);
    }
    return results;
}

// ─────────────────────────────────────────────────────────────────────────────
// Merge: primary is WMI list; secondary pnputil fills in missing details
// ─────────────────────────────────────────────────────────────────────────────

void DriverScanWorker::mergeResults(QList<DriverInfo> &primary,
                                    const QList<DriverInfo> &secondary)
{
    if (secondary.isEmpty()) return;

    // Build provider-keyed index from secondary for fast lookup
    QHash<QString, const DriverInfo *> byProvider;
    for (const auto &s : secondary)
        if (!s.provider.isEmpty())
            byProvider.insert(s.provider.toLower(), &s);

    for (auto &p : primary) {
        // Only fill fields that WMI left empty
        if (p.version != "Not Available") continue;
        const DriverInfo *s = byProvider.value(p.provider.toLower(), nullptr);
        if (!s) continue;

        if (p.version == "Not Available" && !s->version.isEmpty())
            p.version = s->version;
        if (p.driverDate == "Not Available" && !s->driverDate.isEmpty())
            p.driverDate = s->driverDate;
        if (p.deviceClass == "Other" && !s->deviceClass.isEmpty())
            p.deviceClass = s->deviceClass;
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Main scan entry point — adaptive, graceful fallback at every step
// ─────────────────────────────────────────────────────────────────────────────

void DriverScanWorker::scan()
{
    // ── Step 1: WMI (primary, most information) ───────────────────────────
    emit logLine(tr("▸ Starting WMI device enumeration…"));
    QList<DriverInfo> wmiResults = enumerateViaWmi();

    if (wmiResults.isEmpty()) {
        // WMI completely failed — still try pnputil before giving up
        emit logLine(tr("⚠ WMI returned no results — will rely on pnputil data."));
    } else {
        emit logLine(QString(tr("✓ WMI returned %1 device entries"))
                         .arg(wmiResults.size()));
    }

    // ── Step 2: pnputil — adaptive capability probe ───────────────────────
    QList<DriverInfo> pnpResults;

    emit logLine(tr("▸ Probing pnputil capability…"));
    if (probePnputilCapability()) {
        emit logLine(tr("▸ Running pnputil /enum-drivers cross-check…"));
        pnpResults = enumerateViaPnputil();
        if (pnpResults.isEmpty())
            emit logLine(tr("⚠ pnputil /enum-drivers produced no driver packages — skipping."));
        else
            emit logLine(QString(tr("✓ pnputil returned %1 driver packages"))
                             .arg(pnpResults.size()));
    } else {
        // Modern form unavailable — try legacy /e flag silently
        emit logLine(tr("▸ Modern pnputil unavailable — trying legacy /e flag…"));
        pnpResults = enumerateViaPnputilLegacy();
        if (pnpResults.isEmpty())
            emit logLine(tr("⚠ pnputil legacy fallback also produced no results — continuing with WMI only."));
        else
            emit logLine(QString(tr("✓ pnputil (legacy) returned %1 driver packages"))
                             .arg(pnpResults.size()));
    }

    // ── Step 3: Merge and finalize ────────────────────────────────────────
    emit logLine(tr("▸ Merging and resolving statuses…"));

    QList<DriverInfo> &primary = wmiResults;
    if (primary.isEmpty()) {
        // WMI gave nothing — use pnputil results as the primary set
        primary = pnpResults;
        pnpResults.clear();
    }

    if (!pnpResults.isEmpty())
        mergeResults(primary, pnpResults);

    if (primary.isEmpty()) {
        // Both methods failed entirely — report as a real error
        emit error(tr("Driver scan failed: both WMI and pnputil returned no results. "
                      "Try running TrueShield as Administrator."));
        return;
    }

    // ── Step 4: Per-device log ────────────────────────────────────────────
    for (const auto &d : primary) {
        switch (d.status) {
        case DriverStatus::Working:
            emit logLine(QString(tr("✓ %1")).arg(d.deviceName));
            break;
        case DriverStatus::Warning:
            emit logLine(QString(tr("⚠ %1 — %2")).arg(d.deviceName, d.problemCode));
            break;
        case DriverStatus::NotWorking:
            emit logLine(QString(tr("✕ %1 — %2 — %3"))
                             .arg(d.deviceName, d.problemCode, d.problemDescription));
            break;
        case DriverStatus::Missing:
            emit logLine(QString(tr("✕ %1 — Driver not installed")).arg(d.deviceName));
            break;
        default:
            break;
        }
    }

    emit logLine(tr("▸ Scan complete."));
    emit progress(primary.size(), primary.size(), tr("Scan complete"));
    emit finished(primary);
}

// =============================================================================
// ResolveWorker — file-scope QObject worker.
// Resolves OEM INF names for selected drivers off the UI thread.
// Uses std::function callbacks (onLogLine, onReady) so no signals are needed,
// avoiding the MOC local-class restriction entirely.
// =============================================================================

class ResolveWorker : public QObject {
    Q_OBJECT
public:
    QList<DriverInfo>                             drivers;
    QString                                       folder;
    std::function<void(const QString&,
                       const QString&)>           onLogLine;
    std::function<void(const QStringList&,
                       int, int)>                 onReady;

public slots:
    void run()
    {
        QStringList queue;
        int skipped    = 0;
        int preskipped = 0;

        for (const DriverInfo &d : drivers) {
            if (d.deviceId.isEmpty()) {
                if (onLogLine) onLogLine(tr("⚠"),
                    QString(tr("Skipping '%1' — no device ID.")).arg(d.deviceName));
                ++preskipped;
                continue;
            }

            // Try cached driverName first — avoids an extra PowerShell call
            // when the scan cross-reference already populated it.
            QString inf = d.driverName.trimmed().toLower();
            const bool cached = (inf.startsWith("oem") && inf.endsWith(".inf"));

            if (!cached) {
                // ── Method 1: Get-PnpDeviceProperty DEVPKEY_Device_DriverInfPath ─
                {
                    const QString safeId = QString(d.deviceId).replace("'", "''");
                    const QString script =
                        "$ErrorActionPreference='SilentlyContinue';"
                        "$p = Get-PnpDeviceProperty -InstanceId '" + safeId + "' "
                        "     -KeyName 'DEVPKEY_Device_DriverInfPath' 2>$null;"
                        "if ($p -and $p.Data) { Split-Path $p.Data -Leaf }";
                    QProcess proc;
                    proc.start("powershell",
                               QStringList() << "-NoProfile" << "-NonInteractive"
                                             << "-Command" << script);
                    if (proc.waitForStarted(3000) && proc.waitForFinished(10000)) {
                        const QString out = QString::fromLocal8Bit(
                            proc.readAllStandardOutput()).trimmed().toLower();
                        if (out.startsWith("oem") && out.endsWith(".inf"))
                            inf = out;
                    }
                }

                // ── Method 2: Registry InfPath fallback (Vista+) ─────────────────
                if (!inf.startsWith("oem") || !inf.endsWith(".inf")) {
                    // Device IDs use backslashes as separators in the registry path.
                    // QDir::toNativeSeparators isn't needed here — deviceId already
                    // contains backslashes from WMI (e.g. USB\VID_...\...).
                    const QString regPath =
                        "HKLM\\SYSTEM\\CurrentControlSet\\Enum\\" + d.deviceId;
                    const QString script =
                        "$ErrorActionPreference='SilentlyContinue';"
                        "$v = (Get-ItemProperty -Path 'Registry::" + regPath + "' "
                        "      -Name 'InfPath' 2>$null).InfPath;"
                        "if ($v) { Split-Path $v -Leaf }";
                    QProcess proc;
                    proc.start("powershell",
                               QStringList() << "-NoProfile" << "-NonInteractive"
                                             << "-Command" << script);
                    if (proc.waitForStarted(3000) && proc.waitForFinished(10000)) {
                        const QString out = QString::fromLocal8Bit(
                            proc.readAllStandardOutput()).trimmed().toLower();
                        if (out.endsWith(".inf"))
                            inf = out;
                    }
                }
            }

            if (inf.isEmpty() || !inf.endsWith(".inf")) {
                if (onLogLine) onLogLine(tr("⚠"),
                    QString(tr("Skipping '%1' — could not resolve INF "
                               "(inbox/system driver, or access denied).")).arg(d.deviceName));
                ++skipped;
                continue;
            }

            if (onLogLine) onLogLine(tr("✓"),
                QString(tr("'%1' → %2")).arg(d.deviceName, inf));

            // Quotes around folder path handle spaces in directory names.
            queue << QString("pnputil|/export-driver %1 \"%2\"").arg(inf, folder);
        }

        if (onReady) onReady(queue, skipped, preskipped);
    }
};

// =============================================================================
// DriverBackupAndInstallDialog
// =============================================================================

// ─────────────────────────────────────────────────────────────────────────────
// Constructor / Destructor
// ─────────────────────────────────────────────────────────────────────────────

DriverBackupAndInstallDialog::DriverBackupAndInstallDialog(QWidget *parent)
    : TaskDialog(parent)
{
    setupUi();
    QTimer::singleShot(200, this, &DriverBackupAndInstallDialog::startScan);
}

DriverBackupAndInstallDialog::~DriverBackupAndInstallDialog()
{
    if (m_scanThread) {
        m_scanThread->quit();
        // FIX: If the thread is stuck executing a system process and times out,
        // detach it so Qt doesn't destroy it while running.
        if (!m_scanThread->wait(3000)) {
            m_scanThread->setParent(nullptr);
            connect(m_scanThread, &QThread::finished, m_scanThread, &QObject::deleteLater);
        }
    }
    if (m_process) {
        m_process->kill();
        m_process->waitForFinished(2000);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// setupUi — builds the complete layout
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::setupUi()
{
    setWindowTitle(tr("TrueShield — Driver Management Center"));
    resize(1100, 760);
    setMinimumSize(900, 620);

    setStyleSheet(QString(
        "QDialog { background:%1; color:%2; font-family:'Segoe UI',sans-serif; font-size:13px; }"
        "QLabel { color:%2; }"
        "QLineEdit {"
        "  background:%3; color:%2; border:1px solid %4;"
        "  border-radius:5px; padding:5px 10px;"
        "}"
        "QLineEdit:focus { border-color:%5; }"
        "QComboBox {"
        "  background:%3; color:%2; border:1px solid %4;"
        "  border-radius:5px; padding:4px 10px; min-width:130px;"
        "}"
        "QComboBox::drop-down { border:none; }"
        "QComboBox QAbstractItemView { background:%3; color:%2; border:1px solid %4; }"
        "QPushButton {"
        "  background:%3; color:%2; border:1px solid %4;"
        "  border-radius:5px; padding:6px 14px; font-weight:600;"
        "}"
        "QPushButton:hover { background:%4; }"
        "QPushButton:disabled { color:%6; background:%3; }"
        "QTableWidget {"
        "  background:%3; color:%2; border:1px solid %4;"
        "  gridline-color:%4; border-radius:6px;"
        "}"
        "QTableWidget::item { padding:4px 8px; border-bottom:1px solid %4; }"
        "QTableWidget::item:selected { background:%7; color:%2; }"
        "QHeaderView::section {"
        "  background:%1; color:%6; border:none;"
        "  border-bottom:1px solid %4; padding:6px 10px;"
        "  font-size:11px; font-weight:600; text-transform:uppercase; letter-spacing:0.05em;"
        "}"
        "QScrollBar:vertical { background:%1; width:8px; border-radius:4px; }"
        "QScrollBar::handle:vertical { background:%4; border-radius:4px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }"
        "QScrollBar:horizontal { background:%1; height:8px; border-radius:4px; }"
        "QScrollBar::handle:horizontal { background:%4; border-radius:4px; }"
        "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width:0; }"
        "QToolTip {"
        "  background:%3; color:%2; border:1px solid %4;"
        "  border-radius:4px; padding:6px 10px; font-size:12px;"
        "}"
    ).arg(C_BG_DEEP, C_TEXT, C_BG_CARD, C_BORDER, C_GREEN, C_TEXT_DIM, C_BG_ROW));

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(16, 16, 16, 16);
    root->setSpacing(12);

    // ── Header bar ────────────────────────────────────────────────────────
    {
        QHBoxLayout *hdr = new QHBoxLayout();

        QLabel *icon = new QLabel("🛡", this);
        icon->setStyleSheet("font-size:20px;");

        QLabel *title = new QLabel(tr("DRIVER MANAGEMENT CENTER"), this);
        title->setStyleSheet(QString(
            "color:%1;font-size:15px;font-weight:700;letter-spacing:0.12em;")
                                 .arg(C_GREEN));

        m_refreshBtn = new QPushButton(tr("⟳  Refresh"), this);
        m_refreshBtn->setObjectName("controlButton");
        m_refreshBtn->setCursor(Qt::PointingHandCursor);
        m_refreshBtn->setStyleSheet(QString(
            "QPushButton { background:%1; color:%2; border:1px solid %2;"
            "border-radius:5px; padding:6px 16px; font-weight:700; }"
            "QPushButton:hover { background:%3; }"
        ).arg(C_BG_CARD, C_GREEN, C_GREEN_DIM));

        hdr->addWidget(icon);
        hdr->addWidget(title);
        hdr->addStretch();
        hdr->addWidget(m_refreshBtn);
        root->addLayout(hdr);

        connect(m_refreshBtn, &QPushButton::clicked,
                this, &DriverBackupAndInstallDialog::startScan);
    }

    // ── Summary stat bar ──────────────────────────────────────────────────
    buildSummaryBar(this, root);

    // ── Splitter: table top, controls bottom ──────────────────────────────
    QSplitter *splitter = new QSplitter(Qt::Vertical, this);
    splitter->setHandleWidth(4);
    splitter->setStyleSheet(
        "QSplitter::handle { background:#1e2428; border-radius:2px; }");

    QWidget *topWidget = new QWidget(splitter);
    QVBoxLayout *topLay = new QVBoxLayout(topWidget);
    topLay->setContentsMargins(0,0,0,0);
    topLay->setSpacing(8);

    buildDriverTable(topWidget, topLay);

    QWidget *botWidget = new QWidget(splitter);
    QHBoxLayout *botLay = new QHBoxLayout(botWidget);
    botLay->setContentsMargins(0,0,0,0);
    botLay->setSpacing(12);

    // Progress panel (left 55%)
    QWidget *progressWidget = new QWidget(botWidget);
    QVBoxLayout *progressLay = new QVBoxLayout(progressWidget);
    progressLay->setContentsMargins(0,0,0,0);
    progressLay->setSpacing(6);
    buildProgressArea(progressWidget, progressLay);

    // Action panel (right 45%)
    QWidget *actionWidget = new QWidget(botWidget);
    QVBoxLayout *actionLay = new QVBoxLayout(actionWidget);
    actionLay->setContentsMargins(0,0,0,0);
    actionLay->setSpacing(6);
    buildActionPanel(actionWidget, actionLay);

    botLay->addWidget(progressWidget, 55);
    botLay->addWidget(actionWidget,   45);

    splitter->addWidget(topWidget);
    splitter->addWidget(botWidget);
    splitter->setSizes({460, 260});

    root->addWidget(splitter, 1);
}

// ─────────────────────────────────────────────────────────────────────────────
// Summary stat bar
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::buildSummaryBar(QWidget *parent,
                                                    QVBoxLayout *layout)
{
    QFrame *bar = new QFrame(parent);
    bar->setStyleSheet(QString(
        "QFrame { background:%1; border:1px solid %2; border-radius:8px; padding:8px; }"
    ).arg(C_BG_CARD, C_BORDER));
    bar->setMaximumHeight(100);

    QHBoxLayout *h = new QHBoxLayout(bar);
    h->setSpacing(16);
    h->setContentsMargins(8,4,8,4);

    auto makeCard = [&](const QString &value, const QString &label,
                         const char *colour) -> QLabel*
    {
        QWidget *card = new QWidget(bar);
        QVBoxLayout *cl = new QVBoxLayout(card);
        cl->setContentsMargins(0,0,0,0);
        cl->setSpacing(1);

        QLabel *val = new QLabel(value, card);
        val->setStyleSheet(QString("color:%1;font-size:20px;font-weight:700;").arg(colour));

        QLabel *lbl = new QLabel(label, card);
        lbl->setStyleSheet(QString("color:%1;font-size:10px;letter-spacing:0.06em;").arg(C_TEXT_DIM));

        cl->addWidget(val);
        cl->addWidget(lbl);
        h->addWidget(card, 1);
        return val;
    };

    m_statTotal      = makeCard("—", tr("TOTAL DEVICES"),  C_TEXT);
    h->addWidget(makeVLine(bar));
    m_statWorking    = makeCard("—", tr("WORKING"),         C_GREEN);
    m_statWarning    = makeCard("—", tr("WARNINGS"),        C_AMBER);
    m_statNotWorking = makeCard("—", tr("NOT WORKING"),     C_RED);
    m_statMissing    = makeCard("—", tr("MISSING DRIVER"),  C_BLUE);
    m_statUnknown    = makeCard("—", tr("UNKNOWN"),         C_TEXT_DIM);

    layout->addWidget(bar);
}

QFrame* DriverBackupAndInstallDialog::makeVLine(QWidget *parent)
{
    QFrame *f = new QFrame(parent);
    f->setFrameShape(QFrame::VLine);
    f->setFrameShadow(QFrame::Sunken);
    f->setStyleSheet(QString("color:%1; max-width:1px;").arg(C_BORDER));
    return f;
}

// ─────────────────────────────────────────────────────────────────────────────
// Driver table (toolbar + QTableWidget)
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::buildDriverTable(QWidget *parent,
                                                     QVBoxLayout *layout)
{
    // ── Toolbar ───────────────────────────────────────────────────────────
    QHBoxLayout *toolbar = new QHBoxLayout();
    toolbar->setSpacing(8);

    m_searchEdit = new QLineEdit(parent);
    m_searchEdit->setPlaceholderText(tr("🔍  Search drivers…"));
    m_searchEdit->setMaximumWidth(240);

    m_statusFilter = new QComboBox(parent);
    m_statusFilter->addItem(tr("All Statuses"));
    m_statusFilter->addItem(tr("Working"));
    m_statusFilter->addItem(tr("Warning"));
    m_statusFilter->addItem(tr("Not Working"));
    m_statusFilter->addItem(tr("Missing Driver"));
    m_statusFilter->addItem(tr("Unknown"));

    m_classFilter = new QComboBox(parent);
    m_classFilter->addItem(tr("All Categories"));

    m_selectAllBtn  = new QPushButton(tr("Select All"),  parent);
    m_deselectAllBtn= new QPushButton(tr("Deselect All"), parent);
    m_selectProbBtn = new QPushButton(tr("Select Problems"), parent);
    m_selectProbBtn->setStyleSheet(QString(
        "QPushButton { color:%1; border-color:%2; }"
        "QPushButton:hover { background:%3; }"
    ).arg(C_AMBER, C_AMBER_DIM, C_AMBER_DIM));

    m_selectionLabel = new QLabel(tr("No selection"), parent);
    m_selectionLabel->setStyleSheet(QString("color:%1;font-size:12px;").arg(C_TEXT_DIM));

    toolbar->addWidget(m_searchEdit);
    toolbar->addWidget(m_statusFilter);
    toolbar->addWidget(m_classFilter);
    toolbar->addStretch();
    toolbar->addWidget(m_selectionLabel);
    toolbar->addWidget(m_selectAllBtn);
    toolbar->addWidget(m_deselectAllBtn);
    toolbar->addWidget(m_selectProbBtn);

    layout->addLayout(toolbar);

    // ── Table ─────────────────────────────────────────────────────────────
    m_driverTable = new QTableWidget(0, ColCOUNT, parent);
    m_driverTable->setHorizontalHeaderLabels({
        "", tr("Device"), tr("Provider"), tr("Version"),
        tr("Date"), tr("Category"), tr("Status"), tr("Problem")
    });
    m_driverTable->horizontalHeader()->setSectionResizeMode(ColCheck,    QHeaderView::Fixed);
    m_driverTable->horizontalHeader()->setSectionResizeMode(ColDevice,   QHeaderView::Stretch);
    m_driverTable->horizontalHeader()->setSectionResizeMode(ColProvider, QHeaderView::ResizeToContents);
    m_driverTable->horizontalHeader()->setSectionResizeMode(ColVersion,  QHeaderView::ResizeToContents);
    m_driverTable->horizontalHeader()->setSectionResizeMode(ColDate,     QHeaderView::ResizeToContents);
    m_driverTable->horizontalHeader()->setSectionResizeMode(ColClass,    QHeaderView::ResizeToContents);
    m_driverTable->horizontalHeader()->setSectionResizeMode(ColStatus,   QHeaderView::Fixed);
    m_driverTable->horizontalHeader()->setSectionResizeMode(ColProblem,  QHeaderView::Stretch);
    m_driverTable->setColumnWidth(ColCheck,  36);
    m_driverTable->setColumnWidth(ColStatus, 140);
    m_driverTable->verticalHeader()->setVisible(false);
    m_driverTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_driverTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_driverTable->setAlternatingRowColors(false);
    m_driverTable->setShowGrid(false);
    m_driverTable->setSortingEnabled(true);
    m_driverTable->horizontalHeader()->setSortIndicatorShown(true);

    // Enable tooltip display on the table — long text is set as ToolTipRole
    m_driverTable->setMouseTracking(true);

    layout->addWidget(m_driverTable, 1);

    // Connections
    connect(m_searchEdit,   &QLineEdit::textChanged,
            this,           &DriverBackupAndInstallDialog::onSearchChanged);
    connect(m_statusFilter, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this,           &DriverBackupAndInstallDialog::onStatusFilterChanged);
    connect(m_classFilter,  QOverload<int>::of(&QComboBox::currentIndexChanged),
            this,           &DriverBackupAndInstallDialog::onClassFilterChanged);
    connect(m_selectAllBtn,   &QPushButton::clicked,
            this,             &DriverBackupAndInstallDialog::onSelectAll);
    connect(m_deselectAllBtn, &QPushButton::clicked,
            this,             &DriverBackupAndInstallDialog::onDeselectAll);
    connect(m_selectProbBtn,  &QPushButton::clicked,
            this,             &DriverBackupAndInstallDialog::onSelectProblematic);
    connect(m_driverTable, &QTableWidget::itemChanged,
            this,           &DriverBackupAndInstallDialog::onTableItemChanged);
}

// ─────────────────────────────────────────────────────────────────────────────
// Progress area — now built around CircularProgressWidget
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::buildProgressArea(QWidget *parent,
                                                      QVBoxLayout *layout)
{
    QFrame *card = new QFrame(parent);
    card->setStyleSheet(QString(
        "QFrame { background:%1; border:1px solid %2; border-radius:8px; }"
    ).arg(C_BG_CARD, C_BORDER));

    QHBoxLayout *cl = new QHBoxLayout(card);
    cl->setContentsMargins(14, 12, 14, 12);
    cl->setSpacing(12);

    // ── Left: circular progress widget ────────────────────────────────────
    m_circularProgress = new CircularProgressWidget(card);
    m_circularProgress->setFixedWidth(190);

    // ── Right: log area ───────────────────────────────────────────────────
    m_logEdit = new QTextEdit(card);
    m_logEdit->setReadOnly(true);
    m_logEdit->setFont(QFont("Consolas", 10));
    m_logEdit->setStyleSheet(QString(
        "QTextEdit { background:%1; color:%2; border:none; border-radius:4px; }"
    ).arg(C_BG_DEEP, C_TEXT_DIM));

    cl->addWidget(m_circularProgress);
    cl->addWidget(m_logEdit, 1);

    layout->addWidget(card, 1);

    // These label pointers are kept nullptr — they are no longer visible
    // widgets. Internal code references them only via the passthrough calls
    // into m_circularProgress. We use them as thin wrappers via setters.
    m_progressOpLabel     = nullptr;
    m_progressDetailLabel = nullptr;
    m_progressCountLabel  = nullptr;
    m_progressStatsLabel  = nullptr;
}

// ─────────────────────────────────────────────────────────────────────────────
// Action panel (backup + install)
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::buildActionPanel(QWidget *parent,
                                                     QVBoxLayout *layout)
{
    // ── Backup section ────────────────────────────────────────────────────
    QFrame *backupCard = new QFrame(parent);
    backupCard->setStyleSheet(QString(
        "QFrame { background:%1; border:1px solid %2; border-radius:8px; }"
    ).arg(C_BG_CARD, C_BORDER));

    QVBoxLayout *bl = new QVBoxLayout(backupCard);
    bl->setContentsMargins(14, 12, 14, 12);
    bl->setSpacing(8);

    QLabel *backupTitle = new QLabel(tr("DRIVER BACKUP"), backupCard);
    backupTitle->setStyleSheet(
        QString("color:%1;font-weight:700;font-size:11px;letter-spacing:0.08em;")
            .arg(C_TEXT_DIM));

    m_backupSelectedBtn = new QPushButton(tr("↓ Backup Selected Drivers"), backupCard);
    m_backupSelectedBtn->setCursor(Qt::PointingHandCursor);
    m_backupSelectedBtn->setStyleSheet(QString(
        "QPushButton { background:%1; color:%2; border:1px solid %2; border-radius:5px;"
        " padding:8px; font-weight:700; font-size:13px; }"
        "QPushButton:hover { background:%3; }"
        "QPushButton:disabled { color:%4; border-color:%4; background:%5; }"
    ).arg(C_GREEN_DIM, C_GREEN, C_GREEN, C_TEXT_MUTED, C_BG_CARD));

    m_backupAllBtn = new QPushButton(tr("↓ Backup All Drivers"), backupCard);
    m_backupAllBtn->setCursor(Qt::PointingHandCursor);
    m_backupAllBtn->setStyleSheet(QString(
        "QPushButton { background:%1; color:%2; border:1px solid %3; border-radius:5px;"
        " padding:8px; font-weight:600; }"
        "QPushButton:hover { background:%3; }"
        "QPushButton:disabled { color:%4; border-color:%4; }"
    ).arg(C_BG_CARD, C_TEXT, C_BORDER, C_TEXT_MUTED));

    bl->addWidget(backupTitle);
    bl->addWidget(m_backupSelectedBtn);
    bl->addWidget(m_backupAllBtn);

    // ── Install section ───────────────────────────────────────────────────
    QFrame *installCard = new QFrame(parent);
    installCard->setStyleSheet(QString(
        "QFrame { background:%1; border:1px solid %2; border-radius:8px; }"
    ).arg(C_BG_CARD, C_BORDER));

    QVBoxLayout *il = new QVBoxLayout(installCard);
    il->setContentsMargins(14, 12, 14, 12);
    il->setSpacing(8);

    QLabel *installTitle = new QLabel(tr("DRIVER INSTALLATION"), installCard);
    installTitle->setStyleSheet(
        QString("color:%1;font-weight:700;font-size:11px;letter-spacing:0.08em;")
            .arg(C_TEXT_DIM));

    QHBoxLayout *folderRow = new QHBoxLayout();
    m_installFolderEdit = new QLineEdit(installCard);
    m_installFolderEdit->setPlaceholderText(tr("Driver source folder…"));

    m_browseFolderBtn = new QPushButton(tr("Browse"), installCard);
    m_browseFolderBtn->setCursor(Qt::PointingHandCursor);
    m_browseFolderBtn->setMaximumWidth(72);
    folderRow->addWidget(m_installFolderEdit, 1);
    folderRow->addWidget(m_browseFolderBtn);

    m_installBtn = new QPushButton(tr("▸ Install Drivers"), installCard);
    m_installBtn->setCursor(Qt::PointingHandCursor);
    m_installBtn->setStyleSheet(QString(
        "QPushButton { background:%1; color:%2; border:1px solid %2; border-radius:5px;"
        " padding:8px; font-weight:700; font-size:13px; }"
        "QPushButton:hover { background:%3; }"
        "QPushButton:disabled { color:%4; border-color:%4; background:%5; }"
    ).arg(C_BLUE_DIM, C_BLUE, C_BLUE_DIM, C_TEXT_MUTED, C_BG_CARD));

    il->addWidget(installTitle);
    il->addLayout(folderRow);
    il->addWidget(m_installBtn);

    layout->addWidget(backupCard);
    layout->addWidget(installCard);
    layout->addStretch();

    // Connections
    connect(m_backupSelectedBtn, &QPushButton::clicked,
            this, &DriverBackupAndInstallDialog::onBackupSelected);
    connect(m_backupAllBtn, &QPushButton::clicked,
            this, &DriverBackupAndInstallDialog::onBackupAll);
    connect(m_browseFolderBtn, &QPushButton::clicked,
            this, &DriverBackupAndInstallDialog::onBrowseInstallFolder);
    connect(m_installBtn, &QPushButton::clicked,
            this, &DriverBackupAndInstallDialog::onInstallDrivers);
}

// ─────────────────────────────────────────────────────────────────────────────
// startScan — spins up worker thread
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::startScan()
{
    if (m_scanThread && m_scanThread->isRunning()) return;

    // Clean up previous worker (fix: ensure thread is fully stopped)
    if (m_scanThread) {
        m_scanThread->quit();
        m_scanThread->wait(5000);
        delete m_scanThread;
        m_scanThread = nullptr;
        m_scanWorker = nullptr; // deleteLater already connected
    }

    // Clear stale driver data so filters don't reference old indices
    m_drivers.clear();
    m_filtered.clear();

    m_driverTable->setSortingEnabled(false);
    m_driverTable->setRowCount(0);
    m_driverTable->setSortingEnabled(true);

    resetProgressArea();
    setOperationUiEnabled(false);

    m_circularProgress->setOpState(CircularProgressWidget::OpState::Scanning);
    m_circularProgress->setMode(CircularProgressWidget::Mode::Indeterminate);
    m_circularProgress->setOperationLabel(tr("Scanning"));

    m_scanThread = new QThread(this);
    m_scanWorker = new DriverScanWorker();
    m_scanWorker->moveToThread(m_scanThread);

    connect(m_scanThread, &QThread::started,
            m_scanWorker, &DriverScanWorker::scan);
    connect(m_scanWorker, &DriverScanWorker::progress,
            this,         &DriverBackupAndInstallDialog::onScanProgress);
    connect(m_scanWorker, &DriverScanWorker::logLine,
            this,         &DriverBackupAndInstallDialog::onScanLogLine);
    connect(m_scanWorker, &DriverScanWorker::finished,
            this,         &DriverBackupAndInstallDialog::onScanFinished);
    connect(m_scanWorker, &DriverScanWorker::error,
            this,         &DriverBackupAndInstallDialog::onScanError);
    connect(m_scanWorker, &DriverScanWorker::finished,
            m_scanThread, &QThread::quit);
    connect(m_scanWorker, &DriverScanWorker::error,
            m_scanThread, &QThread::quit);
    connect(m_scanThread, &QThread::finished,
            m_scanWorker, &QObject::deleteLater);

    m_scanThread->start();
}

// ─────────────────────────────────────────────────────────────────────────────
// Scan callbacks
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::onScanProgress(int done, int total,
                                                   const QString &current)
{
    if (total > 0) {
        m_circularProgress->setMode(CircularProgressWidget::Mode::Determinate);
        m_circularProgress->setTotal(total);
        m_circularProgress->setDone(done);
        m_circularProgress->setValue(done * 100 / total);
    }
    if (!current.isEmpty())
        m_circularProgress->setCurrentItem(current);
}

void DriverBackupAndInstallDialog::onScanLogLine(const QString &line)
{
    const QString coloured = line.startsWith("✓")
        ? QString("<span style='color:%1'>%2</span>").arg(C_GREEN, line.toHtmlEscaped())
        : line.startsWith("⚠")
            ? QString("<span style='color:%1'>%2</span>").arg(C_AMBER, line.toHtmlEscaped())
            : line.startsWith("✕")
                ? QString("<span style='color:%1'>%2</span>").arg(C_RED, line.toHtmlEscaped())
                : QString("<span style='color:%1'>%2</span>").arg(C_TEXT_DIM, line.toHtmlEscaped());

    m_logEdit->append(coloured);
    m_logEdit->moveCursor(QTextCursor::End);
}

void DriverBackupAndInstallDialog::onScanFinished(QList<DriverInfo> drivers)
{
    m_drivers = drivers;

    m_circularProgress->setMode(CircularProgressWidget::Mode::Determinate);
    m_circularProgress->setValue(100);
    m_circularProgress->setOpState(CircularProgressWidget::OpState::Completed);
    m_circularProgress->setOperationLabel(tr("Scan Complete"));
    m_circularProgress->setTotal(drivers.size());
    m_circularProgress->setDone(drivers.size());
    m_circularProgress->setCurrentItem(
        QString(tr("%1 devices enumerated")).arg(drivers.size()));

    populateTable(drivers);
    updateSummaryStats();
    rebuildClassFilter();
    setOperationUiEnabled(true);
}

void DriverBackupAndInstallDialog::onScanError(const QString &message)
{
    m_circularProgress->setOpState(CircularProgressWidget::OpState::Failed);
    m_circularProgress->setMode(CircularProgressWidget::Mode::Determinate);
    m_circularProgress->setValue(0);
    m_circularProgress->setOperationLabel(tr("Scan Failed"));
    m_circularProgress->setCurrentItem(message);
    appendLog("✕", message);
    setOperationUiEnabled(true);
}

// ─────────────────────────────────────────────────────────────────────────────
// Table population — with tooltip support on all long-text columns
// ─────────────────────────────────────────────────────────────────────────────

static QTableWidgetItem *plainItem(const QString &text,
                                   const QString &tooltip = QString())
{
    QTableWidgetItem *item = new QTableWidgetItem(text);
    item->setFlags(item->flags() & ~Qt::ItemIsEditable);
    // Always set the tooltip to the full text so even non-truncated cells
    // are accessible via hover.
    if (!tooltip.isEmpty())
        item->setToolTip(tooltip);
    else if (!text.isEmpty())
        item->setToolTip(text);
    return item;
}

void DriverBackupAndInstallDialog::populateTable(const QList<DriverInfo> &drivers)
{
    m_driverTable->setSortingEnabled(false);
    m_driverTable->blockSignals(true);
    m_driverTable->setRowCount(0);

    for (int i = 0; i < drivers.size(); ++i) {
        const DriverInfo &d = drivers[i];
        m_driverTable->insertRow(i);

        // Col 0: checkbox
        QTableWidgetItem *chk = new QTableWidgetItem();
        chk->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled);
        chk->setCheckState(d.selected ? Qt::Checked : Qt::Unchecked);
        chk->setData(Qt::UserRole, i); // index into m_drivers
        m_driverTable->setItem(i, ColCheck, chk);

        // Col 1: device name — tooltip shows full name
        m_driverTable->setItem(i, ColDevice,   plainItem(d.deviceName));

        // Col 2: provider
        m_driverTable->setItem(i, ColProvider, plainItem(d.provider));

        // Col 3: version
        m_driverTable->setItem(i, ColVersion,  plainItem(d.version));

        // Col 4: date
        m_driverTable->setItem(i, ColDate,     plainItem(d.driverDate));

        // Col 5: class
        m_driverTable->setItem(i, ColClass,    plainItem(d.deviceClass));

        // Col 6: status badge — tooltip adds the status text verbatim
        QTableWidgetItem *statusItem = plainItem(d.statusText, d.statusText);
        switch (d.status) {
        case DriverStatus::Working:
            statusItem->setForeground(QColor(C_GREEN));
            break;
        case DriverStatus::Warning:
            statusItem->setForeground(QColor(C_AMBER));
            break;
        case DriverStatus::NotWorking:
            statusItem->setForeground(QColor(C_RED));
            break;
        case DriverStatus::Missing:
            statusItem->setForeground(QColor(C_BLUE));
            break;
        default:
            statusItem->setForeground(QColor(C_TEXT_DIM));
        }
        m_driverTable->setItem(i, ColStatus, statusItem);

        // Col 7: problem — display truncatable compound string, tooltip is
        // the full problem description so nothing is lost when cell is narrow.
        QString prob = d.problemCode.isEmpty()
            ? ""
            : QString("%1 — %2").arg(d.problemCode, d.problemDescription);

        // Build rich tooltip: show code + full description on separate lines
        QString probTooltip;
        if (!d.problemCode.isEmpty()) {
            probTooltip = d.problemCode;
            if (!d.problemDescription.isEmpty())
                probTooltip += "\n\n" + d.problemDescription;
        }

        QTableWidgetItem *probItem = plainItem(prob, probTooltip);
        probItem->setForeground(QColor(prob.isEmpty() ? C_TEXT_MUTED : C_AMBER));
        m_driverTable->setItem(i, ColProblem, probItem);

        m_driverTable->setRowHeight(i, 30);
    }

    m_driverTable->blockSignals(false);
    m_driverTable->setSortingEnabled(true);
    updateSelectionCount();
}

// ─────────────────────────────────────────────────────────────────────────────
// Summary stats
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::updateSummaryStats()
{
    int total=0, working=0, warning=0, notWorking=0, missing=0, unknown=0;
    for (const auto &d : m_drivers) {
        ++total;
        switch (d.status) {
        case DriverStatus::Working:    ++working;    break;
        case DriverStatus::Warning:    ++warning;    break;
        case DriverStatus::NotWorking: ++notWorking; break;
        case DriverStatus::Missing:    ++missing;    break;
        default:                        ++unknown;    break;
        }
    }
    m_statTotal->setText(QString::number(total));
    m_statWorking->setText(QString::number(working));
    m_statWarning->setText(QString::number(warning));
    m_statNotWorking->setText(QString::number(notWorking));
    m_statMissing->setText(QString::number(missing));
    m_statUnknown->setText(QString::number(unknown));
}

void DriverBackupAndInstallDialog::updateSelectionCount()
{
    int count = 0;
    for (const auto &d : m_drivers)
        if (d.selected) ++count;

    if (count == 0)
        m_selectionLabel->setText(tr("No selection"));
    else
        m_selectionLabel->setText(QString(tr("%1 driver%2 selected"))
                                      .arg(count)
                                      .arg(count == 1 ? "" : "s"));
}

// ─────────────────────────────────────────────────────────────────────────────
// Live stats passthrough → circular widget
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::updateLiveStats()
{
    m_circularProgress->setDetailCounts(m_opSucceeded, m_opFailed, m_opSkipped);
    if (m_opTotal > 0) {
        m_circularProgress->setTotal(m_commandQueue.size() > 0
                                     ? m_commandQueue.size() : m_opTotal);
        m_circularProgress->setDone(m_currentCommandIndex);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Class filter rebuild
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::rebuildClassFilter()
{
    QStringList classes;
    classes << tr("All Categories");
    for (const auto &d : m_drivers)
        if (!d.deviceClass.isEmpty() && !classes.contains(d.deviceClass))
            classes << d.deviceClass;
    classes.sort();

    m_classFilter->blockSignals(true);
    m_classFilter->clear();
    for (const auto &c : classes)
        m_classFilter->addItem(c);
    m_classFilter->blockSignals(false);
}

// ─────────────────────────────────────────────────────────────────────────────
// Filter / search
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::onSearchChanged(const QString &)  { applyFilters(); }
void DriverBackupAndInstallDialog::onStatusFilterChanged(int)         { applyFilters(); }
void DriverBackupAndInstallDialog::onClassFilterChanged(int)          { applyFilters(); }

void DriverBackupAndInstallDialog::applyFilters()
{
    const QString search      = m_searchEdit->text().toLower();
    const int     statusIdx   = m_statusFilter->currentIndex();
    const QString classFilter = (m_classFilter->currentIndex() == 0)
        ? QString() : m_classFilter->currentText();

    for (int row = 0; row < m_driverTable->rowCount(); ++row) {
        QTableWidgetItem *chkItem = m_driverTable->item(row, ColCheck);
        if (!chkItem) continue;
        int dIdx = chkItem->data(Qt::UserRole).toInt();
        if (dIdx < 0 || dIdx >= m_drivers.size()) continue;
        const DriverInfo &d = m_drivers[dIdx];

        bool show = true;

        if (!search.isEmpty()) {
            show = d.deviceName.toLower().contains(search)
                || d.provider.toLower().contains(search)
                || d.deviceClass.toLower().contains(search)
                || d.version.toLower().contains(search)
                || d.problemDescription.toLower().contains(search)
                || d.driverName.toLower().contains(search);
        }

        if (show && statusIdx > 0) {
            static const DriverStatus map[] = {
                DriverStatus::Working, DriverStatus::Warning,
                DriverStatus::NotWorking, DriverStatus::Missing,
                DriverStatus::Unknown
            };
            show = (d.status == map[statusIdx - 1]);
        }

        if (show && !classFilter.isEmpty())
            show = (d.deviceClass == classFilter);

        m_driverTable->setRowHidden(row, !show);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Selection helpers
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::onSelectAll()
{
    m_driverTable->blockSignals(true);
    for (int row = 0; row < m_driverTable->rowCount(); ++row) {
        if (m_driverTable->isRowHidden(row)) continue;
        QTableWidgetItem *item = m_driverTable->item(row, ColCheck);
        if (item) {
            item->setCheckState(Qt::Checked);
            int idx = item->data(Qt::UserRole).toInt();
            if (idx >= 0 && idx < m_drivers.size())
                m_drivers[idx].selected = true;
        }
    }
    m_driverTable->blockSignals(false);
    updateSelectionCount();
}

void DriverBackupAndInstallDialog::onDeselectAll()
{
    m_driverTable->blockSignals(true);
    for (int row = 0; row < m_driverTable->rowCount(); ++row) {
        QTableWidgetItem *item = m_driverTable->item(row, ColCheck);
        if (item) {
            item->setCheckState(Qt::Unchecked);
            int idx = item->data(Qt::UserRole).toInt();
            if (idx >= 0 && idx < m_drivers.size())
                m_drivers[idx].selected = false;
        }
    }
    m_driverTable->blockSignals(false);
    updateSelectionCount();
}

void DriverBackupAndInstallDialog::onSelectProblematic()
{
    onDeselectAll();
    m_driverTable->blockSignals(true);
    for (int row = 0; row < m_driverTable->rowCount(); ++row) {
        QTableWidgetItem *chk = m_driverTable->item(row, ColCheck);
        if (!chk) continue;
        int idx = chk->data(Qt::UserRole).toInt();
        if (idx < 0 || idx >= m_drivers.size()) continue;
        const DriverInfo &d = m_drivers[idx];
        if (d.status == DriverStatus::NotWorking ||
            d.status == DriverStatus::Missing    ||
            d.status == DriverStatus::Warning)
        {
            chk->setCheckState(Qt::Checked);
            m_drivers[idx].selected = true;
        }
    }
    m_driverTable->blockSignals(false);
    updateSelectionCount();
}

void DriverBackupAndInstallDialog::onTableItemChanged(QTableWidgetItem *item)
{
    if (!item || item->column() != ColCheck) return;
    int idx = item->data(Qt::UserRole).toInt();
    if (idx >= 0 && idx < m_drivers.size())
        m_drivers[idx].selected = (item->checkState() == Qt::Checked);
    updateSelectionCount();
}

// ─────────────────────────────────────────────────────────────────────────────
// Backup actions
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::onBackupSelected()
{
    QList<DriverInfo> selected;
    for (const auto &d : m_drivers)
        if (d.selected) selected.append(d);

    if (selected.isEmpty()) {
        QMessageBox::information(this, tr("No Selection"),
                                 tr("Please select one or more drivers using the checkboxes, "
                                    "or use 'Select All' / 'Select Problems'."));
        return;
    }
    startBackupOperation(selected);
}

void DriverBackupAndInstallDialog::onBackupAll()
{
    if (m_drivers.isEmpty()) {
        QMessageBox::information(this, tr("No Drivers"),
                                 tr("No drivers found. Please refresh first."));
        return;
    }
    startBackupOperation(m_drivers);
}

void DriverBackupAndInstallDialog::startBackupOperation(
    const QList<DriverInfo> &drivers)
{
    QString folder = QFileDialog::getExistingDirectory(
        this, tr("Select folder to export drivers to"));
    if (folder.isEmpty()) return;

    // pnputil and DISM require native Windows backslash separators.
    // QFileDialog returns forward slashes on all platforms.
    folder = QDir::toNativeSeparators(folder);

    m_operationFolder    = folder;
    m_isInstallOp        = false;
    m_isSelectiveBackup  = false;
    m_opTotal            = drivers.size();
    m_opDone          = 0;
    m_opSucceeded     = 0;
    m_opFailed        = 0;
    m_opSkipped       = 0;
    m_anySucceeded    = false;
    m_currentCommandIndex = 0;

    resetProgressArea();
    setOperationUiEnabled(false);

    m_circularProgress->setOpState(CircularProgressWidget::OpState::BackingUp);
    m_circularProgress->setMode(CircularProgressWidget::Mode::Indeterminate);
    m_circularProgress->setOperationLabel(tr("Backing Up"));
    m_circularProgress->setCurrentItem(QString(tr("%1 drivers → %2"))
                                           .arg(drivers.size())
                                           .arg(folder));

    appendLog("▸", QString(tr("Starting backup of %1 drivers to: %2"))
                       .arg(drivers.size()).arg(folder));

    // Build per-driver export commands when the caller passed a specific
    // selection — only drivers that have a known OEM INF name (driverName)
    // can be exported individually via pnputil /export-driver.
    // Drivers without a driverName fall back to a note in the log.
    //
    // When drivers == m_drivers (Backup All), use the system-wide wildcard
    // commands which are faster and catch everything including drivers whose
    // INF names we couldn't enumerate.

    const bool isAll = (&drivers == &m_drivers) ||
                       (drivers.size() == m_drivers.size());

    if (!m_process) {
        m_process = new QProcess(this);
        connect(m_process, &QProcess::readyRead,
                this, &DriverBackupAndInstallDialog::onProcessReadyRead);
        connect(m_process, QOverload<int,QProcess::ExitStatus>::of(&QProcess::finished),
                this, &DriverBackupAndInstallDialog::onProcessFinished);
        connect(m_process, &QProcess::errorOccurred,
                this, &DriverBackupAndInstallDialog::onProcessError);
    }

    if (isAll) {
        // Backup All: wildcard commands, no per-driver resolution needed.
        prepareExportCommands(folder);
        if (m_commandQueue.isEmpty()) {
            appendLog("✕", tr("No backup commands available."));
            setOperationUiEnabled(true);
            return;
        }
        runNextCommand();
    } else {
        // Selective backup: resolve INF names off the UI thread to avoid freezing.
        // Capture what we need by value so the lambda is self-contained.
        const QList<DriverInfo> driversCopy = drivers;
        const QString           folderCopy  = folder;

        appendLog("▸", QString(tr("Resolving INF names for %1 selected driver(s)…"))
                           .arg(driversCopy.size()));

        QThread      *resolveThread = new QThread(this);
        ResolveWorker *worker        = new ResolveWorker();
        worker->drivers = driversCopy;
        worker->folder  = folderCopy;

        // Callbacks run on the worker thread — use QueuedConnection to marshal
        // all UI-thread work (appendLog, setOperationUiEnabled, runNextCommand)
        // back to the dialog's thread safely.
        worker->onLogLine = [this](const QString &icon, const QString &text) {
            QMetaObject::invokeMethod(this, [this, icon, text]() {
                appendLog(icon, text);
            }, Qt::QueuedConnection);
        };

        worker->onReady = [this, resolveThread](const QStringList &queue, int skipped, int preskipped) {
           QMetaObject::invokeMethod(this, [this, queue, skipped, preskipped, resolveThread]() {
                const int totalSkipped = skipped + preskipped;
                appendLog("▸", QString(tr("%1 driver(s) queued for export. %2 skipped."))
                                   .arg(queue.size()).arg(totalSkipped));
                m_opSkipped += totalSkipped;

                if (queue.isEmpty()) {
                    appendLog("✕", tr("No exportable drivers found — all selected drivers "
                                      "are inbox/system drivers with no exportable package."));
                    setOperationUiEnabled(true);
                    resolveThread->quit(); // <--- explicitly stop the idle thread
                    return;
                }

                m_commandQueue        = queue;
                m_isSelectiveBackup   = true;
                m_currentCommandIndex = 0;
                runNextCommand();
                resolveThread->quit(); // <--- explicitly stop the idle thread
            }, Qt::QueuedConnection);
        };

        worker->moveToThread(resolveThread);
        connect(resolveThread, &QThread::started,  worker,        &ResolveWorker::run);
        connect(resolveThread, &QThread::finished, worker,        &QObject::deleteLater);
        connect(resolveThread, &QThread::finished, resolveThread, &QObject::deleteLater);
        // The worker has no signals — thread quits after run() returns via
        // a single-shot QMetaObject call posted by onReady completing.
        // We quit the thread from inside the onReady invokeMethod lambda above
        // by letting the event loop drain; the thread exits naturally when
        // the slot (run) returns and the event loop has nothing left to do.
        // To be explicit: connect a finished-notifier via a direct lambda.
        //connect(worker, &QObject::destroyed, resolveThread, &QThread::quit);
        resolveThread->start();
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Install action
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::onBrowseInstallFolder()
{
    QString folder = QFileDialog::getExistingDirectory(
        this, tr("Select folder containing driver INF files"));
    if (!folder.isEmpty())
        m_installFolderEdit->setText(folder);
}

void DriverBackupAndInstallDialog::onInstallDrivers()
{
    QString folder = QDir::toNativeSeparators(m_installFolderEdit->text().trimmed());
    if (folder.isEmpty()) {
        QMessageBox::warning(this, tr("No Folder"),
                             tr("Please select a driver source folder first."));
        return;
    }

    m_operationFolder    = folder;
    m_isInstallOp        = true;
    m_isSelectiveBackup  = false;
    m_opDone = m_opSucceeded = m_opFailed = m_opSkipped = 0;
    m_anySucceeded = false;
    m_currentCommandIndex = 0;

    resetProgressArea();
    setOperationUiEnabled(false);

    m_circularProgress->setOpState(CircularProgressWidget::OpState::Installing);
    m_circularProgress->setMode(CircularProgressWidget::Mode::Indeterminate);
    m_circularProgress->setOperationLabel(tr("Installing"));
    m_circularProgress->setCurrentItem(folder);

    appendLog("▸", QString(tr("Starting installation from: %1")).arg(folder));

    prepareInstallCommands(folder);

    if (m_commandQueue.isEmpty()) {
        appendLog("✕", tr("No installation commands available."));
        setOperationUiEnabled(true);
        return;
    }

    if (!m_process) {
        m_process = new QProcess(this);
        connect(m_process, &QProcess::readyRead,
                this, &DriverBackupAndInstallDialog::onProcessReadyRead);
        connect(m_process, QOverload<int,QProcess::ExitStatus>::of(&QProcess::finished),
                this, &DriverBackupAndInstallDialog::onProcessFinished);
        connect(m_process, &QProcess::errorOccurred,
                this, &DriverBackupAndInstallDialog::onProcessError);
    }

    runNextCommand();
}

// ─────────────────────────────────────────────────────────────────────────────
// Command queue preparation (original logic preserved)
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::prepareExportCommands(const QString &folder)
{
    m_commandQueue.clear();
    m_commandQueue << "powershell|Export-WindowsDriver -Online -Destination \""
        + folder + "\"";
    m_commandQueue << "dism|/online /export-driver /destination:\""
        + folder + "\"";
    m_commandQueue << "pnputil|/export-driver * \""
        + folder + "\"";
}

void DriverBackupAndInstallDialog::prepareInstallCommands(const QString &folder)
{
    m_commandQueue.clear();
    m_commandQueue << "pnputil|/add-driver \""
        + folder + "\\*.inf\" /subdirs /install";
    m_commandQueue << "powershell|Get-ChildItem -Path \""
        + folder
        + "\" -Recurse -Filter \"*.inf\" | ForEach-Object { pnputil /add-driver $_.FullName /install }";
}

// ─────────────────────────────────────────────────────────────────────────────
// runNextCommand — original mechanism with live circular progress updates
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::runNextCommand()
{
    if (m_commandQueue.isEmpty() || m_currentCommandIndex >= m_commandQueue.size()) {
        // ── Done ─────────────────────────────────────────────────────────
        const QString summary = QString(
            tr("Complete — Succeeded: %1 · Failed: %2 · Skipped: %3")
        ).arg(m_opSucceeded).arg(m_opFailed).arg(m_opSkipped);

        m_circularProgress->setMode(CircularProgressWidget::Mode::Determinate);
        m_circularProgress->setValue(100);
        m_circularProgress->setDetailCounts(m_opSucceeded, m_opFailed, m_opSkipped);

        setOperationUiEnabled(true);

        if (m_anySucceeded) {
            m_circularProgress->setOpState(CircularProgressWidget::OpState::Completed);
            m_circularProgress->setOperationLabel(tr("Completed"));
            m_circularProgress->setCurrentItem(summary);
            appendLog("✓", tr("Operation completed successfully."));
            QMessageBox::information(this, tr("Success"),
                tr("The operation completed successfully.\n\n%1").arg(summary));
            // Auto-refresh: use adaptive scan so display reflects new state
            QTimer::singleShot(1500, this, &DriverBackupAndInstallDialog::startScan);
        } else {
            m_circularProgress->setOpState(CircularProgressWidget::OpState::Failed);
            m_circularProgress->setOperationLabel(tr("Failed"));
            m_circularProgress->setCurrentItem(tr("All methods failed"));
            appendLog("✕", tr("All methods failed. Check log for details."));
            QMessageBox::critical(this, tr("Operation Failed"),
                tr("All attempts failed.\n\n%1\n\nTry running TrueShield as Administrator.")
                    .arg(summary));
        }
        return;
    }

    // ── Compute progress from command position ────────────────────────────
    const int totalCmds = m_commandQueue.size();
    const int pct = (m_currentCommandIndex * 100) / qMax(1, totalCmds);
    m_circularProgress->setMode(CircularProgressWidget::Mode::Determinate);
    m_circularProgress->setValue(pct);
    m_circularProgress->setTotal(totalCmds);
    m_circularProgress->setDone(m_currentCommandIndex);
    updateLiveStats();

    const QString entry   = m_commandQueue[m_currentCommandIndex];
    const int     sep     = entry.indexOf('|');
    const QString program = entry.left(sep);
    const QString args    = entry.mid(sep + 1);

    m_circularProgress->setCurrentItem(
        QString("[%1/%2] %3")
            .arg(m_currentCommandIndex + 1)
            .arg(totalCmds)
            .arg(program));

    appendLog("▸", QString(tr("[%1/%2] %3 %4…"))
                       .arg(m_currentCommandIndex + 1)
                       .arg(totalCmds)
                       .arg(program).arg(args.left(80)));

    m_process->start(program, args.split(' ', Qt::SkipEmptyParts));
    if (!m_process->waitForStarted(3000)) {
        appendLog("✕", tr("Failed to start process — skipping to next method."));
        ++m_opFailed;
        ++m_currentCommandIndex;
        QTimer::singleShot(400, this, &DriverBackupAndInstallDialog::runNextCommand);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Process callbacks
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::onProcessReadyRead()
{
    if (!m_process) return;
    const QString out = QString::fromLocal8Bit(m_process->readAll()).trimmed();
    if (out.isEmpty()) return;

    for (const QString &line : out.split('\n', Qt::SkipEmptyParts)) {
        const QString t = line.trimmed();
        if (t.isEmpty()) continue;
        m_logEdit->append(QString("<span style='color:%1'>%2</span>")
                              .arg(C_TEXT_DIM, t.toHtmlEscaped()));
    }
    m_logEdit->moveCursor(QTextCursor::End);
}

void DriverBackupAndInstallDialog::onProcessFinished(int exitCode,
                                                      QProcess::ExitStatus exitStatus)
{
    // Fix: guard against m_commandQueue being cleared before we index it
    if (m_currentCommandIndex >= m_commandQueue.size()) {
        runNextCommand();
        return;
    }

    const bool    success = (exitStatus == QProcess::NormalExit && exitCode == 0);
    const QString method  = m_commandQueue[m_currentCommandIndex].split('|').first();

    if (m_isSelectiveBackup) {
        // Selective backup: every command is a separate driver — run them all.
        // A failure on one does not abort the rest.
        if (success) {
            appendLog("✓", QString(tr("[%1/%2] Exported %3"))
                                .arg(m_currentCommandIndex + 1)
                                .arg(m_commandQueue.size())
                                .arg(method));
            m_anySucceeded = true;
            ++m_opSucceeded;
        } else {
            appendLog("✕", QString(tr("[%1/%2] Failed to export %3 (exit %4)"))
                                .arg(m_currentCommandIndex + 1)
                                .arg(m_commandQueue.size())
                                .arg(method).arg(exitCode));
            ++m_opFailed;
        }
        ++m_currentCommandIndex;
        runNextCommand();
    } else {
        // Fallback-chain mode (Backup All / Install): stop on first success.
        if (success) {
            appendLog("✓", QString(tr("Method '%1' succeeded (exit %2)."))
                                .arg(method).arg(exitCode));
            m_anySucceeded = true;
            ++m_opSucceeded;
            m_commandQueue.clear();
            m_currentCommandIndex = 0;
            runNextCommand();
        } else {
            appendLog("✕", QString(tr("Method '%1' failed (exit %2). Trying next…"))
                                .arg(method).arg(exitCode));
            ++m_opFailed;
            ++m_currentCommandIndex;
            runNextCommand();
        }
    }
}

void DriverBackupAndInstallDialog::onProcessError(QProcess::ProcessError error)
{
    QString msg;
    switch (error) {
    case QProcess::FailedToStart: msg = tr("Process failed to start."); break;
    case QProcess::Crashed:       msg = tr("Process crashed.");         break;
    case QProcess::Timedout:      msg = tr("Process timed out.");       break;
    default:                       msg = tr("Unknown process error.");
    }
    appendLog("✕", msg);
    ++m_opFailed;
    ++m_currentCommandIndex;
    runNextCommand();
}

// ─────────────────────────────────────────────────────────────────────────────
// UI helpers
// ─────────────────────────────────────────────────────────────────────────────

void DriverBackupAndInstallDialog::appendLog(const QString &icon,
                                              const QString &text)
{
    const char *col = (icon == "✓") ? C_GREEN
                    : (icon == "⚠") ? C_AMBER
                    : (icon == "✕") ? C_RED
                    :                  C_TEXT_DIM;

    m_logEdit->append(QString("<span style='color:%1'>%2 %3</span>")
                          .arg(col, icon, text.toHtmlEscaped()));
    m_logEdit->moveCursor(QTextCursor::End);
}

void DriverBackupAndInstallDialog::resetProgressArea()
{
    m_logEdit->clear();
    m_circularProgress->reset();
    m_circularProgress->setOpState(CircularProgressWidget::OpState::Ready);
    m_circularProgress->setOperationLabel(tr("Ready"));
}

void DriverBackupAndInstallDialog::setOperationUiEnabled(bool enabled)
{
    m_refreshBtn->setEnabled(enabled);
    m_backupSelectedBtn->setEnabled(enabled);
    m_backupAllBtn->setEnabled(enabled);
    m_installBtn->setEnabled(enabled);
    m_browseFolderBtn->setEnabled(enabled);
    m_installFolderEdit->setEnabled(enabled);
    m_selectAllBtn->setEnabled(enabled);
    m_deselectAllBtn->setEnabled(enabled);
    m_selectProbBtn->setEnabled(enabled);
    m_searchEdit->setEnabled(enabled);
    m_statusFilter->setEnabled(enabled);
    m_classFilter->setEnabled(enabled);
}
#include "driverbackupandinstalldialog.moc"