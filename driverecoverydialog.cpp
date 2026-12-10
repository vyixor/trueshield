#include "driverecoverydialog.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFrame>
#include <QHeaderView>
#include <QFileDialog>
#include <QMessageBox>
#include <QStorageInfo>
#include <QDesktopServices>
#include <QUrl>
#include <QDateTime>
#include <QCheckBox>
#include <algorithm>
#include <QProgressBar>


DriveRecoveryDialog::DriveRecoveryDialog(QWidget *parent) : TaskDialog(parent) {
    // Register custom types for Qt cross-thread signal/slot queues
    qRegisterMetaType<RecoveredFileInfo>("RecoveredFileInfo");
    qRegisterMetaType<QList<RecoveredFileInfo>>("QList<RecoveredFileInfo>");
    qRegisterMetaType<RecoveryStats>("RecoveryStats"); // <--- ADDED

    setWindowTitle(tr("Deleted File Recovery"));
    resize(760, 560);
    setupUi();

    m_ntfsWorker = new NtfsUndeleteWorker();
    m_ntfsWorker->moveToThread(&m_ntfsThread);
    connect(m_ntfsWorker, &NtfsUndeleteWorker::progressChanged, this, &DriveRecoveryDialog::onQuickScanProgress);
    connect(m_ntfsWorker, &NtfsUndeleteWorker::scanFinished, this, &DriveRecoveryDialog::onQuickScanFinished);
    connect(m_ntfsWorker, &NtfsUndeleteWorker::scanError, this, &DriveRecoveryDialog::onQuickScanError);
    connect(m_ntfsWorker, &NtfsUndeleteWorker::recoverFinished, this, &DriveRecoveryDialog::onRecoverFinished);
    m_ntfsThread.start();

    m_photorecWorker = new PhotoRecWorker();
    m_photorecWorker->moveToThread(&m_photorecThread);
    connect(m_photorecWorker, &PhotoRecWorker::statusChanged, this, &DriveRecoveryDialog::onDeepScanStatus);
    connect(m_photorecWorker, &PhotoRecWorker::recoveryFinished, this, &DriveRecoveryDialog::onDeepScanFinished);
    connect(m_photorecWorker, &PhotoRecWorker::recoveryError, this, &DriveRecoveryDialog::onDeepScanError);
    connect(m_photorecWorker, &PhotoRecWorker::statsUpdated, this, &DriveRecoveryDialog::onStatsUpdated);
    connect(m_photorecWorker, &PhotoRecWorker::fileRecovered, this, &DriveRecoveryDialog::onFileRecovered);
    m_photorecThread.start();
}

DriveRecoveryDialog::~DriveRecoveryDialog() {
    m_ntfsWorker->cancel();
    m_ntfsThread.quit();
    m_ntfsThread.wait();
    delete m_ntfsWorker; // Clean up worker

    m_photorecWorker->cancel();
    m_photorecThread.quit();
    m_photorecThread.wait();
    delete m_photorecWorker; // Clean up worker
}
void DriveRecoveryDialog::setupUi() {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(24, 24, 24, 24);

    auto *heading = new QLabel(tr("DELETED FILE RECOVERY"));
    heading->setObjectName("pageHeading");
    root->addWidget(heading);

    m_stack = new QStackedWidget();
    m_stack->addWidget(buildSetupPage());          // 0
    m_stack->addWidget(buildQuickScanPage());       // 1
    m_stack->addWidget(buildResultsPage());         // 2
    m_stack->addWidget(buildDeepScanPage());        // 3
    m_stack->addWidget(buildDeepScanResultsPage()); // 4
    root->addWidget(m_stack, 1);
}

