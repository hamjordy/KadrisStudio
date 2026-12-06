#pragma once

#include "export_queue.h"

#include <QDialog>
#include <QJsonObject>

class QTreeWidget;
class QLabel;

class ExportQueueDialog final : public QDialog
{
public:
    explicit ExportQueueDialog(ExportQueue &queue, const QJsonObject &jobSettings,
                              QWidget *parent = nullptr);

private:
    void refresh();
    void addDestination();
    void retryFailed();
    void cancelPending();

    ExportQueue &m_queue;
    QJsonObject m_jobSettings;
    QTreeWidget *m_jobs = nullptr;
    QLabel *m_summary = nullptr;
};
