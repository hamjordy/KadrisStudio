#pragma once

#include <QHash>
#include <QObject>
#include <QPixmap>
#include <QStringList>

class QProcess;

// Small previews of media files. Images are read directly; video frames are
// extracted with FFmpeg, one file at a time, without blocking the interface.
class ThumbnailCache final : public QObject
{
    Q_OBJECT

public:
    static ThumbnailCache &instance();

    // Returns a null pixmap while a thumbnail is pending or unavailable.
    QPixmap thumbnail(const QString &path);

signals:
    void ready(const QString &path);

private:
    void startNext();
    void finish(QProcess *process, const QString &path, const QString &signature);

    QHash<QString, QPixmap> m_cache;
    QHash<QString, QString> m_signatures;
    QStringList m_queue;
    bool m_busy = false;
};
