#ifndef SPINNERWIDGET_H
#define SPINNERWIDGET_H

#include <QWidget>
#include <QTimer>

// A small rotating-arc spinner matching the tactical scope's visual
// language, for any "working in the background" moment (chkdsk, health
// checks, etc.) that doesn't have a real percentage to report.
class SpinnerWidget : public QWidget {
    Q_OBJECT
public:
    explicit SpinnerWidget(QWidget *parent = nullptr) : QWidget(parent) {
        setFixedSize(56, 56);
        connect(&m_timer, &QTimer::timeout, this, [this] {
            m_angle = (m_angle + 12) % 360;
            update();
        });
        m_timer.start(40);
    }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QTimer m_timer;
    int m_angle = 0;
};

#endif // SPINNERWIDGET_H
