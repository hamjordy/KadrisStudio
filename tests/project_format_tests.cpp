#include "project_format.h"

#include <QJsonDocument>
#include <QFile>
#include <QSaveFile>
#include <QTemporaryDir>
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
    // Exercise a realistic project save/reopen cycle, including nested sequences,
    // media paths, track settings and markers. QSaveFile mirrors the application's
    // atomic project-write strategy.
    QTemporaryDir projectDirectory;
    assert(projectDirectory.isValid());
    QJsonObject project = validDocument();
    project.insert("fps", 30.0);
    project.insert("projectName", "Nested Edit");
    project.insert("mediaFiles", QJsonArray{"Media/interview.mp4", "Media/music.wav"});
    const QJsonObject nestedChild{
        {"path", "Media/detail.mp4"}, {"track", 1}, {"start", 1250},
        {"duration", 2400}, {"sourceIn", 300}, {"playbackRate", 1.25}
    };
    const QJsonObject innerChild{
        {"path", "Media/closeup.mp4"}, {"track", 0}, {"start", 400},
        {"duration", 900}, {"sourceIn", 100}
    };
    const QJsonObject innerNest{
        {"path", "nest://sequence-43"}, {"nestedName", "Close-up"},
        {"nestedSequence", true}, {"nestedClips", QJsonArray{innerChild}},
        {"nestedTrackStates", QJsonArray{QJsonObject{{"muted", true}, {"volume", 0.6}}}}
    };
    QJsonObject nestedChildWithNest = nestedChild;
    nestedChildWithNest.insert("nestedClips", QJsonArray{innerNest});
    const QJsonObject nestedClip{
        {"path", "nest://sequence-42"}, {"nestedName", "Interview montage"},
        {"nestedSequence", true}, {"nestedClips", QJsonArray{nestedChildWithNest}},
        {"nestedTrackStates", QJsonArray{QJsonObject{{"muted", false}, {"volume", 0.8}}}}
    };
    project.insert("timelineClips", QJsonArray{nestedClip});
    project.insert("timelineMarkers", QJsonArray{QJsonObject{
        {"name", "Opening"}, {"position", 1800}, {"color", "#a78bfa"}
    }});
    project.insert("timelineTrackStates", QJsonArray{
        QJsonObject{{"track", 0}, {"muted", false}, {"solo", true}, {"volume", 0.75}},
        QJsonObject{{"track", 3}, {"muted", true}, {"solo", false}, {"volume", 1.0}}
    });

    const QString projectPath = projectDirectory.filePath("NestedEdit.kadris");
    QString saveError;
    assert(KadrisProject::writeDocumentAtomically(projectPath, project, &saveError));
    assert(saveError.isEmpty());

    // A failed write to an unavailable destination must not alter the last
    // successfully saved project.
    const QByteArray lastGoodProject = [&]() {
        QFile existing(projectPath);
        assert(existing.open(QIODevice::ReadOnly));
        return existing.readAll();
    }();
    const QString unavailablePath = projectDirectory.filePath("missing-folder/failed.kadris");
    assert(!KadrisProject::writeDocumentAtomically(unavailablePath, validDocument(), &saveError));
    assert(!saveError.isEmpty());
    QFile unchanged(projectPath);
    assert(unchanged.open(QIODevice::ReadOnly));
    assert(unchanged.readAll() == lastGoodProject);

    QFile input(projectPath);
    assert(input.open(QIODevice::ReadOnly));
    QJsonObject reopenedProject;
    QString reopenError;
    assert(KadrisProject::parseDocument(input.readAll(), &reopenedProject, &reopenError));
    assert(reopenError.isEmpty());
    assert(reopenedProject == project);
    const QJsonObject reopenedNested = reopenedProject.value("timelineClips").toArray().first().toObject();
    assert(reopenedNested.value("nestedClips").toArray().size() == 1);
    assert(reopenedNested.value("nestedTrackStates").toArray().first().toObject().value("volume").toDouble() == 0.8);
    const QJsonObject reopenedChild = reopenedNested.value("nestedClips").toArray().first().toObject();
    const QJsonObject reopenedInnerNest = reopenedChild.value("nestedClips").toArray().first().toObject();
    assert(reopenedInnerNest.value("nestedName").toString() == "Close-up");
    assert(reopenedInnerNest.value("nestedClips").toArray().first().toObject().value("path").toString() == "Media/closeup.mp4");
    assert(reopenedInnerNest.value("nestedTrackStates").toArray().first().toObject().value("muted").toBool());
    assert(reopenedProject.value("mediaFiles").toArray().at(0).toString() == "Media/interview.mp4");
    assert(reopenedProject.value("timelineTrackStates").toArray().size() == 2);

    return 0;
}
