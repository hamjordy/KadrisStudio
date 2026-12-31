#include "thumbnail_cache.h"
#include "ffmpeg_tool_paths.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QImageReader>
#include <QProcess>
#include <QTimer>

namespace {
constexpr int kWidth = 96;
constexpr int kHeight = 54;

QString fileSignature(const QString &path)
{
    const QFileInfo info(path);
    if (!info.isFile()) return {};
    return QString::number(info.size()) + ":" +
        QString::number(info.lastModified().toMSecsSinceEpoch());
}
}

ThumbnailCache &ThumbnailCache::instance()
{
    // Owned by the application so it is destroyed before Qt shuts down.
    static ThumbnailCache *cache = [] {
        auto *created = new ThumbnailCache;
        created->setParent(QCoreApplication::instance());
        return created;
    }();
    return *cache;
}

QPixmap ThumbnailCache::thumbnail(const QString &path)
{
    const QFileInfo info(path);
    if (!info.isFile()) {
        m_cache.remove(path);
        m_signatures.remove(path);
        return {}; // A deleted or relinked file must not keep an old preview.
    }

    // A replacement file at the same path must invalidate the previous image.
    const QString signature = fileSignature(path);
    if (m_signatures.value(path) != signature) {
        m_cache.remove(path);
        m_signatures.insert(path, signature);
    }

    const auto found = m_cache.constFind(path);
    if (found != m_cache.constEnd()) return found.value();

    const QString suffix = info.suffix().toLower();
    static const QStringList audio = {"mp3", "wav", "aac", "flac", "ogg", "m4a", "aiff", "wma"};
    m_cache.insert(path, QPixmap());
    if (audio.contains(suffix)) return {};

    QImageReader reader(path);
    if (reader.canRead()) {
        reader.setAutoTransform(true);
        const QSize size = reader.size();
        if (size.isValid())
            reader.setScaledSize(size.scaled(kWidth, kHeight, Qt::KeepAspectRatio));
        const QPixmap image = QPixmap::fromImage(reader.read());
        m_cache.insert(path, image);
        return image;
    }

    if (!m_queue.contains(path)) m_queue.append(path);
    startNext();
    return {};
}

void ThumbnailCache::startNext()
{
    if (m_busy || m_queue.isEmpty()) return;
    const QString ffmpeg = KadrisTools::findFfmpegExecutable(QCoreApplication::applicationDirPath());
    if (ffmpeg.isEmpty()) {
        m_queue.clear();
        return;
    }
    const QString path = m_queue.takeFirst();
    const QString signature = fileSignature(path);
    if (signature.isEmpty()) {
        startNext();
        return;
    }
    m_busy = true;

    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this,
            [this, process, path, signature]() { finish(process, path, signature); });
    connect(process, &QProcess::errorOccurred, this,
        [this, process, path, signature](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) finish(process, path, signature);
        });
    QTimer::singleShot(15000, process, [process]() { process->kill(); });
    // The first representative frame also works for clips shorter than a second.
    process->start(ffmpeg, {"-v", "error", "-nostdin", "-i", path,
        "-vf", QString("thumbnail=25,scale=%1:%2:force_original_aspect_ratio=decrease")
                   .arg(kWidth).arg(kHeight),
        "-frames:v", "1", "-f", "image2pipe", "-c:v", "png", "-"});
}

void ThumbnailCache::finish(QProcess *process, const QString &path, const QString &signature)
{
    QPixmap image;
    image.loadFromData(process->readAllStandardOutput(), "PNG");
    process->deleteLater();
    m_busy = false;

    // Never publish a frame extracted from a file version that has since changed.
    if (fileSignature(path) == signature && m_signatures.value(path) == signature) {
        m_cache.insert(path, image);
    } else {
        m_cache.remove(path);
        if (!fileSignature(path).isEmpty() && !m_queue.contains(path))
            m_queue.append(path);
        emit ready(path);
    }
    if (!image.isNull() && fileSignature(path) == signature) emit ready(path);
    startNext();
}
