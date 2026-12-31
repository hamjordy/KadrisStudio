#include "project_media_collection.h"

#include <QTemporaryDir>
#include <QJsonArray>
#include <QJsonObject>
#include <cassert>

int main()
{
    QTemporaryDir temp;
    assert(temp.isValid());

    const QString sourceA = temp.filePath("camera-a/clip.mp4");
    const QString sourceB = temp.filePath("camera-b/clip.mp4");
    assert(QDir().mkpath(QFileInfo(sourceA).absolutePath()));
    assert(QDir().mkpath(QFileInfo(sourceB).absolutePath()));
    QFile fileA(sourceA);
    assert(fileA.open(QIODevice::WriteOnly));
    fileA.write("camera-a");
    fileA.close();
    QFile fileB(sourceB);
    assert(fileB.open(QIODevice::WriteOnly));
    fileB.write("camera-b");
    fileB.close();

    const QJsonArray nestedTimeline{
        QJsonObject{{"path", sourceA}, {"nestedClips", QJsonArray{
            QJsonObject{{"path", sourceB}},
            QJsonObject{{"path", "nest://99"}, {"nestedSequence", true}, {"nestedClips", QJsonArray{
                QJsonObject{{"path", sourceA}}
            }}}
        }}}
    };
    const QStringList nestedPaths =
        ProjectMediaCollection::collectReferencedMediaPaths(nestedTimeline);
    assert(nestedPaths.size() == 3);
    assert(nestedPaths.contains(sourceA));
    assert(nestedPaths.contains(sourceB));

    const QString destination = temp.filePath("Project/Media");
    QHash<QString, QString> mapping;
    QStringList missing;
    QString error;
    QStringList repeatedSourcePaths{sourceA, sourceB, sourceA};
#ifdef Q_OS_WIN
    // Windows paths are case-insensitive, including differently-cased references.
    repeatedSourcePaths.append(sourceA.toUpper());
#endif
    assert(ProjectMediaCollection::copyReferencedMedia(
        repeatedSourcePaths, destination, &mapping, &missing, &error));
    assert(missing.isEmpty());
    assert(mapping.size() == 2);
    assert(QFileInfo::exists(mapping.value(QFileInfo(sourceA).canonicalFilePath())));
    assert(QFileInfo::exists(mapping.value(QFileInfo(sourceB).canonicalFilePath())));
    assert(QFileInfo(mapping.value(QFileInfo(sourceA).canonicalFilePath())).fileName()
        == QStringLiteral("clip.mp4"));
    assert(QFileInfo(mapping.value(QFileInfo(sourceB).canonicalFilePath())).fileName()
        == QStringLiteral("clip (2).mp4"));

    // Copying into the source folder must not duplicate a file, even when path casing differs. 
    QHash<QString, QString> sameFolderMapping;
    QStringList sameFolderMissing;
    QString sameFolderError;
    assert(ProjectMediaCollection::copyReferencedMedia(
        {sourceA}, QFileInfo(sourceA).absolutePath(),
        &sameFolderMapping, &sameFolderMissing, &sameFolderError));
    assert(sameFolderMapping.value(QFileInfo(sourceA).canonicalFilePath())
        == QFileInfo(sourceA).canonicalFilePath());
    assert(!QFileInfo::exists(QFileInfo(sourceA).absolutePath()
        + QStringLiteral("/clip (2).mp4")));

    // Input order and repeated references must not change the chosen filenames.
    QHash<QString, QString> reversedMapping;
    QStringList reversedMissing;
    QString reversedError;
    assert(ProjectMediaCollection::copyReferencedMedia(
        {sourceB, sourceA, sourceB}, temp.filePath("Project/Reversed"),
        &reversedMapping, &reversedMissing, &reversedError));
    assert(QFileInfo(reversedMapping.value(QFileInfo(sourceA).canonicalFilePath())).fileName()
        == QStringLiteral("clip.mp4"));
    assert(QFileInfo(reversedMapping.value(QFileInfo(sourceB).canonicalFilePath())).fileName()
        == QStringLiteral("clip (2).mp4"));

    const QString missingPath = temp.filePath("not-found.mov");
    assert(!ProjectMediaCollection::copyReferencedMedia(
        {sourceA, missingPath, missingPath, missingPath.toUpper()},
        temp.filePath("Other/Media"),
        &mapping, &missing, &error));
    assert(missing.size() == 1);
    assert(missing.first() == QDir::cleanPath(missingPath));
    assert(!QDir().exists(temp.filePath("Other/Media")));
    return 0;
}