QWidget *DriveRecoveryDialog::buildSetupPage() {
    auto *page = new QWidget();
    auto *layout = new QVBoxLayout(page);
    layout->setSpacing(16);
    layout->setAlignment(Qt::AlignTop);

    auto *card = new QFrame();
    card->setObjectName("card");
    auto *cardLayout = new QVBoxLayout(card);

    auto *intro = new QLabel(
        tr("Recover a file you deleted. TrueShield first tries Quick Recovery, "
           "which reads your drive's own file records directly -- this "
           "usually gets back the original name and even folder location. "
           "If that doesn't find your file, you can try Deep Scan, which "
           "searches the raw disk for recognizable file content instead.")
    );
    intro->setObjectName("hintLabel");
    intro->setWordWrap(true);
    cardLayout->addWidget(intro);

    auto *driveLabel = new QLabel(tr("DRIVE TO SCAN"));
    driveLabel->setObjectName("cardTitle");
    cardLayout->addWidget(driveLabel);

    m_driveCombo = new QComboBox();
    for (const QStorageInfo &s : QStorageInfo::mountedVolumes()) {
        if (!s.isValid() || !s.isReady()) continue;
        QString label = s.rootPath();
        if (!s.name().isEmpty()) label += "  (" + s.name() + ")";
        m_driveCombo->addItem(label, s.rootPath());
    }
    cardLayout->addWidget(m_driveCombo);

    auto *destLabel = new QLabel(tr("RECOVER FILES TO (must be a different drive)"));
    destLabel->setObjectName("cardTitle");
    cardLayout->addWidget(destLabel);

    auto *destRow = new QHBoxLayout();
    m_destinationEdit = new QLineEdit();
    m_destinationEdit->setObjectName("extensionsEdit");
    m_destinationEdit->setPlaceholderText(tr("Choose a folder on a different drive..."));
    m_destinationEdit->setReadOnly(true);
    m_browseButton = new QPushButton(tr("BROWSE..."));
    m_browseButton->setObjectName("controlButton");
    m_browseButton->setCursor(Qt::PointingHandCursor);
    destRow->addWidget(m_destinationEdit, 1);
    destRow->addWidget(m_browseButton);
    cardLayout->addLayout(destRow);

    layout->addWidget(card);

    m_startScanButton = new QPushButton(tr("SCAN FOR DELETED FILES"));
    m_startScanButton->setObjectName("scanButton");
    m_startScanButton->setCursor(Qt::PointingHandCursor);
    layout->addWidget(m_startScanButton, 0, Qt::AlignLeft);

    m_startDeepScanButton = new QPushButton(tr("PERFORM A DEEP SCAN"));
    m_startDeepScanButton->setObjectName("scanButton");
    m_startDeepScanButton->setCursor(Qt::PointingHandCursor);
    layout->addWidget(m_startDeepScanButton, 0, Qt::AlignLeft);

    connect(m_browseButton, &QPushButton::clicked, this, &DriveRecoveryDialog::onBrowseDestination);
    connect(m_startScanButton, &QPushButton::clicked, this, &DriveRecoveryDialog::onStartQuickScan);
    connect(m_startDeepScanButton, &QPushButton::clicked, this, &DriveRecoveryDialog::onTryDeepScan);

    return page;
}

QWidget *DriveRecoveryDialog::buildQuickScanPage() {
    auto *page = new QWidget();
    auto *layout = new QVBoxLayout(page);
    layout->setAlignment(Qt::AlignCenter);
    layout->setSpacing(16);

    auto *label = new QLabel(tr("QUICK RECOVERY SCAN"));
    label->setObjectName("pageHeading");
    label->setAlignment(Qt::AlignCenter);
    layout->addWidget(label);

    m_scanSpinner = new SpinnerWidget();
    layout->addWidget(m_scanSpinner, 0, Qt::AlignCenter);

    m_scanStatusLabel = new QLabel(tr("Starting scan..."));
    m_scanStatusLabel->setObjectName("hintLabel");
    m_scanStatusLabel->setAlignment(Qt::AlignCenter);
    m_scanStatusLabel->setWordWrap(true);
    layout->addWidget(m_scanStatusLabel);

    m_cancelScanButton = new QPushButton(tr("CANCEL"));
    m_cancelScanButton->setObjectName("controlButtonDanger");
    m_cancelScanButton->setCursor(Qt::PointingHandCursor);
    layout->addWidget(m_cancelScanButton, 0, Qt::AlignCenter);

    connect(m_cancelScanButton, &QPushButton::clicked, this, &DriveRecoveryDialog::onCancelScan);

    return page;
}

