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

namespace KadrisProject {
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
