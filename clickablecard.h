#ifndef CLICKABLECARD_H
#define CLICKABLECARD_H

#include <QFrame>
#include <QMouseEvent>
#include <QStyle>

// A QFrame styled (via QSS, objectName "toolCard") as a rounded square
// that emits clicked() like a button, so a whole card -- icon, title,
// description -- is one tappable unit instead of needing a separate
// invisible button on top of the content.
class ClickableCard : public QFrame {
    Q_OBJECT

public:
    explicit ClickableCard(QWidget *parent = nullptr) : QFrame(parent) {
        setCursor(Qt::PointingHandCursor);
    }

signals:
    void clicked();

protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) emit clicked();
        QFrame::mousePressEvent(event);
    }

    void enterEvent(QEnterEvent *event) override {
        setProperty("hovered", true);
        style()->unpolish(this);
        style()->polish(this);
        QFrame::enterEvent(event);
    }

    void leaveEvent(QEvent *event) override {
        setProperty("hovered", false);
        style()->unpolish(this);
        style()->polish(this);
        QFrame::leaveEvent(event);
    }
};

#endif // CLICKABLECARD_H
