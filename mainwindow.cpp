#include "mainwindow.h"
#include <QWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QFrame>
#include <QFile>
#include <QTextStream>
#include <QDateTime>
#include <QDir>
#include <QStorageInfo>
#include <QFileDialog>
#include <QMessageBox>
#include <QHeaderView>
#include <QFontMetrics>
#include <QCoreApplication>
#include <QFileInfo>
#include <QStandardPaths>
#include <QSettings>
#include <QSystemTrayIcon>
#include <QMenu>
#include <QAction>
#include <QCloseEvent>
#include <QIcon>
#include <QLocalSocket>
#include <QJsonObject>
#include <QJsonDocument>
#include <QComboBox>
#include <QApplication>
#include "startupmanagerdialog.h"
#include "drivediagnosticsdialog.h"
#include "systemrepairdialog.h"
#include "driverbackupandinstalldialog.h"
#include "junkcleanerdialog.h"
#include "driverecoverydialog.h"
#include "langsettings.h"

#ifdef Q_OS_WIN
#include <windows.h>
#include <tlhelp32.h>
#endif

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    // Prevent app from quitting when the last window is hidden
    qApp->setQuitOnLastWindowClosed(false);

    setupUi();
    setupTrayIcon(); // Initialize the tray icon
    startWorkerThread();

    m_quarantineEntries = QuarantineManager::loadIndex();
    refreshQuarantineTable();
}

MainWindow::~MainWindow() {
    m_workerThread.quit();
    m_workerThread.wait();
}

void MainWindow::setupUi() {
    setWindowTitle(tr("TrueShield"));
    resize(960, 560);

    auto *central = new QWidget(this);
    setCentralWidget(central);

    auto *root = new QHBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    root->addWidget(buildSidebar());

    m_stack = new QStackedWidget();
    m_stack->addWidget(buildScanPage());       // index 0
    m_stack->addWidget(buildQuarantinePage());  // index 1
    m_stack->addWidget(buildToolsPage());       // index 2
    m_stack->addWidget(buildSettingsPage());    // index 3
    root->addWidget(m_stack, 1);

    connect(m_navScan, &QPushButton::clicked, this, [this] { m_stack->setCurrentIndex(0); });
    connect(m_navQuarantine, &QPushButton::clicked, this, [this] { m_stack->setCurrentIndex(1); });
    connect(m_navTools, &QPushButton::clicked, this, [this] { m_stack->setCurrentIndex(2); });
    connect(m_navSettings, &QPushButton::clicked, this, [this] { m_stack->setCurrentIndex(3); });

    // ---- Load stylesheet ----
    QFile styleFile(":/style.qss");
    if (!styleFile.exists()) {
        styleFile.setFileName("style.qss"); // dev fallback: next to the binary
    }
    if (styleFile.open(QFile::ReadOnly | QFile::Text)) {
        QTextStream stream(&styleFile);
        setStyleSheet(stream.readAll());
    }
}

QWidget *MainWindow::buildSidebar() {
    auto *sidebar = new QFrame();
    sidebar->setObjectName("sidebar");
    sidebar->setFixedWidth(180);

    auto *layout = new QVBoxLayout(sidebar);
    layout->setContentsMargins(16, 24, 16, 24);
    layout->setSpacing(6);

    auto *brand = new QLabel("TRUESHIELD");
    brand->setObjectName("brandTitle");
    brand->setWordWrap(true);
    layout->addWidget(brand);

    auto *subtitle = new QLabel(tr("Protection dashboard"));
    subtitle->setObjectName("brandSubtitle");
    subtitle->setWordWrap(true);
    layout->addWidget(subtitle);

    layout->addSpacing(24);

    m_navScan = new QPushButton(tr("SCAN"));
    m_navQuarantine = new QPushButton(tr("QUARANTINE"));
    m_navTools = new QPushButton(tr("TOOLS"));
    m_navSettings = new QPushButton(tr("SETTINGS"));

    for (auto *btn : {m_navScan, m_navQuarantine, m_navTools, m_navSettings}) {
        btn->setObjectName("navButton");
        btn->setCheckable(true);
        btn->setCursor(Qt::PointingHandCursor);
        layout->addWidget(btn);
    }

    auto *navGroup = new QButtonGroup(this);
    navGroup->setExclusive(true);
    navGroup->addButton(m_navScan);
    navGroup->addButton(m_navQuarantine);
    navGroup->addButton(m_navTools);
    navGroup->addButton(m_navSettings);
    m_navScan->setChecked(true);

    layout->addStretch();
    return sidebar;
}

