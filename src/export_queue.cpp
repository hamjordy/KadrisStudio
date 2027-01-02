#include "export_queue.h"

#include <QUuid>
#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QtMath>

int ExportQueue::enqueue(const QString &label, const QString &outputPath,
                         const QJsonObject &settings)
{
    if (outputPath.trimmed().isEmpty() || QFileInfo(outputPath).isDir()) return -1;
    const QString normalizedOutput = QDir::cleanPath(
        QFileInfo(outputPath).absoluteFilePath());
    for (const Job &existing : m_jobs) {
        if (existing.status != Status::Queued && existing.status != Status::Running)
            continue;
        const QString existingOutput = QDir::cleanPath(
            QFileInfo(existing.outputPath).absoluteFilePath());
        // Only simultaneous/pending jobs conflict. A completed or failed destination
        // can be deliberately exported to again in a later queue operation.
        // KadrisStudio targets Windows, where paths are case-insensitive.
        if (QString::compare(normalizedOutput, existingOutput, Qt::CaseInsensitive) == 0)
            return -1;
    }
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
    QSet<QString> reservedDestinations;
    for (const Job &job : m_jobs) {
        if (job.status != Status::Queued && job.status != Status::Running)
            continue;
        reservedDestinations.insert(QDir::cleanPath(
            QFileInfo(job.outputPath).absoluteFilePath()).toCaseFolded());
    }

    int retried = 0;
    for (Job &job : m_jobs) {
        if (job.status != Status::Failed || QFileInfo(job.outputPath).isDir()) continue;
        const QString destination = QDir::cleanPath(
            QFileInfo(job.outputPath).absoluteFilePath()).toCaseFolded();
        if (reservedDestinations.contains(destination)) continue;
        reservedDestinations.insert(destination);
        job.status = Status::Queued;
        job.error.clear();
        ++retried;
    }
    return retried;
}

bool ExportQueue::retryFailed(int index)
{
    if (index < 0 || index >= m_jobs.size()
        || m_jobs[index].status != Status::Failed)
        return false;
    if (QFileInfo(m_jobs[index].outputPath).isDir()) return false;
    const QString destination = QDir::cleanPath(
        QFileInfo(m_jobs[index].outputPath).absoluteFilePath());
    for (int i = 0; i < m_jobs.size(); ++i) {
        if (i == index) continue;
        const Job &other = m_jobs.at(i);
        if (other.status != Status::Queued && other.status != Status::Running)
            continue;
        const QString otherDestination = QDir::cleanPath(
            QFileInfo(other.outputPath).absoluteFilePath());
        if (QString::compare(destination, otherDestination, Qt::CaseInsensitive) == 0)
            return false;
    }
    m_jobs[index].status = Status::Queued;
    m_jobs[index].error.clear();
    return true;
}

int ExportQueue::cancelPending()
{
    int cancelled = 0;
    for (Job &job : m_jobs) {
        if (job.status != Status::Queued) continue;
        job.status = Status::Cancelled;
        job.error.clear();
        ++cancelled;
    }
    return cancelled;
}

bool ExportQueue::cancelPending(int index)
{
    if (index < 0 || index >= m_jobs.size()
        || m_jobs[index].status != Status::Queued)
        return false;
    m_jobs[index].status = Status::Cancelled;
    m_jobs[index].error.clear();
    return true;
}

int ExportQueue::clearFinished()
{
    // MainWindow tracks the active job by index; never shift indices mid-render.
    if (hasRunningJob()) return 0;
    const int previousSize = m_jobs.size();
    for (int i = m_jobs.size() - 1; i >= 0; --i) {
        const Status status = m_jobs.at(i).status;
        if (status == Status::Succeeded || status == Status::Failed
            || status == Status::Cancelled)
            m_jobs.removeAt(i);
    }
    return previousSize - m_jobs.size();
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
    QSet<QString> reservedDestinations;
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
        const QJsonValue settingsValue = item.value("settings");
        const QJsonValue attemptsValue = item.value("attempts");
        const QJsonValue statusValue = item.value("status");
        const QJsonValue errorValue = item.value("error");
        job.settings = settingsValue.toObject();
        job.attempts = attemptsValue.toInt(0);
        job.error = errorValue.toString();
        const QString status = statusValue.toString("queued");
        const bool attemptsValid = !attemptsValue.isUndefined()
            ? attemptsValue.isDouble() && attemptsValue.toDouble() >= 0.0
                && attemptsValue.toDouble() <= 2147483647.0
                && qFloor(attemptsValue.toDouble()) == attemptsValue.toDouble()
            : true;
        if (job.id.isEmpty() || ids.contains(job.id) || job.outputPath.trimmed().isEmpty()
            || QFileInfo(job.outputPath).isDir()
            || !attemptsValid
            || (!settingsValue.isUndefined() && !settingsValue.isObject())
            || (!statusValue.isUndefined() && !statusValue.isString())
            || (!errorValue.isUndefined() && !errorValue.isString())) {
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
        if (job.status == Status::Queued) {
            // Restored pending jobs have not failed in the current session.
            // Do not display a stale error from an earlier interrupted attempt.
            job.error.clear();
            const QString destination = QDir::cleanPath(
                QFileInfo(job.outputPath).absoluteFilePath()).toCaseFolded();
            if (reservedDestinations.contains(destination)) {
                if (error) *error = QStringLiteral(
                    "Multiple pending export jobs target the same destination.");
                return false;
            }
            reservedDestinations.insert(destination);
        }
        restored.append(job);
    }
    m_jobs = restored;
    if (error) error->clear();
    return true;
}
