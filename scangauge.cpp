#include "scangauge.h"
#include <QPainter>
#include <QPen>

ScanGauge::ScanGauge(QWidget *parent) : QWidget(parent) {
    setMinimumSize(160, 160);
}

void ScanGauge::setProgress(int value) {
    m_progress = qBound(0, value, 100);
    update(); // schedules a repaint — this triggers paintEvent() below
}

void ScanGauge::setStatusText(const QString &text) {
    m_statusText = text;
    update();
}

void ScanGauge::setColor(const QColor &color) {
    m_color = color;
    update();
}

void ScanGauge::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    int side = qMin(width(), height());
    QRectF bounds((width() - side) / 2.0, (height() - side) / 2.0, side, side);
    qreal penWidth = side * 0.08;
    QRectF ringRect = bounds.adjusted(penWidth / 2, penWidth / 2, -penWidth / 2, -penWidth / 2);

    // Background track (the dim full circle)
    QPen trackPen(QColor("#1c2b22"), penWidth, Qt::SolidLine, Qt::RoundCap);
    painter.setPen(trackPen);
    painter.drawArc(ringRect, 0, 360 * 16);

    // Progress arc — starts at 12 o'clock (90 * 16), sweeps clockwise
    QPen progressPen(m_color, penWidth, Qt::SolidLine, Qt::RoundCap);
    painter.setPen(progressPen);
    int spanAngle = static_cast<int>(-360.0 * 16 * (m_progress / 100.0));
    painter.drawArc(ringRect, 90 * 16, spanAngle);

    // Center text: percentage + status label
    painter.setPen(QColor("#cfe8d6"));
    QFont bigFont = painter.font();
    bigFont.setPointSize(side / 8);
    bigFont.setBold(true);
    painter.setFont(bigFont);
    QRectF percentRect = bounds.adjusted(0, -side * 0.08, 0, -side * 0.08);
    painter.drawText(percentRect, Qt::AlignCenter, QString("%1%").arg(m_progress));

    painter.setPen(QColor("#6f8a7a"));
    QFont smallFont = painter.font();
    smallFont.setPointSize(side / 16);
    smallFont.setBold(false);
    painter.setFont(smallFont);
    QRectF statusRect = bounds.adjusted(0, side * 0.18, 0, side * 0.18);
    painter.drawText(statusRect, Qt::AlignCenter, m_statusText);
}
