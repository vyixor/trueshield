#include "systemrepairdialog.h"

#include <QLabel>
#include <QPushButton>
#include <QProgressBar>
#include <QTextEdit>
#include <QCheckBox>
#include <QListWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QTextCursor>
#include <QDebug>
#include <QFileInfo>
#include <QPainter>
#include <QPen>

// ==================== CircularSpinner implementation ====================

CircularSpinner::CircularSpinner(QWidget *parent)
    : QWidget(parent), m_rotationTimer(new QTimer(this))
{
    setMinimumSize(160, 160);
    connect(m_rotationTimer, &QTimer::timeout, this, &CircularSpinner::rotate);
    m_rotationTimer->setInterval(50);
}

void CircularSpinner::setColor(const QColor &color)
{
    m_color = color;
    update();
}

void CircularSpinner::setStatusText(const QString &text)
{
    m_statusText = text;
    update();
}

void CircularSpinner::startSpinning()
{
    if (!m_spinning) {
        m_spinning = true;
        m_angle = 0;
        m_rotationTimer->start();
    }
}

void CircularSpinner::stopSpinning()
{
    if (m_spinning) {
        m_spinning = false;
        m_rotationTimer->stop();
        update();
    }
}

void CircularSpinner::rotate()
{
    m_angle = (m_angle + 10) % 360;
    update();
}

void CircularSpinner::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    int side = qMin(width(), height());
    QRectF bounds((width() - side) / 2.0, (height() - side) / 2.0, side, side);
    qreal penWidth = side * 0.08;
    QRectF ringRect = bounds.adjusted(penWidth / 2, penWidth / 2, -penWidth / 2, -penWidth / 2);

    QPen trackPen(QColor("#1c2b22"), penWidth, Qt::SolidLine, Qt::RoundCap);
    painter.setPen(trackPen);
    painter.drawArc(ringRect, 0, 360 * 16);

    QPen progressPen(m_color, penWidth, Qt::SolidLine, Qt::RoundCap);
    painter.setPen(progressPen);

    if (m_spinning) {
        int spanAngle = -270 * 16;
        int startAngle = (90 - m_angle) * 16;
        painter.drawArc(ringRect, startAngle, spanAngle);
    } else {
        painter.drawArc(ringRect, 0, 360 * 16);
    }

    painter.setPen(QColor("#cfe8d6"));
    QFont bigFont = painter.font();
    bigFont.setPointSize(side / 8);
    bigFont.setBold(true);
    painter.setFont(bigFont);
    QRectF percentRect = bounds.adjusted(0, -side * 0.08, 0, -side * 0.08);
    if (m_spinning)
        painter.drawText(percentRect, Qt::AlignCenter, "⟳");
    else
        painter.drawText(percentRect, Qt::AlignCenter, "✓");

    painter.setPen(QColor("#6f8a7a"));
    QFont smallFont = painter.font();
    smallFont.setPointSize(side / 16);
    smallFont.setBold(false);
    painter.setFont(smallFont);
    QRectF statusRect = bounds.adjusted(0, side * 0.18, 0, side * 0.18);
    painter.drawText(statusRect, Qt::AlignCenter, m_statusText);
}

// ==================== SystemRepairDialog implementation ====================

