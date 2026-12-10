#ifndef THREATWINDOW_H
#define THREATWINDOW_H

#include <QWidget>
#include <QVBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include "quarantinemanager.h"

class ThreatWindow : public QWidget
{
    Q_OBJECT
public:
    explicit ThreatWindow(QWidget *parent = nullptr);

    // Call this when a threat is found by the engine
    void addThreat(const QString &filePath, const QString &threatName);

private:
    void removeRow(QWidget *rowWidget);
    void checkEmpty();

    QVBoxLayout *m_listLayout;
    QuarantineManager *m_quarantineManager;
};

#endif // THREATWINDOW_H