#ifndef DRIVERBACKUPANDINSTALLDIALOG_H
#define DRIVERBACKUPANDINSTALLDIALOG_H

#include <QDialog>
#include <QProcess>
#include <QStringList>
#include <QThread>
#include <QMutex>
#include <QDateTime>
#include <QVBoxLayout>
#include <QTableWidgetItem>
#include <QWidget>
#include <QPainter>
#include <QPropertyAnimation>
#include <QTimer>
#include "taskdialog.h"
// ─────────────────────────────────────────────────────────────────────────────
// Data types
// ─────────────────────────────────────────────────────────────────────────────

enum class DriverStatus {
    Working,      // device present, driver loaded, no problem code
    Warning,      // driver present but non-fatal issue / degraded
    NotWorking,   // device has problem code or status error
    Missing,      // device present but no driver installed
    Unknown       // cannot determine status reliably
};

struct DriverInfo {
    QString deviceName;
    QString driverName;
    QString provider;
    QString version;
    QString driverDate;
    QString deviceClass;
    QString deviceId;
    DriverStatus status       = DriverStatus::Unknown;
    QString statusText;           // human-readable status line
    QString problemCode;          // "Code 10", "Code 28", etc. — empty if none
    QString problemDescription;   // plain-English explanation
    bool    driverInstalled   = false;
    bool    deviceFunctional  = false;
    bool    selected          = false; // for selective backup
};

// ─────────────────────────────────────────────────────────────────────────────
// CircularProgressWidget — replaces the flat QProgressBar
// ─────────────────────────────────────────────────────────────────────────────

class CircularProgressWidget : public QWidget {
    Q_OBJECT
    Q_PROPERTY(qreal animatedValue READ animatedValue WRITE setAnimatedValue)

public:
    enum class Mode { Indeterminate, Determinate };
    enum class OpState { Ready, Scanning, BackingUp, Installing, Refreshing,
                         Completed, Failed };

    explicit CircularProgressWidget(QWidget *parent = nullptr);

    void setMode(Mode mode);
    void setOpState(OpState state);
    void setValue(int value);        // 0–100
    void setTotal(int total);
    void setDone(int done);
    void setOperationLabel(const QString &label);
    void setCurrentItem(const QString &item);
    void setDetailCounts(int succeeded, int failed, int skipped);
    void reset();

    qreal animatedValue() const { return m_animValue; }
    void  setAnimatedValue(qreal v);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void animateTo(qreal target);
    QColor stateColor() const;

    Mode    m_mode      = Mode::Indeterminate;
    OpState m_opState   = OpState::Ready;
    int     m_value     = 0;   // 0–100
    int     m_total     = 0;
    int     m_done      = 0;
    int     m_succeeded = 0;
    int     m_failed    = 0;
    int     m_skipped   = 0;
    QString m_opLabel;
    QString m_currentItem;

    // Animation
    qreal              m_animValue  = 0.0;
    QPropertyAnimation *m_anim     = nullptr;

    // Indeterminate spinner
    QTimer *m_spinTimer  = nullptr;
    qreal   m_spinAngle  = 0.0;
};

// ─────────────────────────────────────────────────────────────────────────────
// Worker — runs off the UI thread
// ─────────────────────────────────────────────────────────────────────────────

class DriverScanWorker : public QObject {
    Q_OBJECT
public:
    explicit DriverScanWorker(QObject *parent = nullptr);

public slots:
    void scan();

signals:
    void progress(int done, int total, const QString &currentDevice);
    void logLine(const QString &line);
    void finished(QList<DriverInfo> drivers);
    void error(const QString &message);

private:
    QList<DriverInfo> m_results;

    // Adaptive detection: try best method, fall back gracefully
    QList<DriverInfo> enumerateViaWmi();
    QList<DriverInfo> enumerateViaPnputil();       // modern: /enum-drivers
    QList<DriverInfo> enumerateViaPnputilLegacy(); // fallback: /e (older syntax)
    bool              probePnputilCapability();     // returns true if /enum-drivers works
    void              mergeResults(QList<DriverInfo> &primary,
                                   const QList<DriverInfo> &secondary);
    QString           problemCodeDescription(int code) const;
    DriverStatus      resolveStatus(const DriverInfo &d) const;

    // Robust process runner with timeout and error capture
    bool runProcess(const QString &program, const QStringList &args,
                    QString &stdoutResult, int timeoutMs = 60000);
};

// ─────────────────────────────────────────────────────────────────────────────
// Forward declarations
// ─────────────────────────────────────────────────────────────────────────────

class QComboBox;
class QPushButton;
class QLineEdit;
class QProgressBar;
class QTextEdit;
class QLabel;
class QTableWidget;
class QStackedWidget;
class QSplitter;
class QFrame;
class QTableWidgetItem;
class QVBoxLayout;

// ─────────────────────────────────────────────────────────────────────────────
// Main Dialog
// ─────────────────────────────────────────────────────────────────────────────

class DriverBackupAndInstallDialog : public TaskDialog {
    Q_OBJECT

public:
    explicit DriverBackupAndInstallDialog(QWidget *parent = nullptr);
    ~DriverBackupAndInstallDialog();

private slots:
    // Scan
    void startScan();
    void onScanProgress(int done, int total, const QString &current);
    void onScanLogLine(const QString &line);
    void onScanFinished(QList<DriverInfo> drivers);
    void onScanError(const QString &message);

