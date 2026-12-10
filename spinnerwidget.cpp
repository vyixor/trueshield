#include "spinnerwidget.h"
#include <QPainter>
#include <QConicalGradient>

void SpinnerWidget::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    QRectF bounds(4, 4, width() - 8, height() - 8);

    // Dim full-circle track, same language as the scan gauge's rings.
    QPen trackPen(QColor("#1c2b22"), 4);
    painter.setPen(trackPen);
    painter.drawEllipse(bounds);

    // Bright rotating arc on top.
    QPen arcPen(QColor("#5fd97a"), 4);
    arcPen.setCapStyle(Qt::RoundCap);
    painter.setPen(arcPen);
    int startAngle = -m_angle * 16;
    int spanAngle = 100 * 16;
    painter.drawArc(bounds, startAngle, spanAngle);
}
