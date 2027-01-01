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

QString fileSignature(const QFileInfo &info)
{
    if (!info.isFile()) return {};
    return QString::number(info.size()) + ":"
        + QString::number(info.lastModified().toMSecsSinceEpoch());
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
    const QString signature = fileSignature(info);
    if (m_signatures.value(path) != signature) {
        m_cache.remove(path);
        m_signatures.insert(path, signature);
    }

    const auto found = m_cache.constFind(path);
    if (found != m_cache.constEnd()) return found.value();

    const QString suffix = info.suffix().toLower();
    static const QStringList audio = {"mp3", "wav", "aac", "flac", "ogg", "m4a", "aiff", "aif", "wma", "opus"};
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

    m_queue.append(path);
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
    const QString signature = fileSignature(QFileInfo(path));
    if (signature.isEmpty()) {
        m_cache.remove(path);
        m_signatures.remove(path);
        QTimer::singleShot(0, this, [this]() { startNext(); });
        return;
    }
    m_signatures.insert(path, signature);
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

void ThumbnailCache::finish(QProcess *process, const QString &path,
                             const QString &renderedSignature)
{
    QPixmap image;
    image.loadFromData(process->readAllStandardOutput(), "PNG");
    process->deleteLater();
    m_busy = false;

    const QString currentSignature = fileSignature(QFileInfo(path));
    if (currentSignature.isEmpty()) {
        m_cache.remove(path);
        m_signatures.remove(path);
    } else if (currentSignature != renderedSignature
               || m_signatures.value(path) != renderedSignature) {
        // The source changed while FFmpeg was decoding it. Never publish that
        // stale frame; queue one fresh extraction for the current file version.
        m_cache.remove(path);
        m_signatures.insert(path, currentSignature);
        if (!m_queue.contains(path)) m_queue.append(path);
    } else {
        m_cache.insert(path, image);
        if (!image.isNull()) emit ready(path);
    }
    startNext();
}
