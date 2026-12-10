#include "drivediagnosticsdialog.h"
#include "chkdskdialog.h"
#include <QStorageInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QMessageBox>
#include <QScrollArea>

DriveDiagnosticsDialog::DriveDiagnosticsDialog(QWidget *parent) : TaskDialog(parent) {
    setWindowTitle(tr("Drive Diagnostics"));
    resize(600, 480);

    // 1. Create the main layout for the dialog itself
    auto *dialogLayout = new QVBoxLayout(this);
    dialogLayout->setContentsMargins(0, 0, 0, 0); // Remove margins so scroll area sits flush

    // 2. Create the Scroll Area
    auto *scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true); // Crucial: Allows the inner widget to expand
    scrollArea->setFrameShape(QFrame::NoFrame); // Cleaner look

    // 3. Create a Container Widget to hold your actual content
    auto *scrollContainer = new QWidget(scrollArea);

    // 4. Apply your original 'outer' layout to the CONTAINER, not the dialog ('this')
    auto *outer = new QVBoxLayout(scrollContainer);
    outer->setContentsMargins(20, 20, 20, 20);
    outer->setSpacing(14);

    auto *heading = new QLabel(tr("DRIVE DIAGNOSTICS"));
    heading->setObjectName("pageHeading");
    outer->addWidget(heading);

    auto *hint = new QLabel(
        tr("Storage capacity is read live. \"Run Health Check\" queries Windows' "
           "own disk health status. \"Repair\" runs chkdsk /r /x in the "
           "background -- this needs Administrator rights.")
        );
    hint->setObjectName("hintLabel");
    hint->setWordWrap(true);
    outer->addWidget(hint);

    m_listLayout = new QVBoxLayout();
    m_listLayout->setSpacing(12);
    outer->addLayout(m_listLayout);
    outer->addStretch();

    // 5. Assign the completely built container to the Scroll Area
    scrollArea->setWidget(scrollContainer);

    // 6. Add the Scroll Area to the dialog's main layout
    dialogLayout->addWidget(scrollArea);

    buildDriveList();
}

static QString formatBytes(qint64 bytes) {
    double gb = bytes / (1024.0 * 1024.0 * 1024.0);
    return QString::number(gb, 'f', 1) + " GB";
}

// "C:/" -> "C" -- what both PowerShell and chkdsk actually want.
static QString driveLetterFromRootPath(const QString &rootPath) {
    QString letter = rootPath;
    if (letter.size() >= 1 && letter.at(0).isLetter()) return QString(letter.at(0)).toUpper();
    return QString();
}

void DriveDiagnosticsDialog::buildDriveList() {
    for (const QStorageInfo &storage : QStorageInfo::mountedVolumes()) {
        if (!storage.isValid() || !storage.isReady()) continue;

        qint64 total = storage.bytesTotal();
        qint64 available = storage.bytesAvailable();
        qint64 used = total - available;
        if (total <= 0) continue;

        int usedPercent = static_cast<int>((used * 100) / total);

        auto *card = new QFrame();
        card->setObjectName("card");
        auto *cardLayout = new QVBoxLayout(card);

        auto *nameRow = new QHBoxLayout();
        QString label = storage.rootPath();
        if (!storage.name().isEmpty()) label += "  (" + storage.name() + ")";
        auto *nameLabel = new QLabel(label);
        nameLabel->setObjectName("cardTitle");
        nameRow->addWidget(nameLabel);
        nameRow->addStretch();
        auto *sizeLabel = new QLabel(formatBytes(used) + tr(" used of ") + formatBytes(total));
        sizeLabel->setObjectName("hintLabel");
        nameRow->addWidget(sizeLabel);
        cardLayout->addLayout(nameRow);

        auto *bar = new QProgressBar();
        bar->setRange(0, 100);
        bar->setValue(usedPercent);
        bar->setTextVisible(true);
        bar->setFormat(tr("%1% used").arg(usedPercent));
        if (usedPercent >= 90) {
            bar->setStyleSheet("QProgressBar::chunk { background-color: #e8524a; }");
        } else if (usedPercent >= 75) {
            bar->setStyleSheet("QProgressBar::chunk { background-color: #e8a33d; }");
        }
        cardLayout->addWidget(bar);

        auto *actionRow = new QHBoxLayout();
        auto *statusLabel = new QLabel(tr("Not checked yet"));
        statusLabel->setObjectName("hintLabel");
        auto *checkBtn = new QPushButton(tr("RUN HEALTH CHECK"));
        checkBtn->setObjectName("controlButton");
        checkBtn->setCursor(Qt::PointingHandCursor);
        auto *repairBtn = new QPushButton(tr("REPAIR"));
        repairBtn->setObjectName("controlButtonDanger");
        repairBtn->setCursor(Qt::PointingHandCursor);

        QString driveLetter = driveLetterFromRootPath(storage.rootPath());

        connect(checkBtn, &QPushButton::clicked, this, [this, driveLetter, statusLabel, checkBtn] {
            runHealthCheck(driveLetter, statusLabel, checkBtn);
        });
        connect(repairBtn, &QPushButton::clicked, this, [this, driveLetter] {
            openRepairDialog(driveLetter);
        });

        actionRow->addWidget(checkBtn);
        actionRow->addWidget(repairBtn);
        actionRow->addWidget(statusLabel, 1);
        cardLayout->addLayout(actionRow);

        m_listLayout->addWidget(card);
    }
}

