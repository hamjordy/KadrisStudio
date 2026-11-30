#include "project_format.h"

#include <QJsonObject>
#include <cassert>

int main()
{
    for (int version = 1; version <= 6; ++version) {
        const QJsonObject valid{
            {"format", "kadris-project"},
            {"formatVersion", version},
            {"projectName", "Regression Project"}
        };
        assert(KadrisProject::isSupportedDocument(valid));
    }

    assert(!KadrisProject::isSupportedDocument(QJsonObject{}));
    assert(!KadrisProject::isSupportedDocument(
        QJsonObject{{"format", "other-format"}, {"formatVersion", 6}}));
    assert(!KadrisProject::isSupportedDocument(
        QJsonObject{{"format", "kadris-project"}, {"formatVersion", 0}}));
    assert(!KadrisProject::isSupportedDocument(
        QJsonObject{{"format", "kadris-project"}, {"formatVersion", 7}}));
    assert(!KadrisProject::isSupportedDocument(
        QJsonObject{{"format", "kadris-project"}, {"formatVersion", "6"}}));
    return 0;
}
