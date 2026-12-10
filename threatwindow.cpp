#include "threatwindow.h"
#include <QHBoxLayout>
#include <QPushButton>
#include <QFile>
#include <QDebug>
#include <QTimer>
#include <QApplication>      // ← needed for qApp / QApplication::styleSheet()

ThreatWindow::ThreatWindow(QWidget *parent) : QWidget(parent, Qt::Window | Qt::WindowStaysOnTopHint)
{
    // 1. Apply the global TrueShield stylesheet if available, otherwise a fallback
    if (qApp && !qApp->styleSheet().isEmpty()) {
        setStyleSheet(qApp->styleSheet());
    } else {
        // Minimal fallback dark theme (matches TrueShield)
        setStyleSheet(
            "QWidget { background-color: #0a0e0c; color: #cfe8d6; font-family: 'Segoe UI', sans-serif; }"
            "#brandTitle { font-size: 22px; font-weight: 700; color: #5fd97a; }"
            "#brandSubtitle { font-size: 12px; color: #6f8a7a; }"
            "#controlButton { background-color: transparent; border: 1px solid #1c2b22; color: #cfe8d6; border-radius: 6px; padding: 6px 12px; }"
            "#controlButton:hover { border-color: #5fd97a; color: #5fd97a; }"
            "#controlButtonDanger { background-color: transparent; border: 1px solid #4a2320; color: #e8524a; border-radius: 6px; padding: 6px 12px; }"
            "#controlButtonDanger:hover { background-color: rgba(232, 82, 74, 0.08); border-color: #e8524a; }"
        );
    }

    // 2. Override the card style for this window: sharp red border, no radius
    setObjectName("card");
    setStyleSheet(styleSheet() +
                  "#card { border-radius: 0px; border: 1px solid #e8524a; background-color: #0e1512; }");

    // 3. Ensure the background is drawn
    setAttribute(Qt::WA_StyledBackground, true);

    // ---- Your existing UI code (unchanged) ----
    setMinimumSize(500, 300);
    setWindowTitle(tr("TrueShield - Threats Detected"));

    m_quarantineManager = new QuarantineManager();

    QLabel *header = new QLabel(tr("🚨 Threats Detected!"), this);
    header->setObjectName("brandTitle");
    header->setStyleSheet("color: #e8524a;");

    QLabel *subHeader = new QLabel(tr("The following files pose a risk to your system."), this);
    subHeader->setObjectName("brandSubtitle");

    QWidget *listContainer = new QWidget(this);
    m_listLayout = new QVBoxLayout(listContainer);
    m_listLayout->setAlignment(Qt::AlignTop);

    QScrollArea *scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setWidget(listContainer);
    scrollArea->setStyleSheet("QScrollArea { border: none; background: transparent; }");

    QVBoxLayout *mainLayout = new QVBoxLayout(this);
    mainLayout->addWidget(header);
    mainLayout->addWidget(subHeader);
    mainLayout->addWidget(scrollArea);
}

// ---------- The rest of your file stays exactly as it was ----------
// (addThreat, removeRow, checkEmpty methods unchanged)

void ThreatWindow::addThreat(const QString &filePath, const QString &threatName)
{
    // 1. IMMEDIATELY FORCE CLOSE THE PROCESS IF RUNNING
    m_quarantineManager->closeProcessTreeForPath(filePath);

    // 2. Build the UI Row for this threat
    QWidget *rowWidget = new QWidget(this);
    rowWidget->setStyleSheet("background-color: #0d1310; border: 1px solid #1c2b22; margin-bottom: 5px;");

    QVBoxLayout *rowLayout = new QVBoxLayout(rowWidget);

    // --- TOP HEADER (Threat Name + Top-Right Dismiss 'X' Button) ---
    QHBoxLayout *topHeaderLayout = new QHBoxLayout();

    QLabel *nameLabel = new QLabel(tr("Threat: %1").arg(threatName));
    nameLabel->setStyleSheet("color: #e8524a; font-weight: bold; border: none;");

    QPushButton *btnDismiss = new QPushButton("✕", rowWidget);
    btnDismiss->setFixedSize(20, 20);
    btnDismiss->setCursor(Qt::PointingHandCursor);
    btnDismiss->setToolTip(tr("Dismiss alert"));
    btnDismiss->setStyleSheet(
        "QPushButton { color: #6f8a7a; font-size: 13px; font-weight: bold; background: transparent; border: none; }"
        "QPushButton:hover { color: #e8524a; }"
        );

    topHeaderLayout->addWidget(nameLabel);
    topHeaderLayout->addStretch();
    topHeaderLayout->addWidget(btnDismiss);

    // File Path Label
    QLabel *pathLabel = new QLabel(filePath);
    pathLabel->setStyleSheet("color: #6f8a7a; font-size: 11px; border: none;");

    // Bottom Action Buttons
    QHBoxLayout *btnLayout = new QHBoxLayout();

    QPushButton *btnQuarantine = new QPushButton(tr("Quarantine"));
    btnQuarantine->setObjectName("controlButton");

    QPushButton *btnRemove = new QPushButton(tr("Remove"));
    btnRemove->setObjectName("controlButtonDanger");

    btnLayout->addStretch();
    btnLayout->addWidget(btnQuarantine);
    btnLayout->addWidget(btnRemove);

    // Assemble Card Layout
    rowLayout->addLayout(topHeaderLayout);
    rowLayout->addWidget(pathLabel);
    rowLayout->addLayout(btnLayout);

    m_listLayout->addWidget(rowWidget);

    // 3. Connect Actions

    // Dismiss "✕" Button -> Simply removes card from view without modifying file
    connect(btnDismiss, &QPushButton::clicked, this, [this, rowWidget]() {
        removeRow(rowWidget);
    });

    // Quarantine Button
    connect(btnQuarantine, &QPushButton::clicked, this, [this, rowWidget, filePath, threatName]() {
        QuarantineEntry entry;
        QString errorMsg;
        if (m_quarantineManager->quarantineFile(filePath, threatName, entry, errorMsg)) {
            qDebug() << "✅ Quarantined:" << filePath;
        } else {
            qDebug() << "❌ Quarantine Failed:" << errorMsg;
        }
        removeRow(rowWidget);
    });

    // Permanent Remove Button
    connect(btnRemove, &QPushButton::clicked, this, [this, rowWidget, filePath]() {
        if (QFile::remove(filePath)) {
            qDebug() << "🗑️ Permanently Removed:" << filePath;
        } else {
            qDebug() << "❌ Failed to remove file (might be locked by OS).";
        }
        removeRow(rowWidget);
    });

    // Show window if hidden
    if (!isVisible()) {
        showNormal();
    }
}
void ThreatWindow::removeRow(QWidget *rowWidget)
{
    m_listLayout->removeWidget(rowWidget);
    rowWidget->deleteLater();
    
    // Check if list is empty after deletion, if so, hide the window
    QTimer::singleShot(100, this, &ThreatWindow::checkEmpty);
}

void ThreatWindow::checkEmpty()
{
    if (m_listLayout->count() == 0) {
        hide();
    }
}