QWidget *DriveRecoveryDialog::buildResultsPage() {
    auto *page = new QWidget();
    auto *layout = new QVBoxLayout(page);
    layout->setSpacing(12);

    auto *headerRow = new QHBoxLayout();
    auto *label = new QLabel(tr("RECOVERABLE FILES"));
    label->setObjectName("cardTitle");
    headerRow->addWidget(label);
    headerRow->addStretch();
    m_selectAllButton = new QPushButton(tr("SELECT ALL"));
    m_selectAllButton->setObjectName("controlButton");
    m_selectAllButton->setCursor(Qt::PointingHandCursor);
    headerRow->addWidget(m_selectAllButton);
    layout->addLayout(headerRow);

    m_noResultsLabel = new QLabel(
        tr("No recoverable files were found this way -- this can happen on "
           "non-NTFS drives, or if the file was deleted long enough ago that "
           "its record was reused. Deep Scan searches the raw disk instead "
           "and works regardless of file system, though recovered files come "
           "back with generic names and no folder structure.")
    );
    m_noResultsLabel->setObjectName("hintLabel");
    m_noResultsLabel->setWordWrap(true);
    m_noResultsLabel->hide();
    layout->addWidget(m_noResultsLabel);

    m_resultsTable = new QTableWidget(0, 4);
    m_resultsTable->setObjectName("logTable");
    m_resultsTable->setHorizontalHeaderLabels({tr(""), tr("Name / Path"), tr("Size"), tr("Modified")});
    m_resultsTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_resultsTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_resultsTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_resultsTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_resultsTable->verticalHeader()->setVisible(false);
    m_resultsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(m_resultsTable, 1);

    auto *bottomRow = new QHBoxLayout();
    m_recoverButton = new QPushButton(tr("RECOVER SELECTED"));
    m_recoverButton->setObjectName("scanButton");
    m_recoverButton->setCursor(Qt::PointingHandCursor);
    m_tryDeepScanButton = new QPushButton(tr("TRY DEEP SCAN INSTEAD"));
    m_tryDeepScanButton->setObjectName("controlButton");
    m_tryDeepScanButton->setCursor(Qt::PointingHandCursor);
    bottomRow->addWidget(m_recoverButton);
    bottomRow->addWidget(m_tryDeepScanButton);
    layout->addLayout(bottomRow);

    connect(m_selectAllButton, &QPushButton::clicked, this, [this] {
        m_selectAllState = !m_selectAllState;
        onSelectAllToggled(m_selectAllState);
        m_selectAllButton->setText(m_selectAllState ? tr("DESELECT ALL") : tr("SELECT ALL"));
    });
    connect(m_recoverButton, &QPushButton::clicked, this, &DriveRecoveryDialog::onRecoverSelected);
    connect(m_tryDeepScanButton, &QPushButton::clicked, this, &DriveRecoveryDialog::onTryDeepScan);

    return page;
}

