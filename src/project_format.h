#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>

namespace KadrisProject {
inline bool containsOnly(const QJsonArray &array, QJsonValue::Type expected)
{
    for (const QJsonValue &value : array) {
        if (value.type() != expected) return false;
    }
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
} // namespace KadrisProject