QWidget *MainWindow::buildScanPage() {
    auto *page = new QWidget();
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(24, 24, 24, 24);
    layout->setSpacing(18);

    // ---- Top control row: Start / Pause / Stop, always visible ----
    auto *controlRow = new QHBoxLayout();
    m_startButton = new QPushButton(tr("START SCAN"));
    m_pauseResumeButton = new QPushButton(tr("PAUSE"));
    m_stopButton = new QPushButton(tr("STOP"));

    m_startButton->setObjectName("scanButton");
    m_pauseResumeButton->setObjectName("controlButton");
    m_stopButton->setObjectName("controlButtonDanger");

    for (auto *btn : {m_startButton, m_pauseResumeButton, m_stopButton}) {
        btn->setCursor(Qt::PointingHandCursor);
    }
    m_pauseResumeButton->setEnabled(false);
    m_stopButton->setEnabled(false);

    controlRow->addWidget(m_startButton);
    controlRow->addWidget(m_pauseResumeButton);
    controlRow->addWidget(m_stopButton);
    controlRow->addStretch();
    layout->addLayout(controlRow);

    // ---- Content: gauge card + activity card ----
    auto *contentRow = new QHBoxLayout();
    contentRow->setSpacing(18);

    auto *gaugeCard = new QFrame();
    gaugeCard->setObjectName("card");
    auto *gaugeLayout = new QVBoxLayout(gaugeCard);
    gaugeLayout->setAlignment(Qt::AlignCenter);
    gaugeLayout->setSpacing(14);

    m_gauge = new ScanGauge();
    gaugeLayout->addWidget(m_gauge, 0, Qt::AlignCenter);

    m_statusLabel = new QLabel(tr("Ready to scan"));
    m_statusLabel->setObjectName("statusLabel");
    m_statusLabel->setAlignment(Qt::AlignCenter);
    m_statusLabel->setWordWrap(true);
    gaugeLayout->addWidget(m_statusLabel);

    contentRow->addWidget(gaugeCard, 1);

    auto *logCard = new QFrame();
    logCard->setObjectName("card");
    auto *logLayout = new QVBoxLayout(logCard);

    auto *logTitle = new QLabel(tr("SCAN ACTIVITY"));
    logTitle->setObjectName("cardTitle");
    logLayout->addWidget(logTitle);

    m_logTable = new QTableWidget(0, 3);
    m_logTable->setObjectName("logTable");
    m_logTable->setHorizontalHeaderLabels({tr("File"), tr("Result"), tr("Threat")});
    m_logTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_logTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_logTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_logTable->verticalHeader()->setVisible(false);
    m_logTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_logTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    logLayout->addWidget(m_logTable);

    contentRow->addWidget(logCard, 2);
    layout->addLayout(contentRow);

    connect(m_startButton, &QPushButton::clicked, this, &MainWindow::onStartScanClicked);
    connect(m_stopButton, &QPushButton::clicked, this, &MainWindow::onStopClicked);
    connect(m_pauseResumeButton, &QPushButton::clicked, this, &MainWindow::onPauseResumeClicked);

    return page;
}

QWidget *MainWindow::buildSettingsPage() {
    auto *page = new QWidget();
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(24, 24, 24, 24);
    layout->setSpacing(18);
    layout->setAlignment(Qt::AlignTop);

    auto *heading = new QLabel(tr("SCAN SETTINGS"));
    heading->setObjectName("pageHeading");
    layout->addWidget(heading);

    // ---- Language selector ----
    auto *langCard = new QFrame();
    langCard->setObjectName("card");
    auto *langLayout = new QVBoxLayout(langCard);

    auto *langTitle = new QLabel(tr("LANGUAGE / LANGUE"));
    langTitle->setObjectName("cardTitle");
    langLayout->addWidget(langTitle);

    auto *m_langCombo = new QComboBox();
    m_langCombo->setObjectName("controlCombo");
    m_langCombo->addItem("English", "en");
    m_langCombo->addItem("Français", "fr");

    // Load saved language and set active dropdown option
    QString currentLang = loadOrCreateLangSetting();
    int initialIndex = (currentLang == "fr") ? 1 : 0;
    m_langCombo->setCurrentIndex(initialIndex);

    langLayout->addWidget(m_langCombo);

    auto *langHint = new QLabel(tr("Language selection will take full effect after restarting TrueShield."));
    langHint->setObjectName("hintLabel");
    langHint->setWordWrap(true);
    langLayout->addWidget(langHint);

    layout->addWidget(langCard);

    // ---- Scan mode ----
    auto *modeCard = new QFrame();
    modeCard->setObjectName("card");
    auto *modeLayout = new QVBoxLayout(modeCard);

    auto *modeTitle = new QLabel(tr("SCAN MODE"));
    modeTitle->setObjectName("cardTitle");
    modeLayout->addWidget(modeTitle);

    m_quickRadio = new QRadioButton(tr("Quick Scan\nDownloads • Desktop • Documents • Running Processes • Startup Apps • Registry • Installed Apps • Temporary Files"));
    m_fullRadio = new QRadioButton(tr("Full Scan  —  every drive on this system"));
    m_customRadio = new QRadioButton(tr("Custom Scan  —  a folder or file you choose"));
    m_quickRadio->setChecked(true);

    m_modeGroup = new QButtonGroup(this);
    m_modeGroup->addButton(m_quickRadio);
    m_modeGroup->addButton(m_fullRadio);
    m_modeGroup->addButton(m_customRadio);

    modeLayout->addWidget(m_quickRadio);
    modeLayout->addWidget(m_fullRadio);
    modeLayout->addWidget(m_customRadio);

    auto *customPathRow = new QHBoxLayout();
    m_customPathButton = new QPushButton(tr("CHOOSE FOLDER / FILE..."));
    m_customPathButton->setObjectName("controlButton");
    m_customPathButton->setCursor(Qt::PointingHandCursor);
    m_customPathLabel = new QLabel(tr("No path chosen yet"));
    m_customPathLabel->setObjectName("hintLabel");
    m_customPathLabel->setWordWrap(true);
    customPathRow->addWidget(m_customPathButton);
    customPathRow->addWidget(m_customPathLabel, 1);
    modeLayout->addLayout(customPathRow);

    layout->addWidget(modeCard);

    // ---- Extensions filter ----
    auto *extCard = new QFrame();
    extCard->setObjectName("card");
    auto *extLayout = new QVBoxLayout(extCard);

    auto *extTitle = new QLabel(tr("FILE TYPES TO SCAN (comma separated)"));
    extTitle->setObjectName("cardTitle");
    extLayout->addWidget(extTitle);

    m_extensionsEdit = new QLineEdit("exe,dll,bat,ps1");
    m_extensionsEdit->setObjectName("extensionsEdit");
    m_extensionsEdit->setPlaceholderText(tr("e.g. exe,dll,bat,ps1  (leave empty to scan every file)"));
    extLayout->addWidget(m_extensionsEdit);

    auto *extHint = new QLabel(tr("Suggested additions: scr, com, vbs, js, jar, msi, cmd, hta, sys, lnk"));
    extHint->setObjectName("hintLabel");
    extHint->setWordWrap(true);
    extLayout->addWidget(extHint);

    layout->addWidget(extCard);

    // ---- Connections ----
    connect(m_customPathButton, &QPushButton::clicked, this, &MainWindow::onChooseCustomPath);

    connect(m_langCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [m_langCombo](int index) {
        QString selectedLang = m_langCombo->itemData(index).toString();
        saveLangSetting(selectedLang);
    });

    return page;
}