QWidget *DriveRecoveryDialog::buildDeepScanPage() {
    auto *page = new QWidget();
    auto *layout = new QVBoxLayout(page);
    layout->setSpacing(12);

    // Title
    auto *label = new QLabel(tr("DEEP SCAN IN PROGRESS"));
    label->setObjectName("pageHeading");
    label->setAlignment(Qt::AlignCenter);
    layout->addWidget(label);

    // Instantiate status label to avoid null-pointer crash
    m_deepScanStatusLabel = new QLabel(tr("Initializing engine..."));
    m_deepScanStatusLabel->setObjectName("hintLabel");
    m_deepScanStatusLabel->setAlignment(Qt::AlignCenter);
    layout->addWidget(m_deepScanStatusLabel);

    // --- Statistics Grid ---
    QGridLayout *statsGrid = new QGridLayout();
    statsGrid->setHorizontalSpacing(20);
    statsGrid->setVerticalSpacing(8);

    // Row 0: Files Recovered, Recovery Size, Speed
    m_statFilesLabel = new QLabel("0");
    m_statFilesLabel->setStyleSheet("font-size: 20px; font-weight: bold; color: #5fd97a;");
    m_statFilesDesc = new QLabel(tr("Files Recovered"));
    m_statFilesDesc->setObjectName("hintLabel");

    m_statSizeLabel = new QLabel("0 MB");
    m_statSizeLabel->setStyleSheet("font-size: 20px; font-weight: bold; color: #5fd97a;");
    m_statSizeDesc = new QLabel(tr("Recovery Size"));
    m_statSizeDesc->setObjectName("hintLabel");

    m_statSpeedLabel = new QLabel("0 files/s");
    m_statSpeedLabel->setStyleSheet("font-size: 20px; font-weight: bold; color: #cfe8d6;");
    m_statSpeedDesc = new QLabel(tr("Recovery Speed"));
    m_statSpeedDesc->setObjectName("hintLabel");

    statsGrid->addWidget(m_statFilesLabel, 0, 0);
    statsGrid->addWidget(m_statFilesDesc, 1, 0);
    statsGrid->addWidget(m_statSizeLabel, 0, 1);
    statsGrid->addWidget(m_statSizeDesc, 1, 1);
    statsGrid->addWidget(m_statSpeedLabel, 0, 2);
    statsGrid->addWidget(m_statSpeedDesc, 1, 2);

    // Row 1: Active Folder, Elapsed Time
    m_statFolderLabel = new QLabel(tr("Waiting..."));
    m_statFolderLabel->setStyleSheet("font-size: 13px; color: #6f8a7a;");
    m_statFolderLabel->setWordWrap(true);
    m_statTimeLabel = new QLabel("00:00:00");
    m_statTimeLabel->setStyleSheet("font-size: 13px; color: #cfe8d6;");

    statsGrid->addWidget(new QLabel(tr("Active Folder:")), 2, 0, Qt::AlignRight);
    statsGrid->addWidget(m_statFolderLabel, 2, 1, 1, 2, Qt::AlignLeft);
    statsGrid->addWidget(new QLabel(tr("Elapsed:")), 3, 0, Qt::AlignRight);
    statsGrid->addWidget(m_statTimeLabel, 3, 1, 1, 2, Qt::AlignLeft);

    layout->addLayout(statsGrid);

    // Separator
    QFrame *line = new QFrame();
    line->setFrameShape(QFrame::HLine);
    line->setStyleSheet("background-color: #1c2b22;");
    layout->addWidget(line);

    // --- File Types Distribution ---
    auto *typeLabel = new QLabel(tr("FILE TYPES FOUND"));
    typeLabel->setObjectName("cardTitle");
    layout->addWidget(typeLabel);

    m_fileTypeList = new QListWidget();
    m_fileTypeList->setObjectName("logTable");
    m_fileTypeList->setStyleSheet("QListWidget { background-color: #090c0a; border: 1px solid #1c2b22; border-radius: 6px; }");
    m_fileTypeList->setMaximumHeight(120);
    layout->addWidget(m_fileTypeList);

    // --- Live File Feed ---
    auto *feedLabel = new QLabel(tr("LATEST RECOVERED FILES"));
    feedLabel->setObjectName("cardTitle");
    layout->addWidget(feedLabel);

    m_fileFeedList = new QListWidget();
    m_fileFeedList->setObjectName("logTable");
    m_fileFeedList->setStyleSheet("QListWidget { background-color: #090c0a; border: 1px solid #1c2b22; border-radius: 6px; font-family: Consolas; font-size: 11px; }");
    m_fileFeedList->setMaximumHeight(100);
    layout->addWidget(m_fileFeedList);

    // --- Bottom: Cancel button ---
    m_cancelDeepScanButton = new QPushButton(tr("CANCEL"));
    m_cancelDeepScanButton->setObjectName("controlButtonDanger");
    m_cancelDeepScanButton->setCursor(Qt::PointingHandCursor);
    layout->addWidget(m_cancelDeepScanButton, 0, Qt::AlignCenter);

    connect(m_cancelDeepScanButton, &QPushButton::clicked, this, &DriveRecoveryDialog::onCancelDeepScan);

    return page;
}