SystemRepairDialog::SystemRepairDialog(QWidget *parent)
    : TaskDialog(parent), m_process(nullptr), m_updateTimer(nullptr), m_currentIndex(0), m_anyFailed(false)
{
    setWindowTitle(tr("System Repair"));
    resize(750, 600);

    // --- Title ---
    QLabel *titleLabel = new QLabel(tr("SYSTEM REPAIR"), this);
    titleLabel->setObjectName("pageHeading");
    titleLabel->setAlignment(Qt::AlignCenter);

    // --- Start button ---
    m_startButton = new QPushButton(tr("START REPAIR"), this);
    m_startButton->setObjectName("scanButton");
    m_startButton->setCursor(Qt::PointingHandCursor);

    // --- Circular spinner ---
    m_spinner = new CircularSpinner(this);
    m_spinner->setStatusText(tr("READY"));
    m_spinner->setColor(QColor("#5fd97a"));

    // --- Linear progress bar ---
    m_linearProgress = new QProgressBar(this);
    m_linearProgress->setRange(0, 100);
    m_linearProgress->setValue(0);
    m_linearProgress->setTextVisible(true);
    m_linearProgress->setStyleSheet(
        "QProgressBar {"
        "   background-color: #090c0a;"
        "   border: 1px solid #1c2b22;"
        "   border-radius: 4px;"
        "   text-align: center;"
        "   color: #cfe8d6;"
        "}"
        "QProgressBar::chunk {"
        "   background-color: #5fd97a;"
        "   width: 20px;"
        "}"
        );

    // --- Task list (commands with status) ---
    m_taskList = new QListWidget(this);
    m_taskList->setObjectName("taskList");
    m_taskList->setStyleSheet(
        "QListWidget {"
        "   background-color: #090c0a;"
        "   border: 1px solid #1c2b22;"
        "   border-radius: 6px;"
        "   padding: 8px;"
        "   font-family: 'Segoe UI';"
        "   font-size: 13px;"
        "   outline: none;"
        "}"
        "QListWidget::item {"
        "   padding: 6px;"
        "   border: none;"
        "}"
        "QListWidget::item:selected {"
        "   background-color: transparent;"
        "}"
        );
    m_taskList->setSelectionMode(QAbstractItemView::NoSelection);

    // --- Status label ---
    m_statusLabel = new QLabel(tr("Ready"), this);
    m_statusLabel->setObjectName("statusLabel");
    m_statusLabel->setWordWrap(true);

    // --- Output text area ---
    m_outputEdit = new QTextEdit(this);
    m_outputEdit->setReadOnly(true);
    m_outputEdit->setFontFamily("Consolas");
    m_outputEdit->setStyleSheet(
        "QTextEdit {"
        "   background-color: #090c0a;"
        "   color: #cfe8d6;"
        "   border: 1px solid #1c2b22;"
        "   border-radius: 6px;"
        "}"
        );
    m_outputEdit->hide();

    // --- Show output checkbox ---
    m_showOutputCheck = new QCheckBox(tr("Show full output"), this);

    // --- Main layout ---
    QVBoxLayout *mainLayout = new QVBoxLayout(this);
    mainLayout->addWidget(titleLabel);
    mainLayout->addWidget(m_startButton, 0, Qt::AlignCenter);

    // Spinner (centered)
    QHBoxLayout *spinnerLayout = new QHBoxLayout();
    spinnerLayout->addStretch();
    spinnerLayout->addWidget(m_spinner);
    spinnerLayout->addStretch();
    mainLayout->addLayout(spinnerLayout);

    // Task list (commands + status)
    mainLayout->addWidget(m_taskList);

    // Linear progress bar
    mainLayout->addWidget(m_linearProgress);

    mainLayout->addWidget(m_statusLabel);
    mainLayout->addWidget(m_showOutputCheck);
    mainLayout->addWidget(m_outputEdit);

    // --- Connections ---
    connect(m_startButton, &QPushButton::clicked, this, &SystemRepairDialog::onStartRepairClicked);
    connect(m_showOutputCheck, &QCheckBox::toggled, this, &SystemRepairDialog::onToggleOutput);

    // --- Command definitions (full paths) ---
    const QString systemRoot = qgetenv("SystemRoot");
    const QString system32 = systemRoot.isEmpty() ? "C:\\Windows\\System32" : systemRoot + "\\System32";

    m_commandNames << tr("SFC (System File Checker)")
                   << tr("DISM (Deployment Imaging)")
                   << tr("Winsock Reset")
                   << tr("IP Config / Flush DNS")
                   << tr("ARP Cache Clear")
                   << tr("NetBIOS Reset");

    m_commandPrograms << (system32 + "\\sfc.exe")
                      << (system32 + "\\DISM.exe")
                      << (system32 + "\\netsh.exe")
                      << (system32 + "\\ipconfig.exe")
                      << (system32 + "\\netsh.exe")
                      << (system32 + "\\nbtstat.exe");

    m_commandArguments << "/scannow"
                       << "/Online /Cleanup-Image /RestoreHealth"
                       << "winsock reset"
                       << "/flushdns"
                       << "interface ip delete arpcache"
                       << "-R";

    // --- Populate task list with just names (no status flags) ---
    for (const QString &name : m_commandNames) {
        QListWidgetItem *item = new QListWidgetItem(name, m_taskList);
        item->setForeground(QColor("#6f8a7a")); // dim gray
        m_taskItems.append(item);
    }
}