    // Table interactions
    void onSearchChanged(const QString &text);
    void onStatusFilterChanged(int index);
    void onClassFilterChanged(int index);
    void onSelectAll();
    void onDeselectAll();
    void onSelectProblematic();
    void onTableItemChanged(QTableWidgetItem *item);

    // Backup / Install
    void onBackupSelected();
    void onBackupAll();
    void onBrowseInstallFolder();
    void onInstallDrivers();

    // Process (preserved original logic)
    void onProcessReadyRead();
    void onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void onProcessError(QProcess::ProcessError error);
    void runNextCommand();

private:
    // ── UI setup ──────────────────────────────────────────────────────────
    void setupUi();
    void buildSummaryBar(QWidget *parent, QVBoxLayout *layout);
    void buildDriverTable(QWidget *parent, QVBoxLayout *layout);
    void buildProgressArea(QWidget *parent, QVBoxLayout *layout);
    void buildActionPanel(QWidget *parent, QVBoxLayout *layout);

    // ── Helpers ───────────────────────────────────────────────────────────
    void applyFilters();
    void populateTable(const QList<DriverInfo> &drivers);
    void updateSummaryStats();
    void updateSelectionCount();
    void setOperationUiEnabled(bool enabled);
    void appendLog(const QString &icon, const QString &text);
    void resetProgressArea();
    void updateLiveStats();  // push live counters into CircularProgressWidget

    // Backup helpers (preserve original mechanism)
    void    startBackupOperation(const QList<DriverInfo> &drivers);
    void    prepareExportCommands(const QString &folder);
    void    prepareSelectiveExportCommands(const QList<DriverInfo> &drivers,
                                           const QString &folder);
    void    prepareInstallCommands(const QString &folder);
    void    rebuildClassFilter();
    QFrame *makeVLine(QWidget *parent);

    // ── Worker thread ─────────────────────────────────────────────────────
    QThread          *m_scanThread    = nullptr;
    DriverScanWorker *m_scanWorker    = nullptr;

    // ── Driver data ───────────────────────────────────────────────────────
    QList<DriverInfo> m_drivers;       // full list
    QList<DriverInfo> m_filtered;      // currently visible

    // ── Summary stat labels ───────────────────────────────────────────────
    QLabel *m_statTotal       = nullptr;
    QLabel *m_statWorking     = nullptr;
    QLabel *m_statWarning     = nullptr;
    QLabel *m_statNotWorking  = nullptr;
    QLabel *m_statMissing     = nullptr;
    QLabel *m_statUnknown     = nullptr;
    QLabel *m_selectionLabel  = nullptr;

    // ── Toolbar widgets ───────────────────────────────────────────────────
    QLineEdit   *m_searchEdit         = nullptr;
    QComboBox   *m_statusFilter       = nullptr;
    QComboBox   *m_classFilter        = nullptr;
    QPushButton *m_selectAllBtn       = nullptr;
    QPushButton *m_deselectAllBtn     = nullptr;
    QPushButton *m_selectProbBtn      = nullptr;
    QPushButton *m_refreshBtn         = nullptr;

    // ── Driver table ──────────────────────────────────────────────────────
    QTableWidget *m_driverTable       = nullptr;

    // ── Circular progress widget (replaces flat progress bar) ─────────────
    CircularProgressWidget *m_circularProgress = nullptr;

    // ── Legacy labels below circular widget (operation text, log) ─────────
    QTextEdit   *m_logEdit            = nullptr;

    // Kept for internal state tracking (no longer displayed as bar)
    // m_progressBar removed — CircularProgressWidget handles rendering
    // These labels are now fed into CircularProgressWidget instead:
    // (preserved as passthrough pointers — set to nullptr, unused in UI)
    QLabel      *m_progressOpLabel    = nullptr;  // drives CircularProgressWidget label
    QLabel      *m_progressDetailLabel= nullptr;  // drives CircularProgressWidget currentItem
    QLabel      *m_progressCountLabel = nullptr;  // internal only
    QLabel      *m_progressStatsLabel = nullptr;  // internal only

    // ── Action panel ──────────────────────────────────────────────────────
    QPushButton *m_backupSelectedBtn  = nullptr;
    QPushButton *m_backupAllBtn       = nullptr;
    QLineEdit   *m_installFolderEdit  = nullptr;
    QPushButton *m_browseFolderBtn    = nullptr;
    QPushButton *m_installBtn         = nullptr;

    // ── QProcess (original mechanism preserved) ───────────────────────────
    QProcess    *m_process            = nullptr;
    QStringList  m_commandQueue;
    int          m_currentCommandIndex= 0;
    bool         m_anySucceeded       = false;
    QString      m_operationFolder;

    // ── Operation tracking ────────────────────────────────────────────────
    int  m_opTotal          = 0;
    int  m_opDone           = 0;
    int  m_opSucceeded      = 0;
    int  m_opFailed         = 0;
    int  m_opSkipped        = 0;
    bool m_isInstallOp      = false;
    bool m_isSelectiveBackup= false; // true = run all cmds; false = stop on first success
};

#endif // DRIVERBACKUPANDINSTALLDIALOG_H
