#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QThread>
#include <QTableWidget>
#include <QPushButton>
#include <QLabel>
#include <QLineEdit>
#include <QStackedWidget>
#include <QRadioButton>
#include <QButtonGroup>
#include <QSystemTrayIcon>
#include <QMenu>
#include <QCloseEvent>
#include <QAction>
#include "scangauge.h"
#include "scanworker.h"
#include "quarantinemanager.h"
#include "clickablecard.h"

enum class ScanMode { Quick, Full, Custom };

struct DetectionRecord {
    QString filePath;
    QString threatName;
    QString foundAt;
};

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    void triggerRightClickScan(const QString &path);
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private slots:
    void onStartScanClicked();
    void onStopClicked();
    void onPauseResumeClicked();
    void onChooseCustomPath();
    void onProgressChanged(int percent);
    void onFileScanned(const QString &filename, bool suspicious, const QString &threatName);
    void onScanFinished(int threatsFound);
    void onEngineError(const QString &message);
    void onStatusChanged(const QString &status);
    void onQuarantinePending(const QString &filePath);
    void onRemovePending(const QString &filePath);
    void onRestoreQuarantined(const QString &quarantinePath);
    void onDeleteQuarantined(const QString &quarantinePath);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void setupUi();
    QWidget *buildSidebar();
    QWidget *buildScanPage();
    QWidget *buildSettingsPage();
    QWidget *buildQuarantinePage();
    QWidget *buildToolsPage();

    void setupTrayIcon();

    QSystemTrayIcon *m_trayIcon;
    QMenu *m_trayIconMenu;

    void startWorkerThread();
    void setButtonsEnabled(bool enabled);
    void refreshQuarantineTable();
    QStringList currentScanTargets();

    // ---- Navigation ----
    QStackedWidget *m_stack;
    QPushButton *m_navScan;
    QPushButton *m_navQuarantine;
    QPushButton *m_navTools;
    QPushButton *m_navSettings;

    // ---- Scan page ----
    ScanGauge *m_gauge;
    QLabel *m_statusLabel;
    QPushButton *m_startButton;
    QPushButton *m_stopButton;
    QPushButton *m_pauseResumeButton;
    QTableWidget *m_logTable;
    bool m_isPaused = false;
    bool m_isScanning = false;

    // ---- Settings page ----
    QRadioButton *m_quickRadio;
    QRadioButton *m_fullRadio;
    QRadioButton *m_customRadio;
    QButtonGroup *m_modeGroup;
    QPushButton *m_customPathButton;
    QLabel *m_customPathLabel;
    QLineEdit *m_extensionsEdit;
    QString m_customPath;

    // ---- Quarantine page ----
    QTableWidget *m_quarantineTable;
    QList<DetectionRecord> m_detections;        // flagged, not yet quarantined
    QList<QuarantineEntry> m_quarantineEntries; // already isolated + persisted to index.json

    QThread m_workerThread;
    ScanWorker *m_worker;
};

#endif // MAINWINDOW_H