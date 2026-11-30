#pragma once

#include <QJsonObject>

namespace KadrisProject {
inline bool isSupportedDocument(const QJsonObject &root)
{
    if (root.value("format").toString() != QStringLiteral("kadris-project"))
        return false;
    const int version = root.value("formatVersion").toInt(-1);
    return version >= 1 && version <= 6;
}
} // namespace KadrisProject
