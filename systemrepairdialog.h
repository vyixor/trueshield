#ifndef SYSTEMREPAIRDIALOG_H
#define SYSTEMREPAIRDIALOG_H

#include <QDialog>
#include <QProcess>
#include <QTimer>
#include <QStringList>
#include <QWidget>
#include <QProgressBar>
#include <QLabel>
#include <QTextEdit>
#include <QCheckBox>
#include <QPushButton>
#include <QListWidget>
#include <QListWidgetItem>
#include <QColor>
#include "taskdialog.h"

// --- Embedded circular spinner widget ---
class CircularSpinner : public QWidget
{
    Q_OBJECT
public:
    explicit CircularSpinner(QWidget *parent = nullptr);
    void setColor(const QColor &color);
    void setStatusText(const QString &text);
    void startSpinning();
    void stopSpinning();

protected:
    void paintEvent(QPaintEvent *event) override;

private slots:
    void rotate();

private:
    QColor m_color = QColor("#5fd97a");
    QString m_statusText = "READY";
    bool m_spinning = false;
    int m_angle = 0;
    QTimer *m_rotationTimer;
};

// -------- Main Dialog --------
class SystemRepairDialog : public TaskDialog
{
    Q_OBJECT

public:
    explicit SystemRepairDialog(QWidget *parent = nullptr);

private slots:
    void onStartRepairClicked();
    void runNextCommand();
    void onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void onProcessError(QProcess::ProcessError error);
    void onReadyRead();
    void updateStatusFromOutput();
    void onToggleOutput(bool checked);

private:
    void appendOutput(const QString &text);
    void setUiEnabled(bool enabled);
    void updateTaskStatus(int index, const QString &status, const QColor &color = Qt::white);

    // UI elements
    CircularSpinner  *m_spinner;
    QProgressBar     *m_linearProgress;
    QPushButton      *m_startButton;
    QLabel           *m_statusLabel;
    QTextEdit        *m_outputEdit;
    QCheckBox        *m_showOutputCheck;
    QListWidget      *m_taskList;

    QProcess         *m_process;
    QTimer           *m_updateTimer;

    QStringList       m_commandNames;
    QStringList       m_commandPrograms;
    QStringList       m_commandArguments;
    int               m_currentIndex;

    QString           m_fullOutput;
    QString           m_lastLine;

    QList<QListWidgetItem*> m_taskItems;

    bool              m_anyFailed;    // track if any command failed
};

#endif // SYSTEMREPAIRDIALOG_H