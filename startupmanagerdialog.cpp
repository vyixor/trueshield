#include "startupmanagerdialog.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QHeaderView>
#include <QMessageBox>

StartupManagerDialog::StartupManagerDialog(QWidget *parent) : TaskDialog(parent) {
    setWindowTitle(tr("Startup Manager"));
    resize(640, 420);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 20, 20, 20);
    layout->setSpacing(14);

    auto *heading = new QLabel(tr("STARTUP MANAGER"));
    heading->setObjectName("pageHeading");
    layout->addWidget(heading);

    auto *hint = new QLabel(
        tr("Apps that launch automatically when you log in. Disabling an entry "
           "here stops it from starting, but does not remove or delete it -- "
           "the same as toggling an item off in Task Manager's Startup tab.")
        );
    hint->setObjectName("hintLabel");
    hint->setWordWrap(true);
    layout->addWidget(hint);

    m_table = new QTableWidget(0, 4);
    m_table->setObjectName("logTable");
    m_table->setHorizontalHeaderLabels({tr(""), tr("Name"), tr("Source"), tr("Actions")});
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setIconSize(QSize(24, 24));
    m_table->verticalHeader()->setDefaultSectionSize(40);
    layout->addWidget(m_table);

    refresh();
}

void StartupManagerDialog::refresh() {
    m_entries = StartupManager::listEntries();
    m_table->setRowCount(0);

    for (const StartupEntry &entry : m_entries) {
        int row = m_table->rowCount();
        m_table->insertRow(row);

        auto *iconItem = new QTableWidgetItem();
        iconItem->setIcon(entry.icon); // real icon pulled from the actual executable
        m_table->setItem(row, 0, iconItem);

        auto *nameItem = new QTableWidgetItem(entry.name);
        nameItem->setToolTip(entry.command);
        if (!entry.enabled) nameItem->setForeground(QColor("#3d5347"));
        m_table->setItem(row, 1, nameItem);

        m_table->setItem(row, 2, new QTableWidgetItem(entry.sourceLabel));

        auto *toggleBtn = new QPushButton(entry.enabled ? tr("DISABLE") : tr("ENABLE"));
        toggleBtn->setObjectName(entry.enabled ? "controlButtonDanger" : "controlButton");
        toggleBtn->setCursor(Qt::PointingHandCursor);
        toggleBtn->setMinimumHeight(28);
        toggleBtn->setStyleSheet(
            "QPushButton {"
            "    border-radius: 2px;"  // Very subtle
            "    padding: 5px 10px;"
            "    width: 83px;"
            "}"

            );

        QString uniqueId = entry.uniqueId;
        connect(toggleBtn, &QPushButton::clicked, this, [this, uniqueId] { onToggleEntry(uniqueId); });

        m_table->setCellWidget(row, 3, toggleBtn);
    }

    if (m_entries.isEmpty()) {
        m_table->setRowCount(1);
        m_table->setSpan(0, 0, 1, 4);
        m_table->setItem(0, 0, new QTableWidgetItem(tr("No startup entries found.")));
    }
}

void StartupManagerDialog::onToggleEntry(const QString &uniqueId) {
    StartupEntry target;
    bool found = false;
    for (const StartupEntry &e : m_entries) {
        if (e.uniqueId == uniqueId) { target = e; found = true; break; }
    }
    if (!found) return;

    QString error;
    bool ok = target.enabled
                  ? StartupManager::disableEntry(target, error)
                  : StartupManager::enableEntry(target, error);

    if (!ok) {
        QMessageBox::warning(this, tr("Action Failed"), error);
        return;
    }
    refresh();
}