void DriveDiagnosticsDialog::runHealthCheck(const QString &driveLetter, QLabel *statusLabel, QPushButton *btn) {
    btn->setEnabled(false);
    statusLabel->setText(tr("Checking..."));

    // Real disk health via Windows' own Storage Management PowerShell
    // module -- no bundled binary needed, and it reports genuine
    // HealthStatus (Healthy/Warning/Unhealthy) from the OS, not a guess
    // based on free space.
    auto *process = new QProcess(this);
    QString command = QString(
        "Get-Partition -DriveLetter %1 | Get-Disk | "
        "Select-Object HealthStatus,OperationalStatus,BusType | ConvertTo-Json -Compress"
    ).arg(driveLetter);

    connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
        [this, process, statusLabel, btn](int exitCode, QProcess::ExitStatus) {
            QString output = QString::fromLocal8Bit(process->readAllStandardOutput()).trimmed();
            process->deleteLater();

            if (exitCode != 0 || output.isEmpty()) {
                statusLabel->setText(tr("Could not read disk health from Windows."));
                btn->setEnabled(true);
                return;
            }

            QJsonDocument doc = QJsonDocument::fromJson(output.toUtf8());
            QJsonObject obj = doc.isObject() ? doc.object()
                : (doc.isArray() && !doc.array().isEmpty() ? doc.array().first().toObject() : QJsonObject());

            QString health = obj.value("HealthStatus").toString();
            QString media = obj.value("BusType").toString(); // Changed from MediaType to BusType

            QString verdict;
            if (health.compare("Healthy", Qt::CaseInsensitive) == 0) {
                verdict = tr("✓ Healthy (%1)").arg(media.isEmpty() ? tr("disk") : media);
            } else if (health.isEmpty()) {
                verdict = tr("Windows did not report a health status for this drive.");
            } else {
                verdict = tr("⚠ %1 -- consider running Repair or backing up soon.").arg(health);
            }
            statusLabel->setText(verdict);
            btn->setEnabled(true);
        });

    connect(process, &QProcess::errorOccurred, this, [this, process, statusLabel, btn, driveLetter](QProcess::ProcessError) {
        // PowerShell itself couldn't even start (e.g. not on PATH, or --
        // during local dev on non-Windows -- doesn't exist at all).
        process->deleteLater();

        QStorageInfo storage("/" + driveLetter);
        qint64 total = storage.bytesTotal();
        qint64 available = storage.bytesAvailable();
        int freePercent = total > 0 ? static_cast<int>((available * 100) / total) : 100;

        QString verdict = freePercent < 10
            ? tr("⚠ Low free space (fallback check -- full health data needs Windows).")
            : tr("Capacity looks fine (fallback check -- full health data needs Windows).");
        statusLabel->setText(verdict);
        btn->setEnabled(true);
    });

    process->start("powershell", {"-NoProfile", "-Command", command});
}

void DriveDiagnosticsDialog::openRepairDialog(const QString &driveLetter) {
    if (driveLetter.isEmpty()) {
        QMessageBox::warning(this, tr("Repair"), tr("Could not determine the drive letter for this volume."));
        return;
    }

    auto confirm = QMessageBox::question(this, tr("Repair Drive"),
        tr("Run chkdsk on drive %1: now? This needs Administrator rights, "
           "and may schedule the check for your next restart if this "
           "drive is currently in use.").arg(driveLetter));
    if (confirm != QMessageBox::Yes) return;

    ChkdskDialog dlg(driveLetter, this);
    dlg.exec();
}
