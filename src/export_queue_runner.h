#pragma once

#include <QObject>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <string>

class QProcess;

class ExportQueueRunner final : public QObject
{
    Q_OBJECT
public:
    explicit ExportQueueRunner(QObject *parent = nullptr);
    bool start(const QJsonObject &settings, const QString &outputPath, QString *error = nullptr);
    void cancel();
    bool isRunning() const;
    static qint64 durationToMicroseconds(qint64 durationMs);
    // Remove incomplete temporary MP4s left by an interrupted render for this destination.
    static int cleanupInterruptedTemporaryFiles(const QString &outputPath);

signals:
    void progressChanged(int permille);
    void finished(bool succeeded, bool cancelled, const QString &error);

private:
    void complete(bool succeeded, const QString &error = {}, bool cancelled = false);
    bool verifyAndInstall(QString *error);
    QProcess *m_process = nullptr;
    QString m_outputPath;
    QString m_tempPath;
    QString m_ffmpegPath;
    bool m_completed = false;
    bool m_cancelRequested = false;
    qint64 m_totalDurationUs = 0;
    int m_lastProgressPermille = -1;
    std::string m_progressBuffer;
};