QWidget *MainWindow::buildQuarantinePage() {
    auto *page = new QWidget();
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(24, 24, 24, 24);
    layout->setSpacing(18);

    auto *heading = new QLabel(tr("QUARANTINE"));
    heading->setObjectName("pageHeading");
    layout->addWidget(heading);

    auto *hint = new QLabel(
        tr("Files flagged during a scan are listed here. Delete removes the "
           "file from disk permanently. Dismiss just clears it from this list "
           "without touching the file.")
        );
    hint->setObjectName("hintLabel");
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto *card = new QFrame();
    card->setObjectName("card");
    auto *cardLayout = new QVBoxLayout(card);

    m_quarantineTable = new QTableWidget(0, 4);
    m_quarantineTable->setObjectName("logTable");
    m_quarantineTable->setHorizontalHeaderLabels({tr("File"), tr("Threat"), tr("Found"), tr("Actions")});
    m_quarantineTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_quarantineTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_quarantineTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_quarantineTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_quarantineTable->verticalHeader()->setVisible(false);
    m_quarantineTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    cardLayout->addWidget(m_quarantineTable);

    layout->addWidget(card);
    return page;
}

QWidget *MainWindow::buildToolsPage() {
    auto *page = new QWidget();
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(24, 24, 24, 24);
    layout->setSpacing(18);
    layout->setAlignment(Qt::AlignTop);

    auto *heading = new QLabel(tr("TOOLS"));
    heading->setObjectName("pageHeading");
    layout->addWidget(heading);

    auto *hint = new QLabel(tr("Utilities beyond scanning. Tap a tile to open it."));
    hint->setObjectName("hintLabel");
    layout->addWidget(hint);

    auto *grid = new QGridLayout();
    grid->setSpacing(16);

    struct ToolDef { QString title; QString desc; QString glyph; };
    QList<ToolDef> tools = {
        {tr("Startup Manager"), tr("See and control what launches at login"), "🚀"},
        {tr("Drive Diagnostics"), tr("Check storage health and free space"), "💾"},
        {tr("Junk Cleaner"), tr("Clean temporary files and free up storage"), "🧹"},
        {tr("Windows Driver"), tr("Backup and install windows drivers"), "⚙"},
        {tr("System Repair"), tr("Diagnose and Repair your windows system"), "🔧"},
        {tr("File Recovery"), tr("Recover deleted files from your drives"), "🗂"}
    };

    for (int i = 0; i < tools.size(); i++) {
        const ToolDef &tool = tools[i];

        auto *card = new ClickableCard();
        card->setObjectName("toolCard");
        card->setFixedSize(180, 150);

        auto *cardLayout = new QVBoxLayout(card);
        cardLayout->setContentsMargins(10, 12, 10, 12);
        cardLayout->setAlignment(Qt::AlignCenter);
        cardLayout->setSpacing(6);

        card->setStyleSheet(
            "QWidget#toolCard {"
            "    border: 2px solid green;"
            "    border-radius: 10px;"
            "}"
            "QWidget#toolCard > * {"
            "    border: none;"  // Remove borders from all direct children
            "}"
            );

        // Emoji / Glyph Label (Bigger Font Size)
        auto *glyphLabel = new QLabel(tool.glyph);
        glyphLabel->setObjectName("toolCardGlyph");
        glyphLabel->setAlignment(Qt::AlignCenter);
        glyphLabel->setStyleSheet("font-size: 32px;"); // Sets emoji to a prominent size
        cardLayout->addWidget(glyphLabel);

        // Title Label
        auto *titleLabel = new QLabel(tool.title);
        titleLabel->setObjectName("toolCardTitle");
        titleLabel->setAlignment(Qt::AlignCenter);
        titleLabel->setWordWrap(true);
        cardLayout->addWidget(titleLabel);

        // Description Label
        auto *descLabel = new QLabel(tool.desc);
        descLabel->setObjectName("toolCardDesc");
        descLabel->setAlignment(Qt::AlignCenter);
        descLabel->setWordWrap(true);
        cardLayout->addWidget(descLabel);

        QString title = tool.title;
        connect(card, &ClickableCard::clicked, this, [this, title] {
            if (title == tr("Startup Manager")) {
                StartupManagerDialog dlg(this);
                dlg.exec();
            } else if (title == tr("Drive Diagnostics")) {
                DriveDiagnosticsDialog dlg(this);
                dlg.exec();
            } else if (title == tr("System Repair")) {
                SystemRepairDialog dlg(this);
                dlg.exec();
            } else if (title == tr("Windows Driver")) {
                DriverBackupAndInstallDialog dlg(this);
                dlg.exec();
            } else if (title == tr("Junk Cleaner")) {
                JunkCleanerDialog dlg(this);
                dlg.exec();
            } else if (title == tr("File Recovery")) {
                DriveRecoveryDialog dlg(this);
                dlg.exec();
            } else {
                QMessageBox::information(this, title, tr("This tool is coming in a future update."));
            }
        });

        grid->addWidget(card, i / 3, i % 3);
    }

    layout->addLayout(grid);
    layout->addStretch();
    return page;
}

