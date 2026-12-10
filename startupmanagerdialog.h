#ifndef STARTUPMANAGERDIALOG_H
#define STARTUPMANAGERDIALOG_H

#include <QDialog>
#include <QTableWidget>
#include "startupmanager.h"
#include "taskdialog.h"

class StartupManagerDialog : public TaskDialog {
    Q_OBJECT
public:
    explicit StartupManagerDialog(QWidget *parent = nullptr);

private slots:
    void onToggleEntry(const QString &uniqueId);
    void refresh();

private:
    QTableWidget *m_table;
    QList<StartupEntry> m_entries;
};

#endif // STARTUPMANAGERDIALOG_H