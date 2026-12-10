#ifndef TASKDIALOG_H
#define TASKDIALOG_H

#include <QDialog>
#include <QCloseEvent>
#include <QThread>
#include <QProcess>
#include <QMessageBox>

class TaskDialog : public QDialog
{
    Q_OBJECT
public:
    explicit TaskDialog(QWidget *parent = nullptr);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    bool hasRunningTasks() const;
    void cancelRunningTasks();
};

#endif // TASKDIALOG_H