void MainWindow::closeEvent(QCloseEvent *event) {
    // If the tray icon is available, hide the window instead of closing the app
    if (m_trayIcon->isVisible()) {
        hide();
        event->ignore(); // Prevents the window from actually being destroyed
    } else {
        event->accept(); // Normal exit if tray isn't working
    }
}

void MainWindow::setupTrayIcon() {
    m_trayIconMenu = new QMenu(this);

    // QMenu is a top-level popup for rendering purposes -- it does NOT
    // inherit the stylesheet set on the main window, even though it's
    // logically parented to it here. Style it directly instead, or hover
    // highlighting never actually applies.
    m_trayIconMenu->setStyleSheet(
        "QMenu {"
        "    background-color: #0e1512;"
        "    border: 1px solid #1c2b22;"
        "    color: #cfe8d6;"
        "    padding: 4px;"
        "}"
        "QMenu::item {"
        "    padding: 6px 24px;"
        "    background-color: transparent;"
        "    border-radius: 4px;"
        "}"
        "QMenu::item:selected {"         /* ":selected" = currently hovered/highlighted */
        "    background-color: #5fd97a;"
        "    color: #0a0e0c;"
        "}"
        "QMenu::item:disabled {"
        "    color: #3d5347;"
        "}"
        "QMenu::separator {"
        "    height: 1px;"
        "    background-color: #1c2b22;"
        "    margin: 4px 8px;"
        "}"
        );

    // 1. Show TrueShield
    QAction *showAction = new QAction(tr("Show TrueShield"), this);
    connect(showAction, &QAction::triggered, this, [this]() {
        showNormal();
        activateWindow();
        raise();
    });

    // 2. Hide TrueShield
    QAction *hideAction = new QAction(tr("Hide TrueShield"), this);
    connect(hideAction, &QAction::triggered, this, &MainWindow::hide);

    // 3. Toggle Protection (Enable/Disable)
    QAction *toggleAction = new QAction(tr("Disable protection"), this);
    connect(toggleAction, &QAction::triggered, this, [this, toggleAction]() {
        bool isEnabling = (toggleAction->text() == tr("Enable protection"));

        if (!isEnabling) {
            // --- DISABLE LOGIC ---
            QMessageBox::StandardButton reply = QMessageBox::warning(
                this, tr("Disable Protection"),
                tr("Are you sure you want to disable real-time protection? Your system will be vulnerable."),
                QMessageBox::Yes | QMessageBox::No
                );

            if (reply == QMessageBox::Yes) {
                QLocalSocket *socket = new QLocalSocket(this);
                socket->connectToServer("TrueShield_IPC"); // Must match ServiceIPC.cpp

                if (socket->waitForConnected(2000)) {
                    // Format as JSON payload expected by ServiceIPC
                    QJsonObject cmd;
                    cmd["command"] = "DISABLE_PROTECTION";

                    QByteArray data = QJsonDocument(cmd).toJson(QJsonDocument::Compact) + "\n";
                    socket->write(data);
                    socket->waitForBytesWritten(1000);
                    socket->disconnectFromServer();

                    QMessageBox::information(this, tr("Protection Disabled"), tr("Real-time protection has been disabled."));
                    toggleAction->setText(tr("Enable protection"));
                } else {
                    QMessageBox::critical(this, tr("Communication Error"), tr("Could not communicate with the TrueShield background service."));
                }
                socket->deleteLater();
            }
        } else {
            // --- ENABLE LOGIC ---
            QLocalSocket *socket = new QLocalSocket(this);
            socket->connectToServer("TrueShield_IPC"); // Must match ServiceIPC.cpp

            if (socket->waitForConnected(2000)) {
                // Format as JSON payload expected by ServiceIPC
                QJsonObject cmd;
                cmd["command"] = "ENABLE_PROTECTION";

                QByteArray data = QJsonDocument(cmd).toJson(QJsonDocument::Compact) + "\n";
                socket->write(data);
                socket->waitForBytesWritten(1000);
                socket->disconnectFromServer();

                QMessageBox::information(this, tr("Protection Enabled"), tr("Real-time protection is now active."));
                toggleAction->setText(tr("Disable protection"));
            } else {
                QMessageBox::critical(this, tr("Communication Error"), tr("Could not communicate with the TrueShield background service."));
            }
            socket->deleteLater();
        }
    });

    // 4. About
    QAction *aboutAction = new QAction(tr("About"), this);
    connect(aboutAction, &QAction::triggered, this, [this]() {
        QMessageBox::about(this, tr("About TrueShield"),
                           tr("TrueShield Antivirus\n\n"
                              "A lightweight and powerful protection tool designed to keep your system safe from modern threats.\n\n"
                              "Created by vyixor."));
    });

    // 5. Exit
    QAction *exitAction = new QAction(tr("Exit TrueShield"), this);
    connect(exitAction, &QAction::triggered, qApp, &QCoreApplication::quit);

    // Assemble the menu
    m_trayIconMenu->addAction(showAction);
    m_trayIconMenu->addAction(hideAction);
    m_trayIconMenu->addSeparator();
    m_trayIconMenu->addAction(toggleAction); // Added the new toggle action here
    m_trayIconMenu->addSeparator();
    m_trayIconMenu->addAction(aboutAction);
    m_trayIconMenu->addAction(exitAction);

    // Setup the Tray Icon itself
    m_trayIcon = new QSystemTrayIcon(this);

    // Set the icon
    QIcon appIcon(":/icons/TrueShield.ico");
    if (appIcon.isNull()) {
        appIcon = QIcon(QCoreApplication::applicationDirPath() + "/TrueShield.ico");
    }

    m_trayIcon->setIcon(appIcon);
    m_trayIcon->setContextMenu(m_trayIconMenu);
    m_trayIcon->setToolTip(tr("TrueShield Antivirus"));
    m_trayIcon->show();

    // Double-click the tray icon to open the main window
    connect(m_trayIcon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::DoubleClick) {
            showNormal();
            activateWindow();
            raise();
        }
    });
}

