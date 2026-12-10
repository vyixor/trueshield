#include "junkcleanerdialog.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QFileInfo>
#include <QDir>
#include <QDirIterator>
#include <QMessageBox>
#include <QDateTime>
#include <QDebug>
#include <QApplication>
#include <QPushButton>
#include <QLabel>
#include <QProgressBar>
#include <QCheckBox>
#include <QButtonGroup>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QScrollArea>
#include <QFrame>
#include <QIcon>
#include <QMenu>
#include <QToolTip>
#include <QTimer>
#include <QMetaObject>
#include <QRegularExpression>
#include <QLocale>

#ifdef Q_OS_WIN
#include <windows.h>
#include <shlobj.h>
#endif

// ---------- JunkScanWorker ----------
class JunkScanWorker : public QObject
{
    Q_OBJECT
public:
    explicit JunkScanWorker(const QList<QPair<QString, QString>> &items, QObject *parent = nullptr)
        : QObject(parent), m_items(items) {}

public slots:
    void scan()
    {
        m_cancelled = false;
        QMap<QString, qint64> sizes;
        qint64 total = 0;
        int processed = 0;
        int totalItems = m_items.size();

        for (const auto &pair : m_items) {
            if (m_cancelled) break;
            const QString &path = pair.first;
            const QString &display = pair.second;

            qint64 size = 0;
            QFileInfo info(path);
            int fileThrottleCount = 0;

            if (info.isFile()) {
                size = info.size();
            } else if (info.isDir()) {
                QDirIterator it(path,
                                QDir::Files | QDir::Hidden | QDir::System | QDir::NoSymLinks | QDir::NoDotAndDotDot,
                                QDirIterator::Subdirectories);

                while (it.hasNext()) {
                    if (m_cancelled) break;
                    it.next();
                    QFileInfo f = it.fileInfo();

                    if (f.isFile() && !f.isSymLink()) {
                        size += f.size();
                    }

                    fileThrottleCount++;
                    if (fileThrottleCount % 50 == 0) {
                        QString filePath = f.filePath();
                        if (filePath.length() > 55) {
                            filePath = "..." + filePath.right(52);
                        }
                        int percent = (processed * 100) / totalItems;
                        emit progress(percent, QString("Scanning: %1").arg(filePath));
                    }
                }
            }

            sizes[path] = size;
            total += size;
            processed++;

            int percent = (processed * 100) / totalItems;
            emit progress(percent, QString("Finished checking %1").arg(display));
            QThread::msleep(10);
        }

        if (!m_cancelled) {
            emit finished(sizes, total);
        }
    }

    void cancel() { m_cancelled = true; }

signals:
    void progress(int percent, const QString &status);
    void finished(const QMap<QString, qint64> &sizes, qint64 total);
    void error(const QString &message);

private:
    QList<QPair<QString, QString>> m_items;
    bool m_cancelled = false;
};



// ---------- JunkCleanWorker ----------
class JunkCleanWorker : public QObject
{
    Q_OBJECT
public:
    explicit JunkCleanWorker(const QList<QPair<QString, QString>> &items, QObject *parent = nullptr)
        : QObject(parent), m_items(items) {}

public slots:
    void clean()
    {
        qint64 freed = 0;
        int skipped = 0;
        int totalItems = m_items.size();
        int processed = 0;

        for (const auto &pair : m_items) {
            if (m_cancelled) break;
            const QString &path = pair.first;
            const QString &display = pair.second;

            QFileInfo info(path);
            if (info.isFile()) {
                qint64 fSize = info.size();
                if (QFile::remove(path)) {
                    freed += fSize;
                } else {
                    skipped++;
                }
            } else if (info.isDir()) {
                QDirIterator it(path,
                                QDir::Files | QDir::Hidden | QDir::System | QDir::NoSymLinks | QDir::NoDotAndDotDot,
                                QDirIterator::Subdirectories);

                int fileThrottleCount = 0;
                while (it.hasNext()) {
                    if (m_cancelled) break;
                    it.next();
                    QFileInfo f = it.fileInfo();

                    if (f.isFile() && !f.isSymLink()) {
                        QString filePath = f.absoluteFilePath();
                        qint64 fSize = f.size();

                        if (QFile::remove(filePath)) {
                            freed += fSize;
                        } else {
                            skipped++;
                        }

                        fileThrottleCount++;
                        // Throttle progress updates to every 20 files for smooth UI performance
                        if (fileThrottleCount % 20 == 0) {
                            QString displayPath = filePath;
                            if (displayPath.length() > 55) {
                                displayPath = "..." + displayPath.right(52);
                            }
                            int percent = (processed * 100) / totalItems;
                            emit progress(percent, QString("Cleaning: %1").arg(displayPath));
                        }
                    }
                }
            }

            processed++;
            int percent = (processed * 100) / totalItems;
            emit progress(percent, QString("Finished cleaning %1").arg(display));
            QThread::msleep(10);
        }

        if (!m_cancelled) {
            emit finished(freed, skipped);
        }
    }

