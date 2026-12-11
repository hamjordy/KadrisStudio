#include "export_queue.h"

#include <QUuid>
#include <QSet>

int ExportQueue::enqueue(const QString &label, const QString &outputPath,
                         const QJsonObject &settings)
{
    if (outputPath.trimmed().isEmpty()) return -1;
    Job job;
    job.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    job.label = label.trimmed().isEmpty() ? outputPath : label.trimmed();
    job.outputPath = outputPath;
    job.settings = settings;
    m_jobs.append(job);
    return m_jobs.size() - 1;
}

int ExportQueue::startNext()
{
    if (hasRunningJob()) return -1;
    for (int i = 0; i < m_jobs.size(); ++i) {
        Job &job = m_jobs[i];
        if (job.status != Status::Queued) continue;
        job.status = Status::Running;
        ++job.attempts;
        job.error.clear();
        return i;
    }
    return -1;
}

bool ExportQueue::finish(int index, bool succeeded, const QString &error, bool cancelled)
{
    if (index < 0 || index >= m_jobs.size()
        || m_jobs[index].status != Status::Running)
        return false;
    m_jobs[index].status = cancelled ? Status::Cancelled
        : (succeeded ? Status::Succeeded : Status::Failed);
    m_jobs[index].error = (succeeded || cancelled) ? QString() : error;
    return true;
}

int ExportQueue::retryFailed()
{
    int retried = 0;
    for (Job &job : m_jobs) {
        if (job.status != Status::Failed) continue;
        job.status = Status::Queued;
        job.error.clear();
        ++retried;
    }
    return retried;
}

int ExportQueue::cancelPending()
{
    int cancelled = 0;
    for (Job &job : m_jobs) {
        if (job.status != Status::Queued) continue;
        job.status = Status::Cancelled;
        ++cancelled;
    }
    return cancelled;
}

bool ExportQueue::hasRunningJob() const
{
    for (const Job &job : m_jobs)
        if (job.status == Status::Running) return true;
    return false;
}

int ExportQueue::count(Status status) const
{
    int result = 0;
    for (const Job &job : m_jobs)
        if (job.status == status) ++result;
    return result;
}

QString ExportQueue::statusName(Status status)
{
    switch (status) {
    case Status::Queued: return QStringLiteral("queued");
    case Status::Running: return QStringLiteral("running");
    case Status::Succeeded: return QStringLiteral("succeeded");
    case Status::Failed: return QStringLiteral("failed");
    case Status::Cancelled: return QStringLiteral("cancelled");
    }
    return QStringLiteral("failed");
}

QJsonArray ExportQueue::toJson() const
{
    QJsonArray result;
    for (const Job &job : m_jobs) {
        QJsonObject item{
            {"id", job.id}, {"label", job.label}, {"outputPath", job.outputPath},
            {"settings", job.settings}, {"status", statusName(job.status)},
            {"attempts", job.attempts}, {"error", job.error}
        };
        // A running process cannot survive an application restart. Persist it as
        // queued so the user can safely resume the interrupted item.
        if (job.status == Status::Running)
            item.insert("status", statusName(Status::Queued));
        result.append(item);
    }
    return result;
}

bool ExportQueue::restore(const QJsonArray &data, QString *error)
{
    QVector<Job> restored;
    QSet<QString> ids;
    for (const QJsonValue &value : data) {
        if (!value.isObject()) {
            if (error) *error = QStringLiteral("An export queue entry is not an object.");
            return false;
        }
        const QJsonObject item = value.toObject();
        Job job;
        job.id = item.value("id").toString();
        job.label = item.value("label").toString();
        job.outputPath = item.value("outputPath").toString();
        job.settings = item.value("settings").toObject();
        job.attempts = item.value("attempts").toInt(0);
        job.error = item.value("error").toString();
        const QString status = item.value("status").toString("queued");
        if (job.id.isEmpty() || ids.contains(job.id) || job.outputPath.trimmed().isEmpty()
            || job.attempts < 0) {
            if (error) *error = QStringLiteral("An export queue entry has invalid or duplicate data.");
            return false;
        }
        ids.insert(job.id);
        if (status == "queued" || status == "running") job.status = Status::Queued;
        else if (status == "succeeded") job.status = Status::Succeeded;
        else if (status == "failed") job.status = Status::Failed;
        else if (status == "cancelled") job.status = Status::Cancelled;
        else {
            if (error) *error = QStringLiteral("An export queue entry has an unknown status.");
            return false;
        }
        restored.append(job);
    }
    m_jobs = restored;
    if (error) error->clear();
    return true;
}
