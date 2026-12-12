#include "export_queue_dialog.h"
#include "language_settings.h"

#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QAbstractItemView>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QTimer>
#include <utility>
#include <QVBoxLayout>

namespace {
QString queueText(const QString &source)
{
    return KadrisLanguage::uiText(
        qApp->property("kadrisLanguage").toString(), source);
}

QString displayStatus(ExportQueue::Status status)
{
    switch (status) {
    case ExportQueue::Status::Queued: return queueText("Queued");
    case ExportQueue::Status::Running: return queueText("Running");
    case ExportQueue::Status::Succeeded: return queueText("Succeeded");
    case ExportQueue::Status::Failed: return queueText("Failed");
    case ExportQueue::Status::Cancelled: return queueText("Cancelled");
    }
    return queueText("Failed");
}
}

ExportQueueDialog::ExportQueueDialog(ExportQueue &queue, const QJsonObject &jobSettings,
                                     std::function<void()> cancelActiveCallback, QWidget *parent)
    : QDialog(parent), m_queue(queue), m_jobSettings(jobSettings),
      m_cancelActive(std::move(cancelActiveCallback))
{
    setWindowTitle(queueText("Export Queue"));
    setMinimumSize(760, 420);

    auto *layout = new QVBoxLayout(this);
    m_summary = new QLabel(this);
    layout->addWidget(m_summary);

    m_jobs = new QTreeWidget(this);
    m_jobs->setColumnCount(4);
    m_jobs->setHeaderLabels({
        queueText("Output file"), queueText("Status"),
        queueText("Attempts"), queueText("Details")
    });
    m_jobs->setRootIsDecorated(false);
    m_jobs->setAlternatingRowColors(true);
    m_jobs->setSelectionMode(QAbstractItemView::SingleSelection);
    m_jobs->header()->setStretchLastSection(true);
    layout->addWidget(m_jobs, 1);

    auto *buttons = new QHBoxLayout();
    auto *addButton = new QPushButton(queueText("Add MP4 destination..."), this);
    auto *retryButton = new QPushButton(queueText("Retry failed"), this);
    auto *cancelButton = new QPushButton(queueText("Cancel pending"), this);
    auto *clearFinishedButton = new QPushButton(queueText("Clear finished"), this);
    m_cancelActiveButton = new QPushButton(queueText("Cancel active export"), this);
    auto *closeButton = new QPushButton(queueText("Close"), this);
    buttons->addWidget(addButton);
    buttons->addWidget(retryButton);
    buttons->addWidget(cancelButton);
    buttons->addWidget(clearFinishedButton);
    buttons->addWidget(m_cancelActiveButton);
    buttons->addStretch();
    buttons->addWidget(closeButton);
    layout->addLayout(buttons);

    auto *note = new QLabel(queueText(
        "Queued exports start automatically when you close this window. Jobs are rendered one at a time."), this);
    note->setWordWrap(true);
    note->setObjectName("mutedLabel");
    layout->addWidget(note);

    connect(addButton, &QPushButton::clicked, this, [this]() { addDestination(); });
    connect(retryButton, &QPushButton::clicked, this, [this]() { retryFailed(); });
    connect(cancelButton, &QPushButton::clicked, this, [this]() { cancelPending(); });
    connect(clearFinishedButton, &QPushButton::clicked, this, [this]() {
        m_queue.clearFinished();
        refresh();
    });
    connect(m_cancelActiveButton, &QPushButton::clicked, this, [this]() { this->cancelActive(); });
    connect(closeButton, &QPushButton::clicked, this, &QDialog::accept);
    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setInterval(500);
    connect(m_refreshTimer, &QTimer::timeout, this, [this]() { refresh(); });
    m_refreshTimer->start();
    refresh();
}

void ExportQueueDialog::refresh()
{
    m_jobs->clear();
    const auto &jobs = m_queue.jobs();
    for (const ExportQueue::Job &job : jobs) {
        auto *item = new QTreeWidgetItem(m_jobs);
        item->setText(0, job.outputPath);
        item->setText(1, displayStatus(job.status));
        item->setText(2, QString::number(job.attempts));
        item->setText(3, job.error);
        item->setToolTip(0, job.outputPath);
        item->setToolTip(3, job.error);
    }
    m_summary->setText(QString("%1  |  %2: %3  |  %4: %5  |  %6: %7  |  %8: %9")
        .arg(jobs.size())
        .arg(queueText("Queued")).arg(m_queue.count(ExportQueue::Status::Queued))
        .arg(queueText("Running")).arg(m_queue.count(ExportQueue::Status::Running))
        .arg(queueText("Succeeded")).arg(m_queue.count(ExportQueue::Status::Succeeded))
        .arg(queueText("Failed")).arg(m_queue.count(ExportQueue::Status::Failed)));
    m_cancelActiveButton->setEnabled(
        m_queue.count(ExportQueue::Status::Running) > 0 && static_cast<bool>(m_cancelActive));
}

void ExportQueueDialog::addDestination()
{
    const QStringList profiles = {
        queueText("Balanced (Full HD)"),
        queueText("Web (HD)"),
        queueText("Archive (4K)")
    };
    bool accepted = false;
    const QString selected = QInputDialog::getItem(
        this, queueText("Queue Export Settings"),
        queueText("Choose the export profile for this queue item:"),
        profiles, 0, false, &accepted);
    if (!accepted) return;

    QJsonObject jobSettings = m_jobSettings;
    if (selected == profiles.at(1)) {
        jobSettings.insert("width", 1280);
        jobSettings.insert("height", 720);
        jobSettings.insert("qualityCrf", 26);
        jobSettings.insert("encodingPreset", "fast");
        jobSettings.insert("audioBitrateKbps", 128);
    } else if (selected == profiles.at(2)) {
        jobSettings.insert("width", 3840);
        jobSettings.insert("height", 2160);
        jobSettings.insert("qualityCrf", 18);
        jobSettings.insert("encodingPreset", "slow");
        jobSettings.insert("audioBitrateKbps", 320);
    } else {
        jobSettings.insert("width", 1920);
        jobSettings.insert("height", 1080);
        jobSettings.insert("qualityCrf", 23);
        jobSettings.insert("encodingPreset", "medium");
        jobSettings.insert("audioBitrateKbps", 192);
    }
    jobSettings.insert("audioSampleRateHz", 48000);

    QString path = QFileDialog::getSaveFileName(
        this, queueText("Select an MP4 destination"),
        "KadrisStudio-Export.mp4", queueText("MP4 Video (*.mp4)"));
    if (path.isEmpty()) return;
    if (QFileInfo(path).suffix().compare("mp4", Qt::CaseInsensitive) != 0)
        path += ".mp4";
    if (m_queue.enqueue(QFileInfo(path).fileName(), path, jobSettings) < 0) {
        QMessageBox::warning(this, queueText("Destination already queued"),
            queueText("An export to this destination is already queued or running. Choose a different file."));
        return;
    }
    refresh();
}

void ExportQueueDialog::retryFailed()
{
    m_queue.retryFailed();
    refresh();
}

void ExportQueueDialog::cancelPending()
{
    m_queue.cancelPending();
    refresh();
}

void ExportQueueDialog::cancelActive()
{
    if (!m_cancelActive || m_queue.count(ExportQueue::Status::Running) == 0) return;
    m_cancelActive();
    m_cancelActiveButton->setEnabled(false);
}
