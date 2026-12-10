#include "drivetoast.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGuiApplication>
#include <QScreen>
#include <QStyleOption>
#include <QPainter>

DriveToast::DriveToast(QWidget *parent) : QWidget(parent, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool)
{
    setObjectName("card");
    setFixedSize(320, 100);

    m_titleLabel = new QLabel(this);
    m_titleLabel->setObjectName("cardTitle");

    m_statusLabel = new QLabel(this);
    m_statusLabel->setObjectName("statusLabel");

    m_closeBtn = new QPushButton("✕", this);
    m_closeBtn->setObjectName("controlButton");
    m_closeBtn->setFixedSize(30, 30);
    connect(m_closeBtn, &QPushButton::clicked, this, &DriveToast::slideDownAndClose);

    QHBoxLayout *topLayout = new QHBoxLayout();
    topLayout->addWidget(m_titleLabel);
    topLayout->addStretch();
    topLayout->addWidget(m_closeBtn);

    QVBoxLayout *mainLayout = new QVBoxLayout(this);
    mainLayout->addLayout(topLayout);
    mainLayout->addWidget(m_statusLabel);
    mainLayout->addStretch();

    m_animation = new QPropertyAnimation(this, "pos");
    m_animation->setDuration(400);
    m_animation->setEasingCurve(QEasingCurve::OutCubic);

    m_autoCloseTimer = new QTimer(this);
    m_autoCloseTimer->setSingleShot(true);
    connect(m_autoCloseTimer, &QTimer::timeout, this, &DriveToast::slideDownAndClose);
}

void DriveToast::showScanning(const QString &driveLetter, const QString &label)
{
    m_titleLabel->setText(tr("Drive Connected: %1").arg(driveLetter));
    m_titleLabel->setStyleSheet("color: #6f8a7a;"); // Reset default color
    m_statusLabel->setText(tr("Scanning '%1' in the background...").arg(label));

    m_autoCloseTimer->stop();
    slideUp();
}

void DriveToast::showNewDevice(const QString &driveLetter, const QString &label)
{
    m_titleLabel->setText(tr("Drive Connected: %1").arg(driveLetter));
    m_titleLabel->setStyleSheet("color: #6f8a7a;"); // Reset default color
    m_statusLabel->setText(tr("New drive detected: '%1'.").arg(label));

    slideUp();
    m_autoCloseTimer->start(5000); // Close after 5 seconds
}

void DriveToast::showClean(const QString &driveLetter)
{
    m_titleLabel->setText(tr("Scan Complete"));
    m_statusLabel->setText(tr("Drive %1 is clean.").arg(driveLetter));
    m_titleLabel->setStyleSheet("color: #5fd97a;"); // Green for clean

    slideUp();
    m_autoCloseTimer->start(5000); // Close after 5 seconds
}

void DriveToast::showDisconnected(const QString &driveLetter)
{
    m_titleLabel->setText(tr("Drive Removed"));
    m_titleLabel->setStyleSheet("color: #e8524a;"); // Red/Amber for disconnect
    m_statusLabel->setText(tr("Drive %1 was disconnected.").arg(driveLetter));

    slideUp();
    m_autoCloseTimer->start(3000);
}

void DriveToast::showThreatDetected(const QString &driveLetter) {
    m_titleLabel->setText(tr("Threat Detected!"));
    m_titleLabel->setStyleSheet("color: #e8524a;"); // TrueShield Danger Red
    m_statusLabel->setText(tr("Threats were found on drive %1").arg(driveLetter));

    slideUp();
    m_autoCloseTimer->start(5000);
}

void DriveToast::slideUp()
{
    m_autoCloseTimer->stop();
    m_animation->stop();
    m_animation->disconnect(); // FIX: Clear previous animation signals!

    QRect screenGeom = QGuiApplication::primaryScreen()->availableGeometry();
    int targetX = screenGeom.width() - width() - 20;
    int targetY = screenGeom.height() - height() - 20;
    int startY = screenGeom.height() + 10;

    setGeometry(targetX, startY, width(), height());
    show();
    raise();

    m_animation->setStartValue(QPoint(targetX, startY));
    m_animation->setEndValue(QPoint(targetX, targetY));
    m_animation->start();
}

void DriveToast::slideDownAndClose()
{
    m_autoCloseTimer->stop();
    m_animation->stop();
    m_animation->disconnect(); // FIX: Clear previous animation signals!

    m_animation->setStartValue(pos());
    m_animation->setEndValue(QPoint(pos().x(), pos().y() + height() + 30));

    // Connect hide ONLY for sliding down
    connect(m_animation, &QPropertyAnimation::finished, this, &QWidget::hide);
    m_animation->start();
}

void DriveToast::paintEvent(QPaintEvent *event) {
    QStyleOption opt;
    opt.initFrom(this);
    QPainter p(this);
    style()->drawPrimitive(QStyle::PE_Widget, &opt, &p, this);
}