    void cancel() { m_cancelled = true; }

signals:
    void progress(int percent, const QString &status);
    void finished(qint64 freed, int skipped);
    void error(const QString &message);

private:
    QList<QPair<QString, QString>> m_items;
    bool m_cancelled = false;
};

// ---------- JunkCleanerDialog ----------
JunkCleanerDialog::JunkCleanerDialog(QWidget *parent)
    : TaskDialog(parent), m_scanThread(nullptr), m_scanWorker(nullptr)
{
    setWindowTitle(tr("Junk Cleaner"));
    resize(800, 650);
    setupUi();
    populateTree();

    m_isAdmin = isAdmin();
    if (!m_isAdmin) {
        m_adminBadge->setText(tr("⚠️ NOT ADMIN – Some items disabled"));
        m_adminBadge->setStyleSheet("color: #e8524a; font-weight: bold; background: #2a1a1a; padding: 4px 12px; border-radius: 4px;");
        QTreeWidgetItemIterator it(m_treeWidget);
        while (*it) {
            QTreeWidgetItem *item = *it;
            if (item->parent()) {
                bool needsAdmin = item->data(0, Qt::UserRole + 1).toBool();
                if (needsAdmin) {
                    item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
                    item->setCheckState(0, Qt::Unchecked);
                    item->setText(0, item->text(0) + tr(" (requires admin)"));
                    item->setForeground(0, QColor("#6f8a7a"));
                }
            }
            ++it;
        }
    } else {
        m_adminBadge->setText(tr("🛡️ Elevated Admin Mode"));
        m_adminBadge->setStyleSheet("color: #5fd97a; font-weight: bold; background: #0e1a12; padding: 4px 12px; border-radius: 4px;");
    }

    updateTotalLabel();
    m_scanTimeLabel->setText(tr("Last scanned: never"));
}

JunkCleanerDialog::~JunkCleanerDialog()
{
    if (m_scanWorker) {
        m_scanWorker->cancel();
        m_scanThread->quit();
        m_scanThread->wait();
        delete m_scanWorker;
        delete m_scanThread;
    }
}

