#pragma once

#include "export_queue.h"

#include <QDialog>
#include <QJsonObject>
#include <functional>

class QTreeWidget;
class QLabel;
class QTimer;
class QPushButton;

class ExportQueueDialog final : public QDialog
{
public:
    explicit ExportQueueDialog(ExportQueue &queue, const QJsonObject &jobSettings,
                              std::function<void()> cancelActiveCallback, QWidget *parent = nullptr);

private:
    void refresh();
    void addDestination();
    void retryFailed();
    void cancelPending();
    void cancelActive();

    ExportQueue &m_queue;
    QJsonObject m_jobSettings;
    std::function<void()> m_cancelActive;
    QTimer *m_refreshTimer = nullptr;
    QPushButton *m_cancelActiveButton = nullptr;
    QPushButton *m_retryButton = nullptr;
    QPushButton *m_retrySelectedButton = nullptr;
    QPushButton *m_cancelPendingButton = nullptr;
    QPushButton *m_cancelSelectedButton = nullptr;
    QPushButton *m_clearFinishedButton = nullptr;
    QTreeWidget *m_jobs = nullptr;
    QLabel *m_summary = nullptr;
};
