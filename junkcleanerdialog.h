#ifndef JUNKCLEANERDIALOG_H
#define JUNKCLEANERDIALOG_H

#include <QDialog>
#include <QTreeWidget>
#include <QLabel>
#include <QPushButton>
#include <QProgressBar>
#include <QThread>
#include <QList>
#include <QDateTime>
#include "taskdialog.h"


class JunkScanWorker;
class JunkCleanWorker;

class JunkCleanerDialog : public TaskDialog
{
    Q_OBJECT

public:
    explicit JunkCleanerDialog(QWidget *parent = nullptr);
    ~JunkCleanerDialog();

private slots:
    void onScanClicked();
    void onCleanClicked();
    void onPresetClicked(const QString &preset);
    void onItemChanged(QTreeWidgetItem *item, int column);
    void onScanProgress(int percent, const QString &status);
    void onScanFinished(const QMap<QString, qint64> &sizes, qint64 total);
    void onScanError(const QString &error);
    void updateTotalLabel();

private:
    void setupUi();
    void populateTree();
    QString getItemPath(QTreeWidgetItem *item) const;
    bool isAdmin() const;
    void setUiEnabled(bool enabled);

    // UI elements
    QLabel          *m_totalLabel;
    QLabel          *m_scanTimeLabel;
    QPushButton     *m_scanButton;
    QPushButton     *m_cleanButton;
    QLabel          *m_adminBadge;
    QProgressBar    *m_progressBar;
    QLabel          *m_statusLabel;
    QTreeWidget     *m_treeWidget;
    QLabel          *m_selectionStatusLabel;

    // Data
    QMap<QString, qint64> m_itemSizes;
    qint64                m_totalCleanable = 0;
    QDateTime             m_lastScanTime;

    // Async
    QThread         *m_scanThread;
    JunkScanWorker  *m_scanWorker;
    bool             m_isScanning = false;
    bool             m_isCleaning = false;

    // Admin flag
    bool             m_isAdmin = false;

    // Flag to block recursive updates
    bool             m_updating = false;   // <-- ADDED
};

#endif // JUNKCLEANERDIALOG_H