QWidget *DriveRecoveryDialog::buildDeepScanResultsPage() {
    auto *page = new QWidget();
    auto *layout = new QVBoxLayout(page);
    layout->setAlignment(Qt::AlignCenter);
    layout->setSpacing(16);

    auto *label = new QLabel(tr("DEEP SCAN COMPLETE"));
    label->setObjectName("pageHeading");
    layout->addWidget(label);

    m_deepScanResultLabel = new QLabel();
    m_deepScanResultLabel->setObjectName("hintLabel");
    m_deepScanResultLabel->setWordWrap(true);
    m_deepScanResultLabel->setAlignment(Qt::AlignCenter);
    layout->addWidget(m_deepScanResultLabel);

    m_openFolderButton = new QPushButton(tr("OPEN RECOVERY FOLDER"));
    m_openFolderButton->setObjectName("scanButton");
    m_openFolderButton->setCursor(Qt::PointingHandCursor);
    layout->addWidget(m_openFolderButton, 0, Qt::AlignCenter);

    connect(m_openFolderButton, &QPushButton::clicked, this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_destinationDir));
    });

    return page;
}

QString DriveRecoveryDialog::selectedDriveLetter() const {
    QString rootPath = m_driveCombo->currentData().toString();
    if (rootPath.isEmpty() || !rootPath.at(0).isLetter()) return QString();
    return QString(rootPath.at(0)).toUpper();
}

void DriveRecoveryDialog::onBrowseDestination() {
    QString dir = QFileDialog::getExistingDirectory(this, tr("Choose recovery destination"));
    if (dir.isEmpty()) return;
    m_destinationEdit->setText(dir);
}

bool DriveRecoveryDialog::validateDestination() {
    if (m_destinationEdit->text().isEmpty()) {
        QMessageBox::information(this, tr("Choose a destination"), tr("Pick a folder to recover files into first."));
        return false;
    }
    QString destDrive = QStorageInfo(m_destinationEdit->text()).rootPath();
    QString sourceDrive = m_driveCombo->currentData().toString();
    if (destDrive == sourceDrive) {
        QMessageBox::warning(this, tr("Invalid Destination"),
            tr("Recovering to the same drive you're scanning risks overwriting the very "
               "files you're trying to get back. Please choose a folder on a different drive."));
        return false;
    }
    return true;
}

void DriveRecoveryDialog::onStartQuickScan() {
    if (!validateDestination()) return;
    m_destinationDir = m_destinationEdit->text();

    QString letter = selectedDriveLetter();
#ifdef Q_OS_WIN
    if (letter.isEmpty()) {
        QMessageBox::warning(this, tr("Invalid Drive"), tr("Could not determine the drive letter to scan."));
        return;
    }
    QString devicePath = QString("\\\\.\\%1:").arg(letter);
#else
    QString devicePath = m_driveCombo->currentData().toString(); // dev/testing convenience
#endif

    m_stack->setCurrentIndex(1);
    m_scanStatusLabel->setText(tr("Starting scan..."));
    QMetaObject::invokeMethod(m_ntfsWorker, "scanForDeletedFiles", Qt::QueuedConnection,
                              Q_ARG(QString, devicePath));
}

void DriveRecoveryDialog::onCancelScan() {
    m_ntfsWorker->cancel(); // direct call: worker thread may be inside a tight scan loop
    m_stack->setCurrentIndex(0);
}

void DriveRecoveryDialog::onQuickScanProgress(int percent, const QString &status) {
    Q_UNUSED(percent);
    m_scanStatusLabel->setText(status);
}

void DriveRecoveryDialog::onQuickScanFinished(QList<RecoveredFileInfo> files) {
    populateResultsTable(files);
    m_stack->setCurrentIndex(2);
}

void DriveRecoveryDialog::onQuickScanError(const QString &message) {
    QMessageBox::warning(this, tr("Scan Issue"), message);
    m_stack->setCurrentIndex(0);
}

