#include "project_format.h"

#include <QJsonDocument>\n#include <QFile>\n#include <QSaveFile>\n#include <QTemporaryDir>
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
    for (int version = 1; version <= 6; ++version) {
        const QJsonObject original = validDocument(version);
        assert(KadrisProject::isSupportedDocument(original));
        const QByteArray saved = QJsonDocument(original).toJson(QJsonDocument::Compact);
        QJsonObject reopened;
        QString error;
        assert(KadrisProject::parseDocument(saved, &reopened, &error));
        assert(error.isEmpty());
        assert(reopened == original);
    }

    QJsonObject untouched{{"keep", true}};
    assert(!KadrisProject::parseDocument("{broken json", &untouched));
    assert(untouched.value("keep").toBool());
    assert(!KadrisProject::parseDocument("[]", &untouched));
    assert(!KadrisProject::parseDocument("{}", &untouched));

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