void JunkCleanerDialog::setupUi()
{
    QVBoxLayout *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(20, 20, 20, 20);
    mainLayout->setSpacing(15);

    QHBoxLayout *headerLayout = new QHBoxLayout();
    QLabel *titleLabel = new QLabel(tr("Junk Cleaner"), this);
    titleLabel->setObjectName("pageHeading");
    headerLayout->addWidget(titleLabel);
    headerLayout->addStretch();

    m_adminBadge = new QLabel(this);
    m_adminBadge->setObjectName("statusLabel");
    headerLayout->addWidget(m_adminBadge);
    mainLayout->addLayout(headerLayout);

    QFrame *summaryCard = new QFrame(this);
    summaryCard->setObjectName("card");
    QHBoxLayout *summaryLayout = new QHBoxLayout(summaryCard);

    QVBoxLayout *leftSummary = new QVBoxLayout();
    QLabel *totalLabelTitle = new QLabel(tr("TOTAL CLEANABLE SPACE"), this);
    totalLabelTitle->setObjectName("cardTitle");
    leftSummary->addWidget(totalLabelTitle);

    m_totalLabel = new QLabel("0 B", this);
    m_totalLabel->setStyleSheet("font-size: 28px; font-weight: bold; color: #5fd97a;");
    leftSummary->addWidget(m_totalLabel);

    m_scanTimeLabel = new QLabel(tr("Last scanned: never"), this);
    m_scanTimeLabel->setObjectName("hintLabel");
    leftSummary->addWidget(m_scanTimeLabel);

    summaryLayout->addLayout(leftSummary, 1);

    QVBoxLayout *rightSummary = new QVBoxLayout();
    rightSummary->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_cleanButton = new QPushButton(tr("🧹 CLEAN SELECTED (0 B)"), this);
    m_cleanButton->setObjectName("scanButton");
    m_cleanButton->setEnabled(false);
    rightSummary->addWidget(m_cleanButton);

    m_scanButton = new QPushButton(tr("🔄 SCAN AGAIN"), this);
    m_scanButton->setObjectName("controlButton");
    rightSummary->addWidget(m_scanButton);

    summaryLayout->addLayout(rightSummary);
    mainLayout->addWidget(summaryCard);

    m_progressBar = new QProgressBar(this);
    m_progressBar->setRange(0, 100);
    m_progressBar->setValue(0);
    m_progressBar->setVisible(false);
    mainLayout->addWidget(m_progressBar);

    m_statusLabel = new QLabel("", this);
    m_statusLabel->setObjectName("statusLabel");
    m_statusLabel->setVisible(false);
    mainLayout->addWidget(m_statusLabel);

    m_treeWidget = new QTreeWidget(this);
    m_treeWidget->setObjectName("logTable");
    m_treeWidget->setHeaderLabels({tr("Categories"), tr("Size")});
    m_treeWidget->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_treeWidget->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_treeWidget->setIndentation(20);
    m_treeWidget->setSelectionMode(QAbstractItemView::NoSelection);
    m_treeWidget->setStyleSheet(
        "QTreeWidget::item { padding: 4px; border: none; }"
        "QTreeWidget::item:selected { background-color: transparent; }"
        );
    mainLayout->addWidget(m_treeWidget);

    QHBoxLayout *bottomLayout = new QHBoxLayout();
    QLabel *presetLabel = new QLabel(tr("Selection:"), this);
    presetLabel->setObjectName("statusLabel");
    bottomLayout->addWidget(presetLabel);

    QPushButton *safeBtn = new QPushButton(tr("Safe"), this);
    safeBtn->setObjectName("controlButton");
    QPushButton *allBtn = new QPushButton(tr("All"), this);
    allBtn->setObjectName("controlButton");
    QPushButton *noneBtn = new QPushButton(tr("None"), this);
    noneBtn->setObjectName("controlButton");

    bottomLayout->addWidget(safeBtn);
    bottomLayout->addWidget(allBtn);
    bottomLayout->addWidget(noneBtn);
    bottomLayout->addStretch();

    m_selectionStatusLabel = new QLabel(tr("Selected: 0 items"), this);
    m_selectionStatusLabel->setObjectName("hintLabel");
    bottomLayout->addWidget(m_selectionStatusLabel);

    mainLayout->addLayout(bottomLayout);

    connect(m_scanButton, &QPushButton::clicked, this, &JunkCleanerDialog::onScanClicked);
    connect(m_cleanButton, &QPushButton::clicked, this, &JunkCleanerDialog::onCleanClicked);
    connect(safeBtn, &QPushButton::clicked, [this]() { onPresetClicked("safe"); });
    connect(allBtn, &QPushButton::clicked, [this]() { onPresetClicked("all"); });
    connect(noneBtn, &QPushButton::clicked, [this]() { onPresetClicked("none"); });
    connect(m_treeWidget, &QTreeWidget::itemChanged, this, &JunkCleanerDialog::onItemChanged);
}

bool JunkCleanerDialog::isAdmin() const
{
#ifdef Q_OS_WIN
    return IsUserAnAdmin();
#else
    return (geteuid() == 0);
#endif
}

