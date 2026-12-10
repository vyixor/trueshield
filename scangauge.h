#ifndef SCANGAUGE_H
#define SCANGAUGE_H

#include <QWidget>

// A circular progress gauge, drawn by hand with QPainter.
// This is the technique behind TotalAV-style circular scan indicators —
// Qt's built-in QProgressBar can't do this shape, so you paint it yourself.
class ScanGauge : public QWidget {
    Q_OBJECT

public:
    explicit ScanGauge(QWidget *parent = nullptr);
    QSize sizeHint() const override { return QSize(180, 180); }

public slots:
    // Called from outside whenever progress changes (0-100).
    void setProgress(int value);
    void setStatusText(const QString &text);
    void setColor(const QColor &color);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    int m_progress = 0;
    QString m_statusText = "IDLE";
    QColor m_color = QColor("#5fd97a"); // phosphor green, matches NicheRadar palette
};

#endif // SCANGAUGE_H
