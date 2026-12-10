#ifndef DRIVERECOVERYDIALOG_H
#define DRIVERECOVERYDIALOG_H

#include <QDialog>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QThread>
#include <QStackedWidget>
#include <QListWidget>          // for file types and feed
#include "ntfsundeleteworker.h"
#include "photorecworker.h"
#include "spinnerwidget.h"
#include "taskdialog.h"

class DriveRecoveryDialog : public TaskDialog {
    Q_OBJECT

public:
    explicit DriveRecoveryDialog(QWidget *parent = nullptr);
    ~DriveRecoveryDialog();

private slots:
    void onBrowseDestination();
    void onStartQuickScan();
    void onCancelScan();
    void onRecoverSelected();
    void onTryDeepScan();
    void onCancelDeepScan();
    void onSelectAllToggled(bool checked);

    void onQuickScanProgress(int percent, const QString &status);
    void onQuickScanFinished(QList<RecoveredFileInfo> files);
    void onQuickScanError(const QString &message);
    void onRecoverFinished(bool success, const QString &message);

    void onDeepScanStatus(const QString &status);
    void onDeepScanFinished(int fileCount, const QString &destinationDir);
    void onDeepScanError(const QString &message);
    void onStatsUpdated(const RecoveryStats &stats);
    void onFileRecovered(const QString &filePath);

private:
    void setupUi();
    QWidget *buildSetupPage();
    QWidget *buildQuickScanPage();
    QWidget *buildResultsPage();
    QWidget *buildDeepScanPage();
    QWidget *buildDeepScanResultsPage();

    QString selectedDriveLetter() const;
    bool validateDestination();
    void populateResultsTable(const QList<RecoveredFileInfo> &files);

    // ---- Setup page ----
    QComboBox *m_driveCombo;
    QLineEdit *m_destinationEdit;
    QPushButton *m_browseButton;
    QPushButton *m_startScanButton;
    QPushButton  *m_startDeepScanButton;

    // ---- Quick scan (NTFS) progress page ----
    SpinnerWidget *m_scanSpinner;
    QLabel *m_scanStatusLabel;
    QPushButton *m_cancelScanButton;

    // ---- Results page ----
    QTableWidget *m_resultsTable;
    QPushButton *m_selectAllButton;
    QPushButton *m_recoverButton;
    QLabel *m_noResultsLabel;
    QPushButton *m_tryDeepScanButton;
    bool m_selectAllState = false;

    // ---- Deep scan (PhotoRec) progress page ----
    SpinnerWidget *m_deepScanSpinner;
    QLabel *m_deepScanStatusLabel;
    QPushButton *m_cancelDeepScanButton;

    // ---- Deep scan statistics UI (new) ----
    QLabel *m_statFilesLabel;
    QLabel *m_statFilesDesc;      // description label
    QLabel *m_statSizeLabel;
    QLabel *m_statSizeDesc;
    QLabel *m_statSpeedLabel;
    QLabel *m_statSpeedDesc;
    QLabel *m_statFolderLabel;
    QLabel *m_statTimeLabel;
    QListWidget *m_fileTypeList;
    QListWidget *m_fileFeedList;

    // ---- Deep scan results page ----
    QLabel *m_deepScanResultLabel;
    QPushButton *m_openFolderButton;

    QStackedWidget *m_stack;
    QString m_destinationDir;

    QThread m_ntfsThread;
    NtfsUndeleteWorker *m_ntfsWorker;
    QThread m_photorecThread;
    PhotoRecWorker *m_photorecWorker;

    int m_recoverPending = 0;
    int m_recoverSucceeded = 0;
};

#endif // DRIVERECOVERYDIALOG_H