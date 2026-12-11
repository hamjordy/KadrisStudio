#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QString>
#include <QJsonObject>
#include <QJsonValue>
#include <QSaveFile>
#include <QIODevice>
#include <QPair>
#include <QVector>
#include <QtGlobal>
#include <cmath>
#include <limits>

namespace KadrisProject {
inline constexpr int MaximumNestedSequenceDepth = 8;

inline bool canOpenNestedSequenceAtDepth(int currentDepth)
{
    return currentDepth >= 0 && currentDepth < MaximumNestedSequenceDepth;
}
inline bool containsOnly(const QJsonArray &array, QJsonValue::Type expected)
{
    for (const QJsonValue &value : array) {
        if (value.type() != expected) return false;
    }
    return true;
}

inline bool isSupportedDocument(const QJsonObject &root);

inline bool parseDocument(const QByteArray &data, QJsonObject *root, QString *errorMessage = nullptr)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (errorMessage) *errorMessage = parseError.errorString();
        return false;
    }
    const QJsonObject parsed = document.object();
    if (!isSupportedDocument(parsed)) {
        if (errorMessage) *errorMessage = QStringLiteral("Unsupported or malformed Kadris Studio project");
        return false;
    }
    if (root) *root = parsed;
    if (errorMessage) errorMessage->clear();
    return true;
}

inline bool isSupportedDocument(const QJsonObject &root)
{
    if (root.value("format").toString() != QStringLiteral("kadris-project"))
        return false;

    const QJsonValue versionValue = root.value("formatVersion");
    if (!versionValue.isDouble()) return false;
    const double versionNumber = versionValue.toDouble(-1.0);
    if (versionNumber < 1.0 || versionNumber > 6.0
        || versionNumber != static_cast<int>(versionNumber)) return false;

    const QJsonValue media = root.value("mediaFiles");
    const QJsonValue clips = root.value("timelineClips");
    const QJsonValue markers = root.value("timelineMarkers");
    const QJsonValue tracks = root.value("timelineTrackStates");
    if (!media.isArray() || !clips.isArray()
        || !markers.isArray() || !tracks.isArray()) return false;

    return containsOnly(media.toArray(), QJsonValue::String)
        && containsOnly(clips.toArray(), QJsonValue::Object)
        && containsOnly(markers.toArray(), QJsonValue::Object)
        && containsOnly(tracks.toArray(), QJsonValue::Object);
}


inline bool rebuildRootTimelineFromNestedEdits(
    const QVector<QPair<QJsonObject, int>> &editStack,
    const QJsonArray &currentClips,
    const QJsonArray &currentTrackStates,
    QJsonArray *rootClips,
    QJsonArray *rootMarkers,
    QJsonArray *rootTrackStates,
    QString *errorMessage = nullptr)
{
    if (editStack.isEmpty() || !rootClips || !rootMarkers || !rootTrackStates) {
        if (errorMessage) *errorMessage = QStringLiteral("No nested edit context is available");
        return false;
    }

    QJsonArray editedClips = currentClips;
    QJsonArray editedTrackStates = currentTrackStates;
    QJsonObject rebuiltRoot;

    for (int depth = editStack.size() - 1; depth >= 0; --depth) {
        const QJsonObject parentState = editStack.at(depth).first;
        const int parentClipId = editStack.at(depth).second;
        QJsonArray parentClips = parentState.value("clips").toArray();
        bool foundParent = false;

        for (int i = 0; i < parentClips.size(); ++i) {
            QJsonObject parentClip = parentClips.at(i).toObject();
            if (parentClip.value("id").toInt() != parentClipId) continue;

            parentClip.insert("nestedClips", editedClips);
            parentClip.insert("nestedTrackStates", editedTrackStates);
            qint64 nestedEnd = 0;
            for (const QJsonValue &childValue : editedClips) {
                const QJsonObject child = childValue.toObject();
                const double rawStart = child.value("timelineStartMs").toDouble(0.0);
                const double rawDuration = child.value("durationMs").toDouble(0.0);
                if (!std::isfinite(rawStart) || !std::isfinite(rawDuration)
                    || rawStart < 0.0 || rawDuration < 0.0) continue;
                constexpr double qint64Limit = 9223372036854775808.0;
                const qint64 start = rawStart >= qint64Limit
                    ? std::numeric_limits<qint64>::max() : static_cast<qint64>(rawStart);
                const qint64 duration = rawDuration >= qint64Limit
                    ? std::numeric_limits<qint64>::max() : static_cast<qint64>(rawDuration);
                const qint64 end = duration > std::numeric_limits<qint64>::max() - start
                    ? std::numeric_limits<qint64>::max() : start + duration;
                nestedEnd = qMax(nestedEnd, end);
            }
            const qint64 nestedDuration = qMax<qint64>(1000, nestedEnd);
            parentClip.insert("durationMs", static_cast<double>(nestedDuration));
            parentClip.insert("sourceDurationMs", static_cast<double>(nestedDuration));
            parentClips.replace(i, parentClip);
            foundParent = true;
            break;
        }

        if (!foundParent) {
            if (errorMessage) *errorMessage = QStringLiteral("Parent nested clip is missing");
            return false;
        }

        QJsonObject updatedParentState = parentState;
        updatedParentState.insert("clips", parentClips);
        editedClips = parentClips;
        editedTrackStates = parentState.value("tracks").toArray();
        if (depth == 0) rebuiltRoot = updatedParentState;
    }

    *rootClips = editedClips;
    *rootMarkers = rebuiltRoot.value("markers").toArray();
    *rootTrackStates = rebuiltRoot.value("tracks").toArray();
    if (errorMessage) errorMessage->clear();
    return true;
}

inline bool writeDocumentAtomically(const QString &path, const QJsonObject &root,
                                    QString *errorMessage = nullptr)
{
    if (!isSupportedDocument(root)) {
        if (errorMessage) *errorMessage = QStringLiteral("Refusing to write an invalid Kadris Studio project");
        return false;
    }

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (errorMessage) *errorMessage = file.errorString();
        return false;
    }

    const QByteArray data = QJsonDocument(root).toJson(QJsonDocument::Indented);
    if (file.write(data) != data.size()) {
        if (errorMessage) *errorMessage = file.errorString();
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        if (errorMessage) *errorMessage = file.errorString();
        return false;
    }
    if (errorMessage) errorMessage->clear();
    return true;
}
} // namespace KadrisProject