void MainWindow::startWorkerThread() {
    m_worker = new ScanWorker();
    m_worker->moveToThread(&m_workerThread);

    connect(m_worker, &ScanWorker::progressChanged, this, &MainWindow::onProgressChanged);
    connect(m_worker, &ScanWorker::fileScanned, this, &MainWindow::onFileScanned);
    connect(m_worker, &ScanWorker::scanFinished, this, &MainWindow::onScanFinished);
    connect(m_worker, &ScanWorker::engineError, this, &MainWindow::onEngineError);
    connect(m_worker, &ScanWorker::statusChanged, this, &MainWindow::onStatusChanged);

    m_workerThread.start();
}

void MainWindow::setButtonsEnabled(bool enabled) {
    m_startButton->setEnabled(enabled);
    m_pauseResumeButton->setEnabled(!enabled);
    m_stopButton->setEnabled(!enabled);
}


//helper 1
QStringList getRunningProcessPaths()
{
    QStringList paths;
#ifdef Q_OS_WIN
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) return paths;

    PROCESSENTRY32W pe32;
    pe32.dwSize = sizeof(PROCESSENTRY32W);

    if (Process32FirstW(hSnap, &pe32)) {
        do {
            if (pe32.th32ProcessID == 0) continue; // Skip System Idle Process

            HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe32.th32ProcessID);
            if (hProcess) {
                wchar_t path[MAX_PATH];
                DWORD size = MAX_PATH;
                if (QueryFullProcessImageNameW(hProcess, 0, path, &size)) {
                    QString exePath = QString::fromWCharArray(path);
                    if (!paths.contains(exePath, Qt::CaseInsensitive)) {
                        paths << exePath;
                    }
                }
                CloseHandle(hProcess);
            }
        } while (Process32NextW(hSnap, &pe32));
    }
    CloseHandle(hSnap);
#endif
    return paths;
}

//helper 2


QStringList getRegistryStartupPaths()
{
    QStringList paths;

    // 1. Define all the Run/RunOnce keys
    QStringList runKeys = {
        "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run",
        "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce",
        "HKEY_LOCAL_MACHINE\\Software\\Microsoft\\Windows\\CurrentVersion\\Run",
        "HKEY_LOCAL_MACHINE\\Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce",
        "HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Run",
        "HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\RunOnce"
    };

    for (const QString &keyPath : runKeys) {
        QSettings settings(keyPath, QSettings::NativeFormat);
        for (const QString &key : settings.allKeys()) {
            QString value = settings.value(key).toString();

            // Clean up the path (remove quotes)
            value.remove('\"');

            // Strip arguments by isolating the executable name
            int exeIndex = value.indexOf(".exe", 0, Qt::CaseInsensitive);
            if (exeIndex != -1) {
                value = value.left(exeIndex + 4);
            }

            if (!value.isEmpty() && !paths.contains(value, Qt::CaseInsensitive)) {
                paths << value;
            }
        }
    }

    // 2. Check Winlogon
    QSettings winlogon("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon", QSettings::NativeFormat);

    QString shell = winlogon.value("Shell").toString();
    if (!shell.isEmpty() && !paths.contains(shell, Qt::CaseInsensitive)) {
        paths << shell;
    }

    QString userinit = winlogon.value("Userinit").toString();
    // Userinit usually ends with a trailing comma (e.g., "C:\Windows\system32\userinit.exe,")
    userinit.remove(",");
    if (!userinit.isEmpty() && !paths.contains(userinit, Qt::CaseInsensitive)) {
        paths << userinit;
    }

    return paths;
}


