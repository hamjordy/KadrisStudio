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
    m_retryButton = new QPushButton(queueText("Retry failed"), this);
    m_retrySelectedButton = new QPushButton(queueText("Retry selected"), this);
    m_cancelPendingButton = new QPushButton(queueText("Cancel pending"), this);
    m_cancelSelectedButton = new QPushButton(queueText("Cancel selected"), this);
    m_clearFinishedButton = new QPushButton(queueText("Clear finished"), this);
    m_cancelActiveButton = new QPushButton(queueText("Cancel active export"), this);
    auto *closeButton = new QPushButton(queueText("Close"), this);
    buttons->addWidget(addButton);
    buttons->addWidget(m_retryButton);
    buttons->addWidget(m_retrySelectedButton);
    buttons->addWidget(m_cancelPendingButton);
    buttons->addWidget(m_cancelSelectedButton);
    buttons->addWidget(m_clearFinishedButton);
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
    connect(m_retryButton, &QPushButton::clicked, this, [this]() { retryFailed(); });
    connect(m_retrySelectedButton, &QPushButton::clicked, this, [this]() {
        const int index = m_jobs->currentIndex().row();
        if (index >= 0 && index < m_queue.jobs().size()
            && !m_queue.retryFailed(index)) {
            QMessageBox::warning(this, queueText("Retry unavailable"),
                queueText("This export cannot be retried because another queued or running export uses the same destination. Choose a different destination."));
        }
        refresh();
    });
    connect(m_cancelPendingButton, &QPushButton::clicked, this, [this]() { cancelPending(); });
    connect(m_cancelSelectedButton, &QPushButton::clicked, this, [this]() {
        const int index = m_jobs->currentIndex().row();
        if (index < 0 || index >= m_queue.jobs().size()
            || m_queue.jobs().at(index).status != ExportQueue::Status::Queued)
            return;
        const QString destination = m_queue.jobs().at(index).outputPath;
        const auto answer = QMessageBox::question(
            this, queueText("Cancel selected export"),
            QString("%1\n%2").arg(queueText("Cancel this pending export?"), destination),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer == QMessageBox::Yes) m_queue.cancelPending(index);
        refresh();
    });
    connect(m_clearFinishedButton, &QPushButton::clicked, this, [this]() {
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
    const int previousSelection = m_jobs->currentIndex().row();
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
    if (previousSelection >= 0 && previousSelection < m_jobs->topLevelItemCount())
        m_jobs->setCurrentItem(m_jobs->topLevelItem(previousSelection));
    const int queued = m_queue.count(ExportQueue::Status::Queued);
    const int running = m_queue.count(ExportQueue::Status::Running);
    const int succeeded = m_queue.count(ExportQueue::Status::Succeeded);
    const int failed = m_queue.count(ExportQueue::Status::Failed);
    const int cancelled = m_queue.count(ExportQueue::Status::Cancelled);
    m_summary->setText(QString("%1  |  %2: %3  |  %4: %5  |  %6: %7  |  %8: %9  |  %10: %11")
        .arg(jobs.size())
        .arg(queueText("Queued")).arg(queued)
        .arg(queueText("Running")).arg(running)
        .arg(queueText("Succeeded")).arg(succeeded)
        .arg(queueText("Failed")).arg(failed)
        .arg(queueText("Cancelled")).arg(cancelled));
    const int selectedIndex = m_jobs->currentIndex().row();
    m_retryButton->setEnabled(failed > 0);
    m_retrySelectedButton->setEnabled(selectedIndex >= 0
        && selectedIndex < jobs.size()
        && jobs.at(selectedIndex).status == ExportQueue::Status::Failed);
    m_cancelPendingButton->setEnabled(queued > 0);
    m_cancelSelectedButton->setEnabled(selectedIndex >= 0
        && selectedIndex < jobs.size()
        && jobs.at(selectedIndex).status == ExportQueue::Status::Queued);
    m_clearFinishedButton->setEnabled(running == 0 && succeeded + failed + cancelled > 0);
    m_cancelActiveButton->setEnabled(running > 0 && static_cast<bool>(m_cancelActive));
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
    const int failedBefore = m_queue.count(ExportQueue::Status::Failed);
    const int retried = m_queue.retryFailed();
    const int skipped = failedBefore - retried;
    if (skipped > 0) {
        QMessageBox::information(
            this, queueText("Some exports were not retried"),
            queueText("%1 failed export(s) could not be retried because their destinations are already reserved by queued or running exports.")
                .arg(skipped));
    }
    refresh();
}

void ExportQueueDialog::cancelPending()
{
    const int pending = m_queue.count(ExportQueue::Status::Queued);
    if (pending == 0) return;
    const auto answer = QMessageBox::question(
        this, queueText("Cancel pending exports"),
        queueText("Cancel all %1 pending export(s)?").arg(pending),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) return;
    m_queue.cancelPending();
    refresh();
}

void ExportQueueDialog::cancelActive()
{
    if (!m_cancelActive || m_queue.count(ExportQueue::Status::Running) == 0) return;
    const auto answer = QMessageBox::question(
        this, queueText("Cancel active export"),
        queueText("Cancel the export that is currently rendering?"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) return;
    m_cancelActive();
    m_cancelActiveButton->setEnabled(false);
}
