#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QVector>

class ExportQueue
{
public:
    enum class Status { Queued, Running, Succeeded, Failed, Cancelled };
    struct Job {
        QString id;
        QString label;
        QString outputPath;
        QJsonObject settings;
        Status status = Status::Queued;
        int attempts = 0;
        QString error;
    };

    int enqueue(const QString &label, const QString &outputPath,
                const QJsonObject &settings = {});
    int startNext();
    bool finish(int index, bool succeeded, const QString &error = {}, bool cancelled = false);
    int retryFailed();
    bool retryFailed(int index);
    int cancelPending();
    bool cancelPending(int index);
    int clearFinished();
    bool hasRunningJob() const;
    int count(Status status) const;
    const QVector<Job> &jobs() const { return m_jobs; }

    QJsonArray toJson() const;
    bool restore(const QJsonArray &data, QString *error = nullptr);

    static QString statusName(Status status);

private:
    QVector<Job> m_jobs;
};