void JunkCleanerDialog::populateTree()
{
    struct ItemDef {
        QString name;
        QString path;
        bool admin;
        bool caution;
    };

    QList<QPair<QString, QList<ItemDef>>> categories;
    categories << qMakePair(QString(tr("SYSTEM CLEANUP")), QList<ItemDef>{
                                                           {tr("System Temporary Files"), "C:/Windows/Temp", true, false},
                                                           {tr("Windows Update Cache"), "C:/Windows/SoftwareDistribution/Download", true, false},
                                                           {tr("Windows.old (Rollback Data)"), "C:/Windows.old", true, true},
                                                           {tr("Prefetch Files & Logs"), "C:/Windows/Prefetch", true, false},
                                                           {tr("Windows Error Reporting (WER)"), "C:/ProgramData/Microsoft/Windows/WER", true, false}
                                                       });

    // ---------------------------------------------------------
    // DYNAMIC USER & APPLICATION CACHE (Scans all User Temp dirs)
    // ---------------------------------------------------------
    QList<ItemDef> userCacheItems;
    QDir usersDir("C:/Users");
    QFileInfoList userFolders = usersDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);

    for (const QFileInfo &folder : userFolders) {
        QString folderName = folder.fileName();

        // Skip non-interactive/system profile folders
        if (folderName.contains("Public", Qt::CaseInsensitive) ||
            folderName.contains("Default", Qt::CaseInsensitive) ||
            folderName.contains("All Users", Qt::CaseInsensitive)) {
            continue;
        }

        QString userTemp = QDir::cleanPath(folder.absoluteFilePath() + "/AppData/Local/Temp");
        if (QDir(userTemp).exists()) {
            userCacheItems.append({
                tr("User Temp (%1)").arg(folderName),
                userTemp,
                false,
                false
            });
        }
    }

    userCacheItems.append({
        tr("Thumbnail & Explorer Cache"),
        QDir::homePath() + "/AppData/Local/Microsoft/Windows/Explorer",
        false,
        false
    });

    categories << qMakePair(QString(tr("USER & APPLICATION CACHE")), userCacheItems);

    categories << qMakePair(QString(tr("BROWSER CACHES")), QList<ItemDef>{
                                                           {tr("Google Chrome Cache"), QDir::homePath() + "/AppData/Local/Google/Chrome/User Data/Default/Cache", false, false},
                                                           {tr("Microsoft Edge Cache"), QDir::homePath() + "/AppData/Local/Microsoft/Edge/User Data/Default/Cache", false, false},
                                                           {tr("Mozilla Firefox Cache"), QDir::homePath() + "/AppData/Local/Mozilla/Firefox/Profiles", false, false}
                                                       });

    // ---------------------------------------------------------
    // DYNAMIC RECYCLE BIN (Scans all connected hard drives)
    // ---------------------------------------------------------
    QList<ItemDef> recycleBinItems;
    for (const QFileInfo &drive : QDir::drives()) {
        QString rbPath = drive.absolutePath() + "$Recycle.Bin";

        if (QFileInfo::exists(rbPath)) {
            QString driveLetter = drive.absolutePath().remove("/");
            recycleBinItems.append({tr("Recycle Bin (%1)").arg(driveLetter), rbPath, false, false});
        }
    }
    categories << qMakePair(QString(tr("RECYCLE BIN")), recycleBinItems);

    for (const auto &cat : categories) {
        QTreeWidgetItem *catItem = new QTreeWidgetItem(m_treeWidget);
        catItem->setText(0, "📁 " + cat.first);
        catItem->setFlags(catItem->flags() | Qt::ItemIsUserCheckable);
        catItem->setCheckState(0, Qt::Unchecked);
        catItem->setData(0, Qt::UserRole, "category");
        m_treeWidget->addTopLevelItem(catItem);

        for (const auto &item : cat.second) {
            QTreeWidgetItem *child = new QTreeWidgetItem(catItem);
            child->setText(0, "    " + item.name);
            child->setFlags(child->flags() | Qt::ItemIsUserCheckable);
            child->setCheckState(0, Qt::Unchecked);
            child->setData(0, Qt::UserRole, item.path);
            child->setData(0, Qt::UserRole + 1, item.admin);
            child->setData(0, Qt::UserRole + 2, item.caution);

            if (item.admin) child->setText(0, child->text(0) + " [🛡️]");
            if (item.caution) child->setText(0, child->text(0) + tr(" [⚠️ Caution]"));

            catItem->addChild(child);
        }
        catItem->setExpanded(true);
    }
}