QStringList MainWindow::currentScanTargets() {
    if (m_quickRadio->isChecked()) {
        QStringList quickPaths;

        // 1. Standard User Folders
        quickPaths << QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        quickPaths << QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
        quickPaths << QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);

        // 2. Temporary Files
        quickPaths << QDir::tempPath();
        quickPaths << "C:/Windows/Temp";

        // 3. Startup Apps (Standard Folder Locations)
        quickPaths << QDir::homePath() + "/AppData/Roaming/Microsoft/Windows/Start Menu/Programs/Startup";
        quickPaths << "C:/ProgramData/Microsoft/Windows/Start Menu/Programs/StartUp";

        // 4. Installed Apps
        quickPaths << "C:/Program Files";
        quickPaths << "C:/Program Files (x86)";
        quickPaths << QDir::homePath() + "/AppData/Local/Programs";

        // 5. Dynamic Process Paths
        quickPaths << getRunningProcessPaths();

        // 6. Dynamic Registry Paths
        quickPaths << getRegistryStartupPaths();

        // Clean up any empty strings and duplicates
        quickPaths.removeAll("");
        quickPaths.removeDuplicates();

        return quickPaths; // This now contains purely valid, scannable file & folder paths!
    }

    if (m_fullRadio->isChecked()) {
        auto confirm = QMessageBox::question(this, tr("Full System Scan"),
                                             tr("A full scan checks every drive on this system and can take a "
                                                "long time depending on how much is stored. Continue?"));
        if (confirm != QMessageBox::Yes) return {};

        QStringList targets;
        for (const QStorageInfo &drive : QStorageInfo::mountedVolumes()) {
            if (drive.isValid() && drive.isReady()) targets << drive.rootPath();
        }
        return targets;
    }

    // Custom
    if (m_customPath.isEmpty()) {
        QMessageBox::information(this, tr("Choose a location"),
                                 tr("Pick a folder or file in Settings before running a Custom Scan."));
        return {};
    }
    return {m_customPath};
}

