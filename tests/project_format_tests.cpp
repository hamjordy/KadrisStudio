#include "project_format.h"

#include <QJsonObject>
#include <cassert>

static QJsonObject validDocument(int version = 6)
{
    return QJsonObject{
        {"format", "kadris-project"},
        {"formatVersion", version},
        {"projectName", "Regression Project"},
        {"mediaFiles", QJsonArray{}},
        {"timelineClips", QJsonArray{}},
        {"timelineMarkers", QJsonArray{}},
        {"timelineTrackStates", QJsonArray{}}
    };
}

int main()
{
    for (int version = 1; version <= 6; ++version)
        assert(KadrisProject::isSupportedDocument(validDocument(version)));

    assert(!KadrisProject::isSupportedDocument(QJsonObject{}));
    auto invalid = validDocument();
    invalid.insert("format", "other-format");
    assert(!KadrisProject::isSupportedDocument(invalid));
    invalid = validDocument(); invalid.insert("formatVersion", 0);
    assert(!KadrisProject::isSupportedDocument(invalid));
    invalid = validDocument(); invalid.insert("formatVersion", 7);
    assert(!KadrisProject::isSupportedDocument(invalid));
    invalid = validDocument(); invalid.insert("formatVersion", 6.5);
    assert(!KadrisProject::isSupportedDocument(invalid));
    invalid = validDocument(); invalid.insert("formatVersion", "6");
    assert(!KadrisProject::isSupportedDocument(invalid));

    invalid = validDocument(); invalid.remove("timelineClips");
    assert(!KadrisProject::isSupportedDocument(invalid));
    invalid = validDocument(); invalid.insert("mediaFiles", QJsonObject{});
    assert(!KadrisProject::isSupportedDocument(invalid));
    invalid = validDocument(); invalid.insert("mediaFiles", QJsonArray{42});
    assert(!KadrisProject::isSupportedDocument(invalid));
    invalid = validDocument(); invalid.insert("timelineClips", QJsonArray{"not a clip"});
    assert(!KadrisProject::isSupportedDocument(invalid));
    invalid = validDocument(); invalid.insert("timelineMarkers", QJsonArray{false});
    assert(!KadrisProject::isSupportedDocument(invalid));
    invalid = validDocument(); invalid.insert("timelineTrackStates", QJsonArray{QString("bad")});
    assert(!KadrisProject::isSupportedDocument(invalid));
    return 0;
}
