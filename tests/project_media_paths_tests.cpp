#include "project_media_paths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <cassert>

int main()
{
    QTemporaryDir temp;
    assert(temp.isValid());

    // Media extension matching is case-insensitive and includes GIF stills.
    assert(ProjectMediaPaths::isSupportedMediaFile(QStringLiteral("intro.gif")));
    assert(ProjectMediaPaths::isSupportedMediaFile(QStringLiteral("INTRO.GIF")));
    assert(ProjectMediaPaths::isSupportedMediaFile(QStringLiteral("poster.webp")));
    assert(ProjectMediaPaths::isSupportedMediaFile(QStringLiteral("voice.opus")));
    assert(ProjectMediaPaths::isSupportedMediaFile(QStringLiteral("voice.aif")));
    assert(!ProjectMediaPaths::isSupportedMediaFile(QStringLiteral("notes.txt")));


    // Build a portable project folder with media stored beside the project.
    const QString originalProjectDir = temp.filePath("OriginalProject");
    const QString originalMediaDir = originalProjectDir + "/Media";
    assert(QDir().mkpath(originalMediaDir));
    const QString originalProject = originalProjectDir + "/edit.kadris";
    const QString originalMedia = originalMediaDir + "/clip.mp4";

    QFile mediaFile(originalMedia);
    assert(mediaFile.open(QIODevice::WriteOnly));
    mediaFile.write("portable-media-fixture");
    mediaFile.close();

    const QString stored = ProjectMediaPaths::toStoredPath(originalProject, originalMedia);
    assert(stored == QStringLiteral("Media/clip.mp4"));
    assert(ProjectMediaPaths::resolveStoredPath(originalProject, stored)
        == QDir::cleanPath(originalMedia));

    // Simulate moving the complete project folder to another drive/location.
    const QString movedProjectDir = temp.filePath("Moved/ClientProject");
    assert(QDir().mkpath(QFileInfo(movedProjectDir).absolutePath()));
    assert(QDir().rename(originalProjectDir, movedProjectDir));
    const QString movedProject = movedProjectDir + "/edit.kadris";
    const QString movedMedia = movedProjectDir + "/Media/clip.mp4";
    const QString resolvedAfterMove = ProjectMediaPaths::resolveStoredPath(movedProject, stored);

    assert(resolvedAfterMove == QDir::cleanPath(movedMedia));
    assert(QFileInfo::exists(resolvedAfterMove));
    QFile reopenedMedia(resolvedAfterMove);
    assert(reopenedMedia.open(QIODevice::ReadOnly));
    assert(reopenedMedia.readAll() == QByteArray("portable-media-fixture"));

    // Absolute legacy paths and already-relative paths remain supported.
    assert(ProjectMediaPaths::resolveStoredPath(movedProject, originalMedia)
        == QDir::cleanPath(originalMedia));
    assert(ProjectMediaPaths::toStoredPath(movedProject, QStringLiteral("Media/clip.mp4"))
        == QStringLiteral("Media/clip.mp4"));
    assert(ProjectMediaPaths::toStoredPath(movedProject, QStringLiteral("./Media/../Media/clip.mp4"))
        == QStringLiteral("Media/clip.mp4"));
    assert(ProjectMediaPaths::toStoredPath(movedProject, QStringLiteral("Media\\\\clip.mp4"))
        == QStringLiteral("Media/clip.mp4"));
    assert(ProjectMediaPaths::resolveStoredPath(movedProject, QStringLiteral("Media/clip.mp4"))
        == QDir::cleanPath(movedMedia));
    assert(ProjectMediaPaths::resolveStoredPath(movedProject, QString()).isEmpty());
    assert(ProjectMediaPaths::toStoredPath(movedProject, QStringLiteral("nest://99"))
        == QStringLiteral("nest://99"));
    assert(ProjectMediaPaths::resolveStoredPath(movedProject, QStringLiteral("nest://99"))
        == QStringLiteral("nest://99"));
    return 0;
}
