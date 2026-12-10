#include "chkdskdialog.h"
#include <QVBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QStyle>

ChkdskDialog::ChkdskDialog(const QString &driveLetter, QWidget *parent)
    : TaskDialog(parent), m_driveLetter(driveLetter) {
    setWindowTitle(tr("Repairing Drive %1:").arg(driveLetter));
    setFixedSize(420, 260);
    setModal(true);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 24, 24, 24);
    layout->setSpacing(16);
    layout->setAlignment(Qt::AlignCenter);

    auto *heading = new QLabel(tr("REPAIRING DRIVE %1:").arg(driveLetter));
    heading->setObjectName("pageHeading");
    heading->setAlignment(Qt::AlignCenter);
    layout->addWidget(heading);

    m_spinner = new SpinnerWidget();
    layout->addWidget(m_spinner, 0, Qt::AlignCenter);

    m_statusLabel = new QLabel(tr("Starting chkdsk..."));
    m_statusLabel->setObjectName("hintLabel");
    m_statusLabel->setAlignment(Qt::AlignCenter);
    m_statusLabel->setWordWrap(true);
    layout->addWidget(m_statusLabel);

    auto *note = new QLabel(
        tr("This runs chkdsk /r /x. If this is your system drive, Windows "
           "will schedule the check for your next restart instead of running "
           "it immediately.")
    );
    note->setObjectName("hintLabel");
    note->setAlignment(Qt::AlignCenter);
    note->setWordWrap(true);
    layout->addWidget(note);

    m_actionButton = new QPushButton(tr("CANCEL"));
    m_actionButton->setObjectName("controlButtonDanger");
    m_actionButton->setCursor(Qt::PointingHandCursor);
    layout->addWidget(m_actionButton, 0, Qt::AlignCenter);

    connect(m_actionButton, &QPushButton::clicked, this, &ChkdskDialog::onCancelOrClose);

    // ---- Worker thread setup, same pattern as ScanWorker ----
    m_worker = new ChkdskWorker();
    m_worker->moveToThread(&m_workerThread);
    connect(&m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &ChkdskWorker::repairFinished, this, &ChkdskDialog::onFinished);
    connect(m_worker, &ChkdskWorker::repairError, this, &ChkdskDialog::onError);
    m_workerThread.start();

    // The label refreshes on its own fixed 2-second cadence, independent
    // of how often chkdsk itself actually produces output -- this is the
    // "only display the last line, every 2 seconds" behavior as specified.
    connect(&m_refreshTimer, &QTimer::timeout, this, &ChkdskDialog::refreshLabel);
    m_refreshTimer.start(2000);

    QMetaObject::invokeMethod(m_worker, "runRepair", Qt::QueuedConnection,
                              Q_ARG(QString, driveLetter));
}

ChkdskDialog::~ChkdskDialog() {
    if (!m_finished) {
        m_worker->cancel(); // direct call -- safe, same reasoning as ScanWorker's stop
    }
    m_workerThread.quit();
    m_workerThread.wait();
}

void ChkdskDialog::refreshLabel() {
    if (m_finished) return;
    QString line = m_worker->latestLine();
    if (!line.isEmpty()) m_statusLabel->setText(line);
}

void ChkdskDialog::onFinished(int exitCode, bool scheduledAtNextBoot) {
    m_finished = true;
    m_refreshTimer.stop();
    m_spinner->hide();

    if (scheduledAtNextBoot) {
        m_statusLabel->setText(
            tr("This drive is scheduled to be checked the next time you restart your computer."));
    } else if (exitCode == 0) {
        m_statusLabel->setText(tr("Repair complete. No unresolved errors."));
    } else {
        m_statusLabel->setText(
            tr("chkdsk finished with exit code %1. Check the drive again if problems persist.")
                .arg(exitCode));
    }

    m_actionButton->setText(tr("CLOSE"));
    m_actionButton->setObjectName("controlButton");
    style()->unpolish(m_actionButton);
    style()->polish(m_actionButton);
}

void ChkdskDialog::onError(const QString &message) {
    m_finished = true;
    m_refreshTimer.stop();
    m_spinner->hide();
    m_statusLabel->setText(message);
    m_actionButton->setText(tr("CLOSE"));
}

void ChkdskDialog::onCancelOrClose() {
    if (m_finished) {
        accept();
    } else {
        auto confirm = QMessageBox::question(this, tr("Cancel Repair"),
            tr("Stop the disk check in progress?"));
        if (confirm == QMessageBox::Yes) {
            m_worker->cancel();
            reject();
        }
    }
}
