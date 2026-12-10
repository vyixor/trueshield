#ifndef CHKDSKDIALOG_H
#define CHKDSKDIALOG_H

#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QThread>
#include <QTimer>
#include "chkdskworker.h"
#include "spinnerwidget.h"
#include "taskdialog.h"

class ChkdskDialog : public TaskDialog {
    Q_OBJECT
public:
    explicit ChkdskDialog(const QString &driveLetter, QWidget *parent = nullptr);
    ~ChkdskDialog();

private slots:
    void refreshLabel();          // fires every 2 seconds -- shows only the latest line
    void onFinished(int exitCode, bool scheduledAtNextBoot);
    void onError(const QString &message);
    void onCancelOrClose();

private:
    QString m_driveLetter;
    QLabel *m_statusLabel;
    SpinnerWidget *m_spinner;
    QPushButton *m_actionButton;
    QTimer m_refreshTimer;         // the 2-second UI refresh cadence
    QThread m_workerThread;
    ChkdskWorker *m_worker;
    bool m_finished = false;
};

#endif // CHKDSKDIALOG_H