void SystemRepairDialog::onStartRepairClicked()
{
    setUiEnabled(false);
    m_spinner->startSpinning();
    m_spinner->setStatusText(tr("SCANNING"));
    m_spinner->setColor(QColor("#5fd97a"));
    m_linearProgress->setValue(0);
    m_statusLabel->setText(tr("Starting repairs..."));
    m_fullOutput.clear();
    m_outputEdit->clear();
    m_currentIndex = 0;
    m_anyFailed = false;   // reset failure flag

    // Set all tasks to [pending] (white)
    for (int i = 0; i < m_taskItems.size(); ++i) {
        updateTaskStatus(i, "pending", QColor("#cfe8d6"));
    }

    if (!m_process) {
        m_process = new QProcess(this);
        m_process->setProcessChannelMode(QProcess::MergedChannels);
        connect(m_process, &QProcess::readyRead,
                this, &SystemRepairDialog::onReadyRead);
        connect(m_process, &QProcess::finished,
                this, &SystemRepairDialog::onProcessFinished);
        connect(m_process, &QProcess::errorOccurred,
                this, &SystemRepairDialog::onProcessError);
    }

    if (!m_updateTimer) {
        m_updateTimer = new QTimer(this);
        connect(m_updateTimer, &QTimer::timeout,
                this, &SystemRepairDialog::updateStatusFromOutput);
        m_updateTimer->start(2000);
    }

    runNextCommand();
}

void SystemRepairDialog::runNextCommand()
{
    if (m_currentIndex >= m_commandNames.size()) {
        // All done
        m_spinner->stopSpinning();
        m_spinner->setStatusText(tr("COMPLETE"));
        m_linearProgress->setValue(100);
        setUiEnabled(true);
        m_updateTimer->stop();

        if (m_anyFailed) {
            m_spinner->setColor(QColor("#e8524a"));  // red
            m_statusLabel->setStyleSheet("QLabel { color: #e8524a; }");
            m_statusLabel->setText(tr("Some repairs failed. Check the output for details."));
        } else {
            m_spinner->setColor(QColor("#5fd97a"));  // green
            m_statusLabel->setStyleSheet("QLabel { color: #5fd97a; }");
            m_statusLabel->setText(tr("All repairs completed successfully."));
        }
        return;
    }

    const QString &name = m_commandNames[m_currentIndex];
    const QString &program = m_commandPrograms[m_currentIndex];
    const QString &args = m_commandArguments[m_currentIndex];

    // Update linear progress (before running)
    int progress = (m_currentIndex * 100) / m_commandNames.size();
    m_linearProgress->setValue(progress);

    // Update task status to running (yellow)
    updateTaskStatus(m_currentIndex, "running", QColor("#FFD700"));

    m_statusLabel->setStyleSheet("QLabel { color: #cfe8d6; }");
    m_statusLabel->setText(tr("Running: %1 ...").arg(name));
    appendOutput(QString("\n>>> %1\n").arg(name));
    appendOutput(QString("Command: %1 %2\n").arg(program).arg(args));

    QFileInfo exeInfo(program);
    if (!exeInfo.exists()) {
        QString err = tr("ERROR: %1 does not exist!").arg(program);
        appendOutput(err + "\n");
        m_statusLabel->setStyleSheet("QLabel { color: #e8524a; }");
        m_statusLabel->setText(err);
        updateTaskStatus(m_currentIndex, "failed", QColor("#e8524a"));
        m_anyFailed = true;
        m_currentIndex++;
        QTimer::singleShot(1000, this, &SystemRepairDialog::runNextCommand);
        return;
    }

    // Use cmd.exe /C (no extra quotes, path has no spaces)
    QString fullCommand = program + " " + args;
    m_process->start("cmd.exe", QStringList() << "/C" << fullCommand);

    if (!m_process->waitForStarted(3000)) {
        QString err = tr("Process failed to start within 3 seconds.\n") + m_process->errorString();
        appendOutput(err + "\n");
        m_statusLabel->setStyleSheet("QLabel { color: #e8524a; }");
        m_statusLabel->setText(tr("Failed to start: ") + name);
        updateTaskStatus(m_currentIndex, "failed", QColor("#e8524a"));
        m_anyFailed = true;
        m_currentIndex++;
        QTimer::singleShot(1000, this, &SystemRepairDialog::runNextCommand);
    } else {
        appendOutput(tr("Process started successfully.\n"));
        qDebug() << "Started:" << fullCommand;
    }
}