QString JunkCleanerDialog::getItemPath(QTreeWidgetItem *item) const
{
    return item->data(0, Qt::UserRole).toString();
}

// ---------- Slots ----------
void JunkCleanerDialog::onScanClicked()
{
    if (m_isScanning) return;

    QList<QPair<QString, QString>> items;
    QTreeWidgetItemIterator it(m_treeWidget);
    while (*it) {
        QTreeWidgetItem *item = *it;
        if (item->parent()) {
            QString path = getItemPath(item);
            if (!path.isEmpty()) {
                QString display = item->text(0);
                display.remove(QRegularExpression("\\s*\\[.*?\\]"));
                items << qMakePair(path, display);
            }
        }
        ++it;
    }

    if (items.isEmpty()) {
        QMessageBox::information(this, tr("No Items"), tr("No cleanup items found."));
        return;
    }

    m_isScanning = true;
    setUiEnabled(false);
    m_progressBar->setVisible(true);
    m_progressBar->setValue(0);
    m_statusLabel->setVisible(true);
    m_statusLabel->setText(tr("Initializing scan..."));

    // Create self-contained thread and worker (safely cleans itself up when finished)
    QThread *scanThread = new QThread(this);
    JunkScanWorker *scanWorker = new JunkScanWorker(items);
    scanWorker->moveToThread(scanThread);

    connect(scanThread, &QThread::started, scanWorker, &JunkScanWorker::scan);
    connect(scanWorker, &JunkScanWorker::progress, this, &JunkCleanerDialog::onScanProgress);

    connect(scanWorker, &JunkScanWorker::finished, this, [this, scanWorker, scanThread](const QMap<QString, qint64> &sizes, qint64 total) {
        onScanFinished(sizes, total);
        scanThread->quit();
        scanThread->wait();
        delete scanWorker;
        delete scanThread;
    });

    connect(scanWorker, &JunkScanWorker::error, this, [this, scanWorker, scanThread](const QString &errorMsg) {
        onScanError(errorMsg);
        scanThread->quit();
        scanThread->wait();
        delete scanWorker;
        delete scanThread;
    });

    scanThread->start();
}

void JunkCleanerDialog::onScanProgress(int percent, const QString &status)
{
    m_progressBar->setValue(percent);
    m_statusLabel->setText(status);
}

void JunkCleanerDialog::onScanFinished(const QMap<QString, qint64> &sizes, qint64 total)
{
    m_isScanning = false;
    setUiEnabled(true);
    m_progressBar->setVisible(false);
    m_statusLabel->setVisible(false);

    m_itemSizes = sizes;
    m_totalCleanable = total;
    m_lastScanTime = QDateTime::currentDateTime();

    QTreeWidgetItemIterator it(m_treeWidget);
    while (*it) {
        QTreeWidgetItem *item = *it;
        if (item->parent()) {
            QString path = getItemPath(item);
            if (m_itemSizes.contains(path)) {
                qint64 size = m_itemSizes[path];
                item->setText(1, QLocale().formattedDataSize(size));
            } else {
                item->setText(1, "0 B");
            }
        }
        ++it;
    }

    updateTotalLabel();
    m_scanTimeLabel->setText(tr("Last scanned: ") + m_lastScanTime.toString("hh:mm:ss"));
    m_scanButton->setText(tr("🔄 RESCAN"));
}

void JunkCleanerDialog::onScanError(const QString &error)
{
    m_isScanning = false;
    setUiEnabled(true);
    m_progressBar->setVisible(false);
    m_statusLabel->setVisible(false);
    QMessageBox::warning(this, tr("Scan Error"), error);
}

