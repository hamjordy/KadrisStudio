#pragma once

#include "title_renderer.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QStringList>
#include <QVector>

#include <algorithm>
#include <limits>

// SubRip import. All cues are rendered into one transparent video, so any
// number of them stays a single timeline clip and a single export input.
namespace KadrisSubtitles {

constexpr qint64 MaxSrtFileBytes = 20LL * 1024 * 1024;

struct Cue {
    qint64 startMs = 0;
    qint64 endMs = 0;
    QString text;
};

inline QVector<Cue> parseSrt(QString content)
{
    content.remove(QChar(0xFEFF));
    content.replace("\r\n", "\n").replace('\r', '\n');
    static const QRegularExpression timing(QStringLiteral(
        R"((\d+):(\d\d):(\d\d)[,.](\d{3})\s*-->\s*(\d+):(\d\d):(\d\d)[,.](\d{3}))"));
    static const QRegularExpression blankLine(QStringLiteral(R"(\n\s*\n)"));
    static const QRegularExpression tags(QStringLiteral(R"(</?(?:[ibu]|font)[^>]*>|\{\\[^}]*\})"));
    const auto milliseconds = [](const QRegularExpressionMatch &match, int first) -> qint64 {
        bool hoursOk = false, minutesOk = false, secondsOk = false, millisOk = false;
        const quint64 hours = match.captured(first).toULongLong(&hoursOk);
        const quint64 minutes = match.captured(first + 1).toULongLong(&minutesOk);
        const quint64 seconds = match.captured(first + 2).toULongLong(&secondsOk);
        const quint64 millis = match.captured(first + 3).toULongLong(&millisOk);
        constexpr quint64 limit = static_cast<quint64>(std::numeric_limits<qint64>::max());
        if (!hoursOk || !minutesOk || !secondsOk || !millisOk
            || minutes > 59 || seconds > 59 || millis > 999
            || hours > (limit / 1000 - 3599999) / 3600000)
            return -1;
        const quint64 totalSeconds = hours * 3600 + minutes * 60 + seconds;
        if (totalSeconds > (limit - millis) / 1000) return -1;
        return static_cast<qint64>(totalSeconds * 1000 + millis);
    };

    QVector<Cue> cues;
    const QStringList blocks = content.split(blankLine, Qt::SkipEmptyParts);
    for (const QString &block : blocks) {
        const auto match = timing.match(block);
        if (!match.hasMatch()) continue;
        const int textStart = block.indexOf('\n', match.capturedEnd());
        if (textStart < 0) continue;
        const qint64 startMs = milliseconds(match, 1);
        const qint64 endMs = milliseconds(match, 5);
        Cue cue{startMs, endMs, block.mid(textStart + 1).remove(tags).trimmed()};
        if (startMs >= 0 && endMs > startMs && !cue.text.isEmpty()) cues.append(cue);
    }
    std::stable_sort(cues.begin(), cues.end(),
        [](const Cue &a, const Cue &b) { return a.startMs < b.startMs; });
    // Cues may not overlap: the next one replaces the previous one.
    for (int i = 0; i + 1 < cues.size(); ++i)
        cues[i].endMs = qMin(cues[i].endMs, cues[i + 1].startMs);
    cues.erase(std::remove_if(cues.begin(), cues.end(),
        [](const Cue &cue) { return cue.endMs <= cue.startMs; }), cues.end());
    return cues;
}

inline int cueIndexAt(const QVector<Cue> &cues, qint64 timeMs)
{
    for (int i = 0; i < cues.size(); ++i)
        if (timeMs >= cues.at(i).startMs && timeMs < cues.at(i).endMs) return i;
    return -1;
}

inline QImage renderCue(const QString &text)
{
    return KadrisTitles::render({text, 56, Qt::white, KadrisTitles::Position::LowerThird});
}

// Writes the cue pictures and an FFmpeg concat list into an existing folder,
// and returns the list's path (empty on failure).
inline QString writeConcatList(const QVector<Cue> &cues, const QString &folder)
{
    const QDir directory(folder);
    QImage blank(1920, 1080, QImage::Format_ARGB32_Premultiplied);
    blank.fill(Qt::transparent);
    if (cues.isEmpty() || !blank.save(directory.filePath("blank.png"))) return {};

    QByteArray list = "ffconcat version 1.0\n";
    const auto add = [&list](const QString &name, qint64 durationMs) {
        list += "file " + name.toUtf8() + "\nduration "
            + QByteArray::number(durationMs / 1000.0, 'f', 3) + "\n";
    };
    qint64 written = 0;
    for (int i = 0; i < cues.size(); ++i) {
        const Cue &cue = cues.at(i);
        const QString name = QString("cue%1.png").arg(i);
        if (!renderCue(cue.text).save(directory.filePath(name))) return {};
        if (cue.startMs > written) add("blank.png", cue.startMs - written);
        add(name, cue.endMs - cue.startMs);
        written = cue.endMs;
    }
    add("blank.png", 100);
    QFile file(directory.filePath("cues.ffconcat"));
    if (!file.open(QIODevice::WriteOnly) || file.write(list) != list.size()) return {};
    return file.fileName();
}

inline QStringList encodeArguments(const QString &listPath, int fpsNumerator, int fpsDenominator,
                                   qint64 durationMs, const QString &outputPath)
{
    if (listPath.trimmed().isEmpty() || outputPath.trimmed().isEmpty()
        || fpsNumerator <= 0 || fpsDenominator <= 0 || durationMs <= 0)
        return {};
    return {"-v", "error", "-nostdin", "-y", "-f", "concat", "-safe", "0", "-i", listPath,
            "-vf", QString("fps=%1/%2,format=argb").arg(fpsNumerator).arg(fpsDenominator),
            "-t", QString::number(durationMs / 1000.0, 'f', 3), "-c:v", "qtrle", outputPath};
}

} // namespace KadrisSubtitles