void SystemRepairDialog::onReadyRead()
{
    if (!m_process) return;
    QString output = QString::fromLocal8Bit(m_process->readAll());
    if (output.isEmpty()) return;

    qDebug() << "OUTPUT:" << output;
    appendOutput(output);

    QStringList lines = output.split('\n', Qt::SkipEmptyParts);
    if (!lines.isEmpty()) {
        m_lastLine = lines.last().trimmed();
    }
}

void SystemRepairDialog::onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    bool success = (exitStatus == QProcess::NormalExit && exitCode == 0);
    QString name = m_commandNames[m_currentIndex];

    QString summary = QString("\n--- %1 %2 (exit code %3) ---\n")
                          .arg(name)
                          .arg(success ? "SUCCEEDED" : "FAILED")
                          .arg(exitCode);
    appendOutput(summary);

    if (success) {
        m_statusLabel->setStyleSheet("QLabel { color: #5fd97a; }");
        m_statusLabel->setText(tr("%1: OK").arg(name));
        updateTaskStatus(m_currentIndex, "success", QColor("#5fd97a"));
    } else {
        m_statusLabel->setStyleSheet("QLabel { color: #e8524a; }");
        m_statusLabel->setText(tr("%1: FAILED (code %2)").arg(name).arg(exitCode));
        if (exitCode == 5) {
            appendOutput(tr("NOTE: Exit code 5 usually means 'Access Denied'. Run TrueShield as Administrator.\n"));
        }
        updateTaskStatus(m_currentIndex, "failed", QColor("#e8524a"));
        m_anyFailed = true;   // mark failure
        m_spinner->setColor(QColor("#e8524a"));
    }

    // Update linear progress after command
    int progress = ((m_currentIndex + 1) * 100) / m_commandNames.size();
    m_linearProgress->setValue(progress);

    m_currentIndex++;
    QTimer::singleShot(500, this, &SystemRepairDialog::runNextCommand);
}

void SystemRepairDialog::onProcessError(QProcess::ProcessError error)
{
    QString errorMsg;
    switch (error) {
    case QProcess::FailedToStart: errorMsg = tr("Failed to start the command. Check that it exists."); break;
    case QProcess::Crashed: errorMsg = tr("Command crashed."); break;
    case QProcess::Timedout: errorMsg = tr("Command timed out."); break;
    default: errorMsg = tr("Unknown error.");
    }
    appendOutput("\n[ERROR] " + errorMsg + "\n");
    m_statusLabel->setStyleSheet("QLabel { color: #e8524a; }");
    m_statusLabel->setText(tr("%1: ERROR - %2").arg(m_commandNames[m_currentIndex]).arg(errorMsg));
    updateTaskStatus(m_currentIndex, "failed", QColor("#e8524a"));
    m_anyFailed = true;
    m_spinner->setColor(QColor("#e8524a"));

    m_currentIndex++;
    QTimer::singleShot(500, this, &SystemRepairDialog::runNextCommand);
}

// --- Helper functions ---
void SystemRepairDialog::updateTaskStatus(int index, const QString &status, const QColor &color)
{
    if (index < 0 || index >= m_taskItems.size()) return;
    QString display = m_commandNames[index] + " [" + status + "]";
    m_taskItems[index]->setText(display);
    m_taskItems[index]->setForeground(color);
}

void SystemRepairDialog::updateStatusFromOutput()
{
    if (!m_lastLine.isEmpty() && m_spinner->isVisible()) {
        m_statusLabel->setText(m_lastLine);
    }
}

void SystemRepairDialog::appendOutput(const QString &text)
{
    m_fullOutput.append(text);
    m_outputEdit->append(text);
    if (m_outputEdit->isVisible()) {
        m_outputEdit->moveCursor(QTextCursor::End);
    }
}

void SystemRepairDialog::onToggleOutput(bool checked)
{
    m_outputEdit->setVisible(checked);
    if (checked) {
        m_outputEdit->setPlainText(m_fullOutput);
        m_outputEdit->moveCursor(QTextCursor::End);
    }
}

void SystemRepairDialog::setUiEnabled(bool enabled)
{
    m_startButton->setEnabled(enabled);
}