void JunkCleanerDialog::onCleanClicked()
{
    if (m_isCleaning) return;

    QList<QPair<QString, QString>> itemsToClean;
    QStringList riskyPaths;

    QTreeWidgetItemIterator it(m_treeWidget);
    while (*it) {
        QTreeWidgetItem *item = *it;
        if (item->parent() && item->checkState(0) == Qt::Checked) {
            QString path = getItemPath(item);
            if (!path.isEmpty()) {
                QString display = item->text(0);
                display.remove(QRegularExpression("\\s*\\[.*?\\]"));
                itemsToClean << qMakePair(path, display.trimmed());

                bool caution = item->data(0, Qt::UserRole + 2).toBool();
                if (caution) {
                    riskyPaths << path;
                }
            }
        }
        ++it;
    }

    if (itemsToClean.isEmpty()) {
        QMessageBox::information(this, tr("Nothing Selected"), tr("Please select items to clean."));
        return;
    }

    if (!riskyPaths.isEmpty()) {
        QMessageBox confirmBox;
        confirmBox.setWindowTitle(tr("⚠️ Caution: Risky Items Selected"));
        confirmBox.setIcon(QMessageBox::Warning);
        QString msg = tr("You have selected items that may be risky to delete:\n\n");
        for (const QString &path : riskyPaths) {
            msg += "• " + path + "\n";
        }
        msg += tr("\nAre you sure you want to delete these?");
        confirmBox.setText(msg);
        confirmBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
        confirmBox.setDefaultButton(QMessageBox::No);
        if (confirmBox.exec() != QMessageBox::Yes) {
            return;
        }
    }

    m_isCleaning = true;
    setUiEnabled(false);
    m_progressBar->setVisible(true);
    m_progressBar->setValue(0);
    m_statusLabel->setVisible(true);
    m_statusLabel->setText(tr("Initializing cleanup..."));

    QThread *cleanThread = new QThread(this);
    JunkCleanWorker *cleanWorker = new JunkCleanWorker(itemsToClean);
    cleanWorker->moveToThread(cleanThread);

    connect(cleanThread, &QThread::started, cleanWorker, &JunkCleanWorker::clean);

    connect(cleanWorker, &JunkCleanWorker::progress, this, [this](int percent, const QString &status) {
        m_progressBar->setValue(percent);
        m_statusLabel->setText(status);
    });

    connect(cleanWorker, &JunkCleanWorker::finished, this, [this, cleanWorker, cleanThread](qint64 freed, int skipped) {
        m_isCleaning = false;
        setUiEnabled(true);
        m_progressBar->setVisible(false);
        m_statusLabel->setVisible(false);
        QMessageBox::information(this, tr("Cleanup Complete"),
                                 tr("Successfully freed %1 of disk space.\n"
                                    "%2 locked/in-use files were safely skipped.")
                                     .arg(QLocale().formattedDataSize(freed))
                                     .arg(skipped));
        // Rescan to update file sizes after cleaning
        onScanClicked();
        cleanThread->quit();
        cleanThread->wait();
        delete cleanWorker;
        delete cleanThread;
    });

    connect(cleanWorker, &JunkCleanWorker::error, this, [this, cleanWorker, cleanThread](const QString &error) {
        m_isCleaning = false;
        setUiEnabled(true);
        m_progressBar->setVisible(false);
        m_statusLabel->setVisible(false);
        QMessageBox::critical(this, tr("Clean Error"), error);
        cleanThread->quit();
        cleanThread->wait();
        delete cleanWorker;
        delete cleanThread;
    });

    cleanThread->start();
}