void DriveRecoveryDialog::populateResultsTable(const QList<RecoveredFileInfo> &files) {
    m_resultsTable->setRowCount(0);
    m_noResultsLabel->setVisible(files.isEmpty());
    m_resultsTable->setVisible(!files.isEmpty());
    m_recoverButton->setVisible(!files.isEmpty());
    m_selectAllButton->setVisible(!files.isEmpty());

    for (const RecoveredFileInfo &f : files) {
        int row = m_resultsTable->rowCount();
        m_resultsTable->insertRow(row);

        auto *checkbox = new QCheckBox();
        checkbox->setProperty("mftRecordNumber", f.mftRecordNumber);
        auto *checkWidget = new QWidget();
        auto *checkLayout = new QHBoxLayout(checkWidget);
        checkLayout->addWidget(checkbox);
        checkLayout->setAlignment(Qt::AlignCenter);
        checkLayout->setContentsMargins(0, 0, 0, 0);
        m_resultsTable->setCellWidget(row, 0, checkWidget);

        // --- BULLETPROOF MANUAL TRUNCATION ---
        QString fullPath = f.fullPath.isEmpty() ? f.name : f.fullPath;
        QString displayPath = fullPath;

        // Change 60 to whatever number fits your column width best
        const int maxLength = 60;
        if (displayPath.length() > maxLength) {
            // "..." + the last 60 characters (ensures extension is kept)
            displayPath = "..." + displayPath.right(maxLength);
        }

        auto *nameItem = new QTableWidgetItem(displayPath);

        // Show the real, un-cut path when hovering
        nameItem->setToolTip(fullPath);
        // -------------------------------------

        if (!f.recoverable) nameItem->setForeground(QColor("#3d5347"));
        m_resultsTable->setItem(row, 1, nameItem);

        double kb = f.size / 1024.0;
        m_resultsTable->setItem(row, 2, new QTableWidgetItem(QString::number(kb, 'f', 1) + " KB"));

        QString modStr = f.modifiedTime.isValid() ? f.modifiedTime.toLocalTime().toString("MMM d, yyyy hh:mm") : "-";
        m_resultsTable->setItem(row, 3, new QTableWidgetItem(modStr));

        if (!f.recoverable) checkbox->setEnabled(false);
    }
}

void DriveRecoveryDialog::onSelectAllToggled(bool checked) {
    for (int row = 0; row < m_resultsTable->rowCount(); row++) {
        auto *widget = m_resultsTable->cellWidget(row, 0);
        if (!widget) continue;
        auto *checkbox = widget->findChild<QCheckBox*>();
        if (checkbox && checkbox->isEnabled()) checkbox->setChecked(checked);
    }
}

void DriveRecoveryDialog::onRecoverSelected() {
    QList<quint64> selected;
    for (int row = 0; row < m_resultsTable->rowCount(); row++) {
        auto *widget = m_resultsTable->cellWidget(row, 0);
        if (!widget) continue;
        auto *checkbox = widget->findChild<QCheckBox*>();
        if (checkbox && checkbox->isChecked()) {
            selected.append(checkbox->property("mftRecordNumber").toULongLong());
        }
    }

    if (selected.isEmpty()) {
        QMessageBox::information(this, tr("Nothing Selected"), tr("Check at least one file to recover first."));
        return;
    }

    QString letter = selectedDriveLetter();
#ifdef Q_OS_WIN
    QString devicePath = QString("\\\\.\\%1:").arg(letter);
#else
    QString devicePath = m_driveCombo->currentData().toString();
#endif

    m_recoverPending = selected.size();
    m_recoverSucceeded = 0;
    m_recoverButton->setEnabled(false);
    m_recoverButton->setText(tr("RECOVERING..."));

    for (quint64 mftRecord : selected) {
        // Find that row's display name for a sensible destination filename.
        QString baseName = QString("recovered_%1").arg(mftRecord);
        for (int row = 0; row < m_resultsTable->rowCount(); row++) {
            auto *widget = m_resultsTable->cellWidget(row, 0);
            auto *checkbox = widget ? widget->findChild<QCheckBox*>() : nullptr;
            if (checkbox && checkbox->property("mftRecordNumber").toULongLong() == mftRecord) {
                QString path = m_resultsTable->item(row, 1)->text();
                baseName = QFileInfo(path).fileName();
                break;
            }
        }
        QString destPath = m_destinationDir + "/" + baseName;
        QMetaObject::invokeMethod(m_ntfsWorker, "recoverFile", Qt::QueuedConnection,
                                  Q_ARG(QString, devicePath), Q_ARG(quint64, mftRecord), Q_ARG(QString, destPath));
    }
}

void DriveRecoveryDialog::onRecoverFinished(bool success, const QString &message) {
    Q_UNUSED(message);
    m_recoverPending--;
    if (success) m_recoverSucceeded++;

    if (m_recoverPending <= 0) {
        m_recoverButton->setEnabled(true);
        m_recoverButton->setText(tr("RECOVER SELECTED"));
        QMessageBox::information(this, tr("Recovery Complete"),
            tr("%1 file(s) recovered to:\n%2").arg(m_recoverSucceeded).arg(m_destinationDir));
    }
}

