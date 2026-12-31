#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QByteArray>
#include <QString>
#include <QStringList>

class FfmpegExport
{
public:
    // Validates ffprobe JSON for a completed render: a video stream and positive duration are required.
    static bool validateProbeOutput(const QByteArray &data, QString *error = nullptr,
                                    double expectedDurationSeconds = 0.0);
    // Builds an FFmpeg command for timeline cuts and supported two-layer video Cross Dissolves.
    // Unsupported clip effects are rejected rather than silently omitted.
    // Builds a render command from an immutable export-queue job snapshot.
    // Returns the exact timeline duration used by the queue renderer, including nested clips.
    static qint64 durationMsFromJob(const QJsonObject &jobSettings);
    // Prevent an export destination from replacing any source used by the timeline,
    // including media inside nested sequences.
    static bool validateOutputPath(const QJsonArray &clips, const QString &outputPath,
                                   QString *error = nullptr);
    static bool buildArgumentsFromJob(const QJsonObject &jobSettings,
                                      const QString &outputPath,
                                      QStringList *arguments,
                                      QString *error = nullptr);
    static bool buildArguments(const QJsonArray &clips, int width, int height,
                               int fpsNumerator, int fpsDenominator,
                               const QString &outputPath, QStringList *arguments,
                               QString *error = nullptr, int qualityCrf = 23,
                               const QString &encodingPreset = "medium",
                               int audioBitrateKbps = 192, int audioSampleRate = 48000);
};