void MainWindow::onChooseCustomPath() {

    auto choice = QMessageBox::question(this, tr("Custom Scan Location"),
                                        tr("Scan a folder, or a single file?\n\nYes = choose a folder\nNo = choose a file"),
                                        QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
    if (choice == QMessageBox::Cancel) return;

    QString picked = (choice == QMessageBox::Yes)
                         ? QFileDialog::getExistingDirectory(this, tr("Choose a folder to scan"))
                         : QFileDialog::getOpenFileName(this, tr("Choose a file to scan"));

    if (picked.isEmpty()) return;
    m_customPath = picked;
    m_customPathLabel->setText(picked);
    m_customRadio->setChecked(true);
}

void MainWindow::onStartScanClicked() {
    QStringList targets = currentScanTargets();
    if (targets.isEmpty()) return;

    m_isScanning = true;
    m_isPaused = false;
    m_pauseResumeButton->setText(tr("PAUSE"));
    setButtonsEnabled(false);
    m_logTable->setRowCount(0);
    m_gauge->setColor(QColor("#5fd97a"));
    m_gauge->setProgress(0);
    m_gauge->setStatusText(tr("SCANNING"));

    QString exeDir = QCoreApplication::applicationDirPath();
    QString clamscanPath = exeDir + "/cav/clamscan.exe";

    QMetaObject::invokeMethod(m_worker, "setClamscanPath", Qt::QueuedConnection,
                              Q_ARG(QString, clamscanPath));

    QStringList extensions;
    QString extText = m_extensionsEdit->text().trimmed();
    if (!extText.isEmpty()) {
        for (const QString &ext : extText.split(',', Qt::SkipEmptyParts)) {
            QString cleaned = ext.trimmed();
            if (cleaned.startsWith('.')) cleaned = cleaned.mid(1);
            if (!cleaned.isEmpty()) extensions << cleaned;
        }
    }
    QMetaObject::invokeMethod(m_worker, "setExtensions", Qt::QueuedConnection,
                              Q_ARG(QStringList, extensions));

    QMetaObject::invokeMethod(m_worker, "runScan", Qt::QueuedConnection,
                              Q_ARG(QStringList, targets));
}

void MainWindow::onStopClicked() {
    m_worker->requestStop(); // direct call -- see note in scanworker.h on why
    m_statusLabel->setText(tr("Stopping..."));
}

void MainWindow::onPauseResumeClicked() {
    if (!m_isPaused) {
        m_isPaused = true;
        m_pauseResumeButton->setText(tr("RESUME"));
        m_worker->requestPause(); // direct call -- see note in scanworker.h
    } else {
        m_isPaused = false;
        m_pauseResumeButton->setText(tr("PAUSE"));
        m_worker->requestResume(); // direct call -- see note in scanworker.h
    }
}

void MainWindow::onProgressChanged(int percent) {
    m_gauge->setProgress(percent);
}

void MainWindow::onStatusChanged(const QString &status) {
    m_statusLabel->setText(status);
}

void MainWindow::onFileScanned(const QString &filename, bool suspicious, const QString &threatName) {
    int row = m_logTable->rowCount();
    m_logTable->insertRow(row);

    // Long paths get elided from the left ("...der/file.exe") so the
    // filename -- the part people actually care about -- stays visible.
    // Full path is always available on hover via the tooltip.
    QFontMetrics fm(m_logTable->font());
    QString displayPath = fm.elidedText(filename, Qt::ElideLeft, 320);

    auto *fileItem = new QTableWidgetItem(displayPath);
    fileItem->setToolTip(filename);
    auto *resultItem = new QTableWidgetItem(suspicious ? tr("FLAGGED") : tr("OK"));
    auto *threatItem = new QTableWidgetItem(suspicious ? threatName : "-");

    if (suspicious) {
        resultItem->setForeground(QColor("#e8524a"));
        threatItem->setForeground(QColor("#e8524a"));
        fileItem->setForeground(QColor("#e8524a"));

        DetectionRecord rec{filename, threatName, QDateTime::currentDateTime().toString("MMM d, hh:mm")};
        m_detections.append(rec);
    } else {
        resultItem->setForeground(QColor("#5fd97a"));
    }

    m_logTable->setItem(row, 0, fileItem);
    m_logTable->setItem(row, 1, resultItem);
    m_logTable->setItem(row, 2, threatItem);
    m_logTable->scrollToBottom();

    if (suspicious) refreshQuarantineTable();
}



//i will add scan with trueshield antivirus to the contextmenu this will handle it
void MainWindow::triggerRightClickScan(const QString &path)
{
    // 1. BUSY GUARD: Do not scan if one is already ongoing
    if (m_isScanning) {
        QMessageBox::warning(this, tr("Scan in Progress"),
                             tr("A scan is currently running. Please wait for it to finish before starting a new one."));
        return;
    }

    // 2. Set the custom path behind the scenes
    m_customPath = path;

    // 3. Update the UI to reflect this choice
    if (m_customPathLabel) {
        m_customPathLabel->setText(path);
    }
    if (m_customRadio) {
        m_customRadio->setChecked(true); // Select the Custom Scan radio button
    }

    // 4. Switch the UI view to the main Scan Page (Index 0)
    if (m_stack) {
        m_stack->setCurrentIndex(0);
    }
    if (m_navScan) {
        m_navScan->setChecked(true);
    }

    // 5. Fire the scan!
    onStartScanClicked();
}


void MainWindow::refreshQuarantineTable() {
    m_quarantineTable->setRowCount(0);
    m_quarantineTable->verticalHeader()->setDefaultSectionSize(44); // room for labeled buttons

    // ---- Section 1: freshly flagged, not yet acted on ----
    for (const DetectionRecord &rec : m_detections) {
        int row = m_quarantineTable->rowCount();
        m_quarantineTable->insertRow(row);

        QString shortName = QFileInfo(rec.filePath).fileName();
        auto *fileItem = new QTableWidgetItem(shortName);
        fileItem->setToolTip(rec.filePath);

        m_quarantineTable->setItem(row, 0, fileItem);
        m_quarantineTable->setItem(row, 1, new QTableWidgetItem(rec.threatName));
        m_quarantineTable->setItem(row, 2, new QTableWidgetItem(rec.foundAt));

        auto *actionsWidget = new QWidget();
        auto *actionsLayout = new QHBoxLayout(actionsWidget);
        actionsLayout->setContentsMargins(4, 4, 4, 4);
        actionsLayout->setSpacing(6);

        auto *quarantineBtn = new QPushButton(tr("QUARANTINE"));
        auto *removeBtn = new QPushButton(tr("REMOVE"));

        quarantineBtn->setStyleSheet(
            "QPushButton {"
            "    width: 90px;"
            "    border-radius: 5px;"
            "    padding: 0px;"
            "}"
            );

        removeBtn->setStyleSheet(
            "QPushButton {"
            "    width: 90px;"
            "    border-radius: 5px;"
            "    padding: 0px;"
            "}"
            );

        quarantineBtn->setObjectName("controlButton");
        removeBtn->setObjectName("controlButtonDanger");
        quarantineBtn->setCursor(Qt::PointingHandCursor);
        removeBtn->setCursor(Qt::PointingHandCursor);
        quarantineBtn->setMinimumHeight(30);
        removeBtn->setMinimumHeight(30);

        QString path = rec.filePath; // captured by value -- immune to row reordering
        connect(quarantineBtn, &QPushButton::clicked, this, [this, path] { onQuarantinePending(path); });
        connect(removeBtn, &QPushButton::clicked, this, [this, path] { onRemovePending(path); });

        actionsLayout->addWidget(quarantineBtn);
        actionsLayout->addWidget(removeBtn);
        m_quarantineTable->setCellWidget(row, 3, actionsWidget);
    }

    // ---- Section 2: already isolated in the quarantine folder ----
    for (const QuarantineEntry &entry : m_quarantineEntries) {
        int row = m_quarantineTable->rowCount();
        m_quarantineTable->insertRow(row);

        auto *fileItem = new QTableWidgetItem(entry.filename);
        fileItem->setToolTip(entry.originalPath);

        m_quarantineTable->setItem(row, 0, fileItem);
        m_quarantineTable->setItem(row, 1, new QTableWidgetItem(entry.threatName));
        m_quarantineTable->setItem(row, 2, new QTableWidgetItem(entry.quarantinedAt));

        auto *actionsWidget = new QWidget();
        auto *actionsLayout = new QHBoxLayout(actionsWidget);
        actionsLayout->setContentsMargins(4, 4, 4, 4);
        actionsLayout->setSpacing(6);

        auto *restoreBtn = new QPushButton(tr("RESTORE"));
        auto *deleteBtn = new QPushButton(tr("DELETE"));

        restoreBtn->setStyleSheet(
         "QPushButton {"
         "    width: 85px;"
         "    border-radius: 5px;"
         "    padding: 0px;"
         "}"
        );

        deleteBtn->setStyleSheet(
         "QPushButton {"
         "    width: 85px;"
         "    border-radius: 5px;"
         "    padding: 0px;"
         "}"
        );

        restoreBtn->setObjectName("controlButton");
        deleteBtn->setObjectName("controlButtonDanger");
        restoreBtn->setCursor(Qt::PointingHandCursor);
        deleteBtn->setCursor(Qt::PointingHandCursor);
        restoreBtn->setMinimumHeight(30);
        deleteBtn->setMinimumHeight(30);

        QString qpath = entry.quarantinePath;
        connect(restoreBtn, &QPushButton::clicked, this, [this, qpath] { onRestoreQuarantined(qpath); });
        connect(deleteBtn, &QPushButton::clicked, this, [this, qpath] { onDeleteQuarantined(qpath); });

        actionsLayout->addWidget(restoreBtn);
        actionsLayout->addWidget(deleteBtn);
        m_quarantineTable->setCellWidget(row, 3, actionsWidget);
    }
}

void MainWindow::onQuarantinePending(const QString &filePath) {
    DetectionRecord rec;
    bool found = false;
    for (const DetectionRecord &r : m_detections) {
        if (r.filePath == filePath) { rec = r; found = true; break; }
    }
    if (!found) return;

    // If something is actively running from this exact path, close it
    // (and any child processes it spawned) before we try to move the
    // file -- otherwise the move/rename would fail while it's locked.
    QString closedMsg = QuarantineManager::closeProcessTreeForPath(filePath);

    QuarantineEntry entry;
    QString error;
    if (!QuarantineManager::quarantineFile(filePath, rec.threatName, entry, error)) {
        QMessageBox::warning(this, tr("Quarantine Failed"), error);
        return;
    }

    m_detections.removeIf([&](const DetectionRecord &r) { return r.filePath == filePath; });
    m_quarantineEntries.append(entry);
    refreshQuarantineTable();

    if (!closedMsg.isEmpty()) {
        m_statusLabel->setText(closedMsg + tr(" File isolated."));
    }
}

void MainWindow::onRemovePending(const QString &filePath) {
    // Just drops it from this list -- the file itself is left untouched.
    m_detections.removeIf([&](const DetectionRecord &r) { return r.filePath == filePath; });
    refreshQuarantineTable();
}

void MainWindow::onRestoreQuarantined(const QString &quarantinePath) {
    QuarantineEntry entry;
    bool found = false;
    for (const QuarantineEntry &e : m_quarantineEntries) {
        if (e.quarantinePath == quarantinePath) { entry = e; found = true; break; }
    }
    if (!found) return;

    QString error;
    if (!QuarantineManager::restoreFile(entry, error)) {
        QMessageBox::warning(this, tr("Restore Failed"), error);
        return;
    }

    m_quarantineEntries.removeIf([&](const QuarantineEntry &e) { return e.quarantinePath == quarantinePath; });
    refreshQuarantineTable();
}

void MainWindow::onDeleteQuarantined(const QString &quarantinePath) {
    QuarantineEntry entry;
    bool found = false;
    for (const QuarantineEntry &e : m_quarantineEntries) {
        if (e.quarantinePath == quarantinePath) { entry = e; found = true; break; }
    }
    if (!found) return;

    auto confirm = QMessageBox::warning(this, tr("Delete File"),
                                        tr("Permanently delete this quarantined file?\n\n%1").arg(entry.filename),
                                        QMessageBox::Yes | QMessageBox::Cancel);
    if (confirm != QMessageBox::Yes) return;

    QString error;
    if (!QuarantineManager::deleteQuarantinedFile(entry, error)) {
        QMessageBox::warning(this, tr("Delete Failed"), error);
        return;
    }

    m_quarantineEntries.removeIf([&](const QuarantineEntry &e) { return e.quarantinePath == quarantinePath; });
    refreshQuarantineTable();
}

void MainWindow::onScanFinished(int threatsFound) {
    m_isScanning = false;
    m_isPaused = false;
    m_pauseResumeButton->setText(tr("PAUSE"));
    setButtonsEnabled(true);
    m_gauge->setStatusText(threatsFound > 0 ? tr("THREATS FOUND") : tr("PROTECTED"));
    m_gauge->setColor(threatsFound > 0 ? QColor("#e8524a") : QColor("#5fd97a"));
    m_statusLabel->setText(threatsFound > 0
                               ? tr("%1 item(s) need attention").arg(threatsFound)
                               : tr("No threats found"));
}

void MainWindow::onEngineError(const QString &message) {
    m_isScanning = false;
    m_isPaused = false;
    m_pauseResumeButton->setText(tr("PAUSE"));
    setButtonsEnabled(true);
    m_gauge->setStatusText(tr("ERROR"));
    m_statusLabel->setText(message);
    QMessageBox::warning(this, tr("Scan Engine Error"), message);
}