void DriveRecoveryDialog::onTryDeepScan() {
    if (!validateDestination()) return;
    m_destinationDir = m_destinationEdit->text();

    QString letter = selectedDriveLetter();
#ifdef Q_OS_WIN
    if (letter.isEmpty()) {
        QMessageBox::warning(this, tr("Invalid Drive"), tr("Could not determine the drive letter to scan."));
        return;
    }
    QString devicePath = QString("\\\\.\\%1:").arg(letter);
#else
    QString devicePath = m_driveCombo->currentData().toString();
#endif

    m_stack->setCurrentIndex(3);
    m_deepScanStatusLabel->setText(tr("Starting deep scan..."));
    QMetaObject::invokeMethod(m_photorecWorker, "runRecovery", Qt::QueuedConnection,
                              Q_ARG(QString, devicePath), Q_ARG(QString, m_destinationDir));
}

void DriveRecoveryDialog::onCancelDeepScan() {
    m_photorecWorker->cancel();
    m_stack->setCurrentIndex(2);
}

void DriveRecoveryDialog::onDeepScanStatus(const QString &status) {
    m_deepScanStatusLabel->setText(status);
}

void DriveRecoveryDialog::onDeepScanFinished(int fileCount, const QString &destinationDir) {
    m_deepScanResultLabel->setText(
        tr("Found %1 file(s). They're saved with generic names since Deep Scan "
           "recovers based on content, not the original file system records.\n\n%2")
            .arg(fileCount).arg(destinationDir));
    m_stack->setCurrentIndex(4);
}

void DriveRecoveryDialog::onDeepScanError(const QString &message) {
    QMessageBox::warning(this, tr("Deep Scan Error"), message);
    m_stack->setCurrentIndex(2);
}

void DriveRecoveryDialog::onStatsUpdated(const RecoveryStats &stats)
{
    // Update numeric labels
    m_statFilesLabel->setText(QString::number(stats.totalFiles));
    m_statSizeLabel->setText(QString("%1 MB").arg(stats.totalSize / (1024.0 * 1024.0), 0, 'f', 1));
    m_statSpeedLabel->setText(QString("%1 files/s").arg(stats.speedFilesPerSec, 0, 'f', 1));

    // Elapsed time
    int secs = stats.elapsedMs / 1000;
    int hours = secs / 3600;
    int mins = (secs % 3600) / 60;
    int secsRem = secs % 60;
    m_statTimeLabel->setText(QString("%1:%2:%3")
                                 .arg(hours, 2, 10, QChar('0'))
                                 .arg(mins, 2, 10, QChar('0'))
                                 .arg(secsRem, 2, 10, QChar('0')));

    // Active folder
    m_statFolderLabel->setText(stats.currentFolder.isEmpty() ? tr("Waiting...") : stats.currentFolder);

    // Update file types list (sort by count descending)
    QMap<QString, int> sortedTypes = stats.fileTypeCounts;
    QStringList keys = sortedTypes.keys();
    std::sort(keys.begin(), keys.end(), [&](const QString &a, const QString &b) {
        return sortedTypes[a] > sortedTypes[b];
    });

    m_fileTypeList->clear();
    for (const QString &ext : keys) {
        int count = sortedTypes[ext];
        double pct = (stats.totalFiles > 0) ? (count * 100.0 / stats.totalFiles) : 0;
        QString itemText = QString("%1  (%2 files, %3%)")
                               .arg(ext, -10)
                               .arg(count, 5)
                               .arg(pct, 0, 'f', 1);
        m_fileTypeList->addItem(itemText);
    }
}

void DriveRecoveryDialog::onFileRecovered(const QString &filePath)
{
    // Add to live feed (show last few)
    QListWidgetItem *item = new QListWidgetItem(filePath);
    m_fileFeedList->insertItem(0, item);
    // Keep only last 20 items
    while (m_fileFeedList->count() > 20)
        delete m_fileFeedList->takeItem(m_fileFeedList->count() - 1);
}