// ---------------------------------------------------------------------------
//  PRESET CLICKED – FIXED INFINITE LOOP
// ---------------------------------------------------------------------------
void JunkCleanerDialog::onPresetClicked(const QString &preset)
{
    if (m_updating) return;

    // 1. Engage the lock
    m_updating = true;

    // 2. Disable UI updates during bulk change for performance
    m_treeWidget->setUpdatesEnabled(false);

    // 3. Set child states
    QTreeWidgetItemIterator it(m_treeWidget);
    while (*it) {
        QTreeWidgetItem *item = *it;

        if (item->parent()) {
            // Only process checkable items
            if (item->flags() & Qt::ItemIsUserCheckable) {

                bool needsAdmin = item->data(0, Qt::UserRole + 1).toBool();

                // Only process if it doesn't need admin, or if we ARE admin
                if (!needsAdmin || m_isAdmin) {
                    bool checked = false;
                    if (preset == "all") checked = true;
                    else if (preset == "none") checked = false;
                    else if (preset == "safe") {
                        bool caution = item->data(0, Qt::UserRole + 2).toBool();
                        checked = !caution;
                    }
                    item->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);
                }
            }
        }
        ++it;
    }

    // 4. Update parent tristate
    QTreeWidgetItemIterator it2(m_treeWidget);
    while (*it2) {
        QTreeWidgetItem *item = *it2;
        if (!item->parent()) {
            int checkedCount = 0;
            int total = item->childCount();
            for (int i = 0; i < total; ++i) {
                QTreeWidgetItem *child = item->child(i);
                if (child->flags() & Qt::ItemIsUserCheckable && child->checkState(0) == Qt::Checked) {
                    checkedCount++;
                }
            }
            Qt::CheckState state = Qt::Unchecked;
            if (checkedCount == total) state = Qt::Checked;
            else if (checkedCount > 0) state = Qt::PartiallyChecked;

            item->setCheckState(0, state);
        }
        ++it2;
    }

    // 5. Re-enable updates
    m_treeWidget->setUpdatesEnabled(true);

    // 6. Update totals
    updateTotalLabel();

    // 7. Release the lock
    m_updating = false;
}

// ---------------------------------------------------------------------------
//  ITEM CHANGED – FIXED RECURSION
// ---------------------------------------------------------------------------
void JunkCleanerDialog::onItemChanged(QTreeWidgetItem *item, int column)
{
    if (column != 0) return;

    // THE FIX: If we are already updating checkboxes via code, do nothing!
    if (m_updating) return;

    // Engage the lock
    m_updating = true;

    if (item->parent()) {
        // Child was clicked -> update the parent
        QTreeWidgetItem *parent = item->parent();
        int checkedCount = 0;
        int total = parent->childCount();
        for (int i = 0; i < total; ++i) {
            QTreeWidgetItem *child = parent->child(i);
            if (child->flags() & Qt::ItemIsUserCheckable && child->checkState(0) == Qt::Checked) {
                checkedCount++;
            }
        }
        Qt::CheckState state = Qt::Unchecked;
        if (checkedCount == total) state = Qt::Checked;
        else if (checkedCount > 0) state = Qt::PartiallyChecked;

        parent->setCheckState(0, state);
    } else {
        // Parent was clicked -> update all children
        Qt::CheckState state = item->checkState(0);
        for (int i = 0; i < item->childCount(); ++i) {
            QTreeWidgetItem *child = item->child(i);
            if (child->flags() & Qt::ItemIsUserCheckable) {
                child->setCheckState(0, state);
            }
        }
    }

    updateTotalLabel();

    // Release the lock
    m_updating = false;
}

void JunkCleanerDialog::updateTotalLabel()
{
    qint64 total = 0;
    int checkedCount = 0;
    int totalItems = 0;
    QTreeWidgetItemIterator it(m_treeWidget);
    while (*it) {
        QTreeWidgetItem *item = *it;
        if (item->parent()) {
            totalItems++;
            if (item->checkState(0) == Qt::Checked) {
                checkedCount++;
                QString path = getItemPath(item);
                if (m_itemSizes.contains(path)) {
                    total += m_itemSizes[path];
                }
            }
        }
        ++it;
    }

    m_totalLabel->setText(QLocale().formattedDataSize(total));
    m_cleanButton->setText(tr("🧹 CLEAN SELECTED (%1)").arg(QLocale().formattedDataSize(total)));
    m_cleanButton->setEnabled(total > 0 && !m_isScanning && !m_isCleaning);
    m_selectionStatusLabel->setText(tr("Selected: %1 of %2 items").arg(checkedCount).arg(totalItems));
}

void JunkCleanerDialog::setUiEnabled(bool enabled)
{
    m_scanButton->setEnabled(enabled);
    m_cleanButton->setEnabled(enabled && m_totalCleanable > 0);
    m_treeWidget->setEnabled(enabled);
}

#include "junkcleanerdialog.moc"