#pragma once

#include "export_queue.h"

#include <QDialog>

class QTreeWidget;
class QLabel;

class ExportQueueDialog final : public QDialog
{
public:
    explicit ExportQueueDialog(ExportQueue &queue, QWidget *parent = nullptr);

private:
    void refresh();
    void addDestination();
    void retryFailed();
    void cancelPending();

    ExportQueue &m_queue;
    QTreeWidget *m_jobs = nullptr;
    QLabel *m_summary = nullptr;
};
