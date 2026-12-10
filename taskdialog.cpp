#include "taskdialog.h"

TaskDialog::TaskDialog(QWidget *parent) : QDialog(parent) {}

bool TaskDialog::hasRunningTasks() const
{
    // Check for running threads
    const auto threads = findChildren<QThread*>();
    for (const QThread *thread : threads) {
        if (thread->isRunning())
            return true;
    }

    // Check for running processes
    const auto processes = findChildren<QProcess*>();
    for (const QProcess *proc : processes) {
        if (proc->state() != QProcess::NotRunning)
            return true;
    }

    return false;
}

void TaskDialog::cancelRunningTasks()
{
    // Stop all running threads
    const auto threads = findChildren<QThread*>();
    for (QThread *thread : threads) {
        if (thread->isRunning()) {
            thread->quit();
            thread->wait(5000);
            if (thread->isRunning())
                thread->terminate();
        }
    }

    // Kill all running processes
    const auto processes = findChildren<QProcess*>();
    for (QProcess *proc : processes) {
        if (proc->state() != QProcess::NotRunning) {
            proc->kill();
            proc->waitForFinished(3000);
        }
    }
}

void TaskDialog::closeEvent(QCloseEvent *event)
{
    if (hasRunningTasks()) {
        QMessageBox::StandardButton reply;
        reply = QMessageBox::question(this, "Task in Progress",
                                      "A background task is still running. Do you want to cancel it and close?",
                                      QMessageBox::Yes | QMessageBox::No);
        if (reply == QMessageBox::Yes) {
            QMessageBox::information(
                this,
                "Cannot Close Task",
                "This task cannot be closed!"
                );
            event->ignore();
            //cancelRunningTasks();
            //event->accept();
        } else {
            event->ignore();
        }
    } else {
        event->accept();
    }
}