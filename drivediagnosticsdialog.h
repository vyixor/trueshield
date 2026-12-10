#ifndef DRIVEDIAGNOSTICSDIALOG_H
#define DRIVEDIAGNOSTICSDIALOG_H

#include <QDialog>
#include <QVBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QProcess>
#include "taskdialog.h"

class DriveDiagnosticsDialog : public TaskDialog {
    Q_OBJECT
public:
    explicit DriveDiagnosticsDialog(QWidget *parent = nullptr);

private:
    void buildDriveList();
    void runHealthCheck(const QString &driveLetter, QLabel *statusLabel, QPushButton *btn);
    void openRepairDialog(const QString &driveLetter);

    QVBoxLayout *m_listLayout;
};

#endif // DRIVEDIAGNOSTICSDIALOG_H
