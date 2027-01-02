#include "programmonitorwidget.h"

#include <QColor>

#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPaintEvent>
#include <QMouseEvent>
#include <QPointF>
#include <QRectF>
#include <QStringList>
#include <cmath>

ProgramMonitorWidget::ProgramMonitorWidget(QWidget *parent)
    : QWidget(parent)
{
    setObjectName("programMonitor");
    // Keep the 16:9 preview usable in compact and high-DPI editor layouts.
    setMinimumSize(320, 180);
    setAutoFillBackground(false);
}

void ProgramMonitorWidget::setFrame(int track, const QImage &frame)
{
    if (track < 0 || track >= static_cast<int>(m_frames.size()) || frame.isNull())
        return;

    m_frames[static_cast<size_t>(track)] = frame;
    rebuildCorrectedFrame(track);
    update();
}

void ProgramMonitorWidget::clearFrame(int track)
{
    if (track < 0 || track >= static_cast<int>(m_frames.size()))
        return;

    m_frames[static_cast<size_t>(track)] = QImage();
    m_correctedFrames[static_cast<size_t>(track)] = QImage();
    update();
}

void ProgramMonitorWidget::clearAllFrames()
{
    for (QImage &frame : m_frames)
        frame = QImage();
    for (QImage &frame : m_correctedFrames)
        frame = QImage();
    update();
}

void ProgramMonitorWidget::setCaption(const QString &caption)
{
    m_caption = caption;
    update();
}

void ProgramMonitorWidget::setMulticamView(bool enabled, int parentTrack, int activeAngle)
{
    m_multicamView = enabled;
    m_multicamParentTrack = qBound(0, parentTrack, 2);
    m_multicamActiveAngle = qBound(0, activeAngle, 2);
    update();
}

void ProgramMonitorWidget::setMulticamTransition(int previousAngle, qreal progress)
{
    const int nextPrevious = qBound(-1, previousAngle, 2);
    const qreal nextProgress = qBound<qreal>(0.0, progress, 1.0);
    if (m_multicamPreviousAngle == nextPrevious
        && qFuzzyCompare(m_multicamTransitionProgress, nextProgress)) return;
    m_multicamPreviousAngle = nextPrevious;
    m_multicamTransitionProgress = nextProgress;
    update();
}

void ProgramMonitorWidget::mousePressEvent(QMouseEvent *event)
{
    if (m_multicamView && event->button() == Qt::LeftButton) {
        const QPointF point = event->position();
        const QRectF target = QRectF(rect()).adjusted(8, 8, -8, -8);
        const qreal gap = 6.0;
        const qreal cellWidth = (target.width() - gap) / 2.0;
        const qreal cellHeight = (target.height() - gap) / 2.0;
        if (!target.contains(point)) { event->ignore(); return; }
        for (int row = 0; row < 2; ++row) {
            for (int column = 0; column < 2; ++column) {
                const QRectF tile(
                    target.left() + column * (cellWidth + gap),
                    target.top() + row * (cellHeight + gap),
                    cellWidth, cellHeight);
                if (!tile.contains(point))
                    continue;
                // The lower-right tile is the program output, not a camera input.
                if (row == 0 || column == 0)
                    emit multicamAngleSelected(row == 0 ? column : 2);
                event->accept();
                return;
            }
        }
        // Clicks in the gutters must not accidentally switch camera angles.
        event->ignore();
        return;
    }
    QWidget::mousePressEvent(event);
}
void ProgramMonitorWidget::setColorCorrection(int brightness, int contrast, int saturation)
{
    for (int track = 0; track < kLayerCount; ++track) {
        const ColorGrade &grade = m_colorGrades[static_cast<size_t>(track)];
        setTrackColorGrade(track, brightness, contrast, saturation,
            grade.shadows, grade.midtones, grade.highlights,
            grade.red, grade.green, grade.blue);
    }
}

void ProgramMonitorWidget::setColorWheels(int shadows, int midtones, int highlights)
{
    for (int track = 0; track < 3; ++track) {
        const ColorGrade &grade = m_colorGrades[static_cast<size_t>(track)];
        setTrackColorGrade(track, grade.brightness, grade.contrast, grade.saturation,
            shadows, midtones, highlights, grade.red, grade.green, grade.blue);
    }
}

void ProgramMonitorWidget::setRgbCurves(int red, int green, int blue)
{
    for (int track = 0; track < 3; ++track) {
        const ColorGrade &grade = m_colorGrades[static_cast<size_t>(track)];
        setTrackColorGrade(track, grade.brightness, grade.contrast, grade.saturation,
            grade.shadows, grade.midtones, grade.highlights, red, green, blue);
    }
}

void ProgramMonitorWidget::setTrackColorGrade(int track, int brightness, int contrast,
    int saturation, int shadows, int midtones, int highlights, int red, int green, int blue)
{
    if (track < 0 || track >= kLayerCount) return;
    ColorGrade &grade = m_colorGrades[static_cast<size_t>(track)];
    const ColorGrade next{
        qBound(-100, brightness, 100), qBound(-100, contrast, 100),
        qBound(0, saturation, 200), qBound(-100, shadows, 100),
        qBound(-100, midtones, 100), qBound(-100, highlights, 100),
        qBound(-100, red, 100), qBound(-100, green, 100),
        qBound(-100, blue, 100)
    };
    if (grade.brightness == next.brightness && grade.contrast == next.contrast
        && grade.saturation == next.saturation && grade.shadows == next.shadows
        && grade.midtones == next.midtones && grade.highlights == next.highlights
        && grade.red == next.red && grade.green == next.green && grade.blue == next.blue)
        return;
    grade = next;
    rebuildCorrectedFrame(track);
    update();
}


void ProgramMonitorWidget::setTrackTransform(int track, int scale, int positionX, int positionY)
{
    if (track < 0 || track >= 3) return;
    TrackTransform &transform = m_transforms[static_cast<size_t>(track)];
    const TrackTransform next{qBound(10, scale, 300),
        qBound(-100, positionX, 100), qBound(-100, positionY, 100)};
    if (transform.scale == next.scale && transform.x == next.x && transform.y == next.y)
        return;
    transform = next;
    update();
}


void ProgramMonitorWidget::setTrackOpacity(int track, int opacity)
{
    if (track < 0 || track >= 3) return;
    TrackTransform &transform = m_transforms[static_cast<size_t>(track)];
    const int nextOpacity = qBound(0, opacity, 100);
    if (transform.opacity == nextOpacity) return;
    transform.opacity = nextOpacity;
    update();
}


void ProgramMonitorWidget::setTrackBlendMode(int track, int blendMode)
{
    if (track < 0 || track >= 3) return;
    TrackTransform &transform = m_transforms[static_cast<size_t>(track)];
    const int nextMode = qBound(0, blendMode, 3);
    if (transform.blendMode == nextMode) return;
    transform.blendMode = nextMode;
    update();
}


void ProgramMonitorWidget::rebuildCorrectedFrames()
{
    for (int track = 0; track < static_cast<int>(m_frames.size()); ++track)
        rebuildCorrectedFrame(track);
}

void ProgramMonitorWidget::setImageEffects(int blur, int sharpen, int vignette)
{
    for (int track = 0; track < kLayerCount; ++track)
        setTrackImageEffects(track, blur, sharpen, vignette);
}

void ProgramMonitorWidget::setTrackImageEffects(int track, int blur, int sharpen, int vignette)
{
    if (track < 0 || track >= kLayerCount) return;
    ImageEffects &effects = m_imageEffects[static_cast<size_t>(track)];
    const ImageEffects next{qBound(0, blur, 100), qBound(0, sharpen, 100),
                            qBound(0, vignette, 100)};
    if (effects.blur == next.blur && effects.sharpen == next.sharpen
        && effects.vignette == next.vignette) return;
    effects = next;
    rebuildCorrectedFrame(track);
    update();
}

void ProgramMonitorWidget::rebuildCorrectedFrame(int frameIndex)
{
    if (frameIndex < 0 || frameIndex >= static_cast<int>(m_frames.size())) return;
    if (m_frames[static_cast<size_t>(frameIndex)].isNull()) {
        m_correctedFrames[static_cast<size_t>(frameIndex)] = QImage();
        return;
    }
        const ColorGrade &grade = m_colorGrades[static_cast<size_t>(frameIndex)];
        const ImageEffects &effects = m_imageEffects[static_cast<size_t>(frameIndex)];
        // The common playback path has no per-pixel adjustments. Keep the decoded
        // frame as-is instead of copying and processing every pixel on every frame.
        // This avoids turning 1080p playback into a CPU-bound image-processing loop.
        const bool hasColorGrade = grade.brightness != 0 || grade.contrast != 0
            || grade.saturation != 100 || grade.shadows != 0 || grade.midtones != 0
            || grade.highlights != 0 || grade.red != 0 || grade.green != 0
            || grade.blue != 0;
        const bool hasImageEffects = effects.blur > 0 || effects.sharpen > 0
            || effects.vignette > 0;
        if (!hasColorGrade && !hasImageEffects) {
            m_correctedFrames[static_cast<size_t>(frameIndex)] =
                m_frames[static_cast<size_t>(frameIndex)];
            return;
        }
        const double contrastFactor = (259.0 * (grade.contrast + 255.0))
            / (255.0 * (259.0 - grade.contrast));
        QImage image = m_frames[static_cast<size_t>(frameIndex)].convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < image.height(); ++y) {
            QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                const QRgb pixel = line[x];
                int red = qBound(0, qRound(contrastFactor * (qRed(pixel) - 128) + 128)
                                     + grade.brightness, 255);
                int green = qBound(0, qRound(contrastFactor * (qGreen(pixel) - 128) + 128)
                                       + grade.brightness, 255);
                int blue = qBound(0, qRound(contrastFactor * (qBlue(pixel) - 128) + 128)
                                      + grade.brightness, 255);
                const auto applyCurve = [](int channel, int amount) {
                    const double gamma = std::pow(2.0, -amount / 100.0);
                    const double normalized = channel / 255.0;
                    return qBound(0, qRound(std::pow(normalized, gamma) * 255.0), 255);
                };
                red = applyCurve(red, grade.red);
                green = applyCurve(green, grade.green);
                blue = applyCurve(blue, grade.blue);
                const double luminance = (0.2126 * red + 0.7152 * green + 0.0722 * blue) / 255.0;
                const double shadowWeight = qBound(0.0, (0.65 - luminance) / 0.65, 1.0);
                const double highlightWeight = qBound(0.0, (luminance - 0.35) / 0.65, 1.0);
                const double midtoneWeight = qBound(0.0, 1.0 - std::abs(luminance - 0.5) / 0.5, 1.0);
                const double warmth = (grade.shadows * shadowWeight
                    + grade.midtones * midtoneWeight
                    + grade.highlights * highlightWeight) / 100.0;
                red = qBound(0, red + qRound(warmth * 42.0), 255);
                blue = qBound(0, blue - qRound(warmth * 42.0), 255);
                if (grade.saturation != 100) {
                    QColor color(red, green, blue);
                    int hue = 0, sat = 0, value = 0, alpha = 255;
                    color.getHsv(&hue, &sat, &value, &alpha);
                    color.setHsv(hue, qBound(0, sat * grade.saturation / 100, 255),
                                 value, alpha);
                    red = color.red(); green = color.green(); blue = color.blue();
                }
                line[x] = qRgba(red, green, blue, qAlpha(pixel));
            }
        }
        if (effects.blur > 0 || effects.sharpen > 0) {
            const QImage source = image;
            for (int y = 1; y < image.height() - 1; ++y) {
                QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(y));
                for (int x = 1; x < image.width() - 1; ++x) {
                    const QRgb center = source.pixel(x, y);
                    int sums[3] = {0, 0, 0};
                    int neighbors[3] = {0, 0, 0};
                    for (int dy = -1; dy <= 1; ++dy) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            if (dx == 0 && dy == 0) continue;
                            const QRgb p = source.pixel(x + dx, y + dy);
                            sums[0] += qRed(p); sums[1] += qGreen(p); sums[2] += qBlue(p);
                            if (std::abs(dx) + std::abs(dy) == 1) {
                                neighbors[0] += qRed(p); neighbors[1] += qGreen(p); neighbors[2] += qBlue(p);
                            }
                        }
                    }
                    int channels[3] = {qRed(center), qGreen(center), qBlue(center)};
                    for (int c = 0; c < 3; ++c) {
                        const double blurred = (sums[c] + channels[c]) / 9.0;
                        const double blurMix = effects.blur / 100.0;
                        const double sharpenMix = effects.sharpen / 100.0;
                        const double sharpened = channels[c] * 2.0 - neighbors[c] / 4.0;
                        channels[c] = qBound(0, qRound(channels[c] * (1.0 - blurMix)
                            + blurred * blurMix + (sharpened - channels[c]) * sharpenMix), 255);
                    }
                    line[x] = qRgba(channels[0], channels[1], channels[2], qAlpha(center));
                }
            }
        }
        if (effects.vignette > 0) {
            const double cx = (image.width() - 1) / 2.0;
            const double cy = (image.height() - 1) / 2.0;
            const double maxDistance = std::sqrt(cx * cx + cy * cy);
            for (int y = 0; y < image.height(); ++y) {
                QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(y));
                for (int x = 0; x < image.width(); ++x) {
                    const double distance = std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
                    const double amount = (effects.vignette / 100.0) * qBound(0.0, distance / maxDistance, 1.0) * 0.72;
                    const QRgb p = line[x];
                    line[x] = qRgba(qRound(qRed(p) * (1.0 - amount)),
                        qRound(qGreen(p) * (1.0 - amount)),
                        qRound(qBlue(p) * (1.0 - amount)), qAlpha(p));
                }
            }
        }
        m_correctedFrames[static_cast<size_t>(frameIndex)] = image;
}
void ProgramMonitorWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.fillRect(rect(), QColor("#05090e"));

    const QRectF target = QRectF(rect()).adjusted(8, 8, -8, -8);
    bool drewFrame = false;
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

    if (m_multicamView) {
        const qreal gap = 6.0;
        const qreal cellWidth = (target.width() - gap) / 2.0;
        const qreal cellHeight = (target.height() - gap) / 2.0;
        const auto tileRect = [&](int column, int row) {
            return QRectF(target.left() + column * (cellWidth + gap),
                target.top() + row * (cellHeight + gap), cellWidth, cellHeight);
        };
        const auto drawTile = [&](const QRectF &tile, int angle, bool program) {
            const QImage &frame = m_correctedFrames[static_cast<size_t>(
                m_multicamParentTrack * 3 + angle)];
            painter.fillRect(tile, QColor("#10141c"));
            const auto drawCameraFrame = [&](const QImage &source, qreal opacity) {
                if (source.isNull() || opacity <= 0.0) return;
                const QSize scaled = source.size().scaled(tile.size().toSize(), Qt::KeepAspectRatio);
                const QRectF destination(tile.center().x() - scaled.width() / 2.0,
                    tile.center().y() - scaled.height() / 2.0,
                    scaled.width(), scaled.height());
                painter.save();
                painter.setOpacity(opacity);
                painter.drawImage(destination, source);
                painter.restore();
            };
            if (program && m_multicamPreviousAngle >= 0
                && m_multicamPreviousAngle != angle && m_multicamTransitionProgress < 1.0) {
                const QImage &previousFrame = m_correctedFrames[static_cast<size_t>(
                    m_multicamParentTrack * 3 + m_multicamPreviousAngle)];
                if (previousFrame.isNull()) {
                    drawCameraFrame(frame, 1.0);
                } else {
                    // Draw the outgoing frame fully, then blend the incoming frame
                    // over it. This produces a true 50/50 dissolve at the midpoint
                    // instead of attenuating both frames against the background.
                    drawCameraFrame(previousFrame, 1.0);
                    drawCameraFrame(frame, m_multicamTransitionProgress);
                }
            } else if (!frame.isNull()) {
                drawCameraFrame(frame, 1.0);
            }
            if (frame.isNull()) {
                painter.setPen(QColor("#aeb7c6"));
                painter.drawText(tile, Qt::AlignCenter,
                    QString("CAMERA %1\nWaiting for video").arg(angle + 1));
            }
            painter.fillRect(QRectF(tile.left(), tile.bottom() - 26,
                tile.width(), 26), QColor(8, 11, 18, 220));
            const bool selected = angle == m_multicamActiveAngle;
            painter.setPen(selected ? QColor("#d7b8ff") : QColor("#c5cbd6"));
            const QString label = program ? QString("PROGRAM  •  CAMERA %1").arg(angle + 1)
                : QString("CAMERA %1%2").arg(angle + 1)
                    .arg(selected ? "  • SELECTED" : "");
            painter.drawText(QRectF(tile.left() + 8, tile.bottom() - 24,
                tile.width() - 16, 22), Qt::AlignVCenter | Qt::AlignLeft, label);
            painter.setPen(QPen(program || selected ? QColor("#a66cff")
                : QColor("#465064"), program ? 3 : (selected ? 2 : 1)));
            painter.drawRect(tile);
        };
        drawTile(tileRect(0, 0), 0, false);
        drawTile(tileRect(1, 0), 1, false);
        drawTile(tileRect(0, 1), 2, false);
        drawTile(tileRect(1, 1), m_multicamActiveAngle, true);
        painter.setPen(QPen(QColor("#65419b"), 1));
        painter.drawRect(rect().adjusted(0, 0, -1, -1));
        return;
    }

    // Lower-numbered tracks are painted first; higher tracks composite above them.
    for (size_t trackIndex = 0; trackIndex < m_correctedFrames.size(); ++trackIndex) {
        const QImage &frame = m_correctedFrames[trackIndex];
        if (frame.isNull()) continue;

        const QSize scaled = frame.size().scaled(
            target.size().toSize(), Qt::KeepAspectRatio);
        const TrackTransform &transform = m_transforms[trackIndex];
        const double width = scaled.width() * transform.scale / 100.0;
        const double height = scaled.height() * transform.scale / 100.0;
        const QPointF center(target.center().x() + target.width() * transform.x / 100.0,
                             target.center().y() + target.height() * transform.y / 100.0);
        const QRectF destination(center.x() - width / 2.0, center.y() - height / 2.0,
                                 width, height);
        painter.setCompositionMode(transform.blendMode == 1
            ? QPainter::CompositionMode_Multiply
            : transform.blendMode == 2
                ? QPainter::CompositionMode_Screen
                : transform.blendMode == 3
                    ? QPainter::CompositionMode_Overlay
                    : QPainter::CompositionMode_SourceOver);
        painter.setOpacity(transform.opacity / 100.0);
        painter.drawImage(destination, frame);
        painter.setOpacity(1.0);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        drewFrame = true;
    }

    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter.setPen(QPen(QColor("#65419b"), 1));
    painter.drawRect(rect().adjusted(0, 0, -1, -1));

    if (!drewFrame) {
        QFont heading = painter.font();
        heading.setPointSize(10);
        heading.setWeight(QFont::DemiBold);
        painter.setFont(heading);
        painter.setPen(QColor("#c6a5f5"));
        painter.drawText(rect().adjusted(20, 20, -20, -20),
                         Qt::AlignCenter,
                         m_caption.isEmpty() ? QStringLiteral("KADRIS STUDIO") : m_caption);
    }

    QStringList activeTracks;
    for (size_t i = 0; i < m_frames.size(); ++i) {
        if (!m_frames[i].isNull())
            activeTracks.append(QString("L%1").arg(static_cast<int>(i) + 1));
    }

    if (!activeTracks.isEmpty()) {
        QFont labelFont = painter.font();
        labelFont.setPointSize(8);
        painter.setFont(labelFont);
        const QString label = QString("VIDEO LAYERS  %1").arg(activeTracks.join("  "));
        const QFontMetricsF metrics(labelFont);
        const qreal availableWidth = qMax(0, rect().width() - 32);
        const qreal labelWidth = qMin(availableWidth, metrics.horizontalAdvance(label) + 16.0);
        const QRectF labelRect(rect().left() + 16, rect().bottom() - 34,
                               labelWidth, 22);
        painter.setPen(QPen(QColor(166, 108, 255, 150), 1));
        painter.setBrush(QColor(24, 16, 36, 218));
        painter.drawRoundedRect(labelRect, 5, 5);
        painter.setPen(QColor(234, 220, 255, 230));
        painter.drawText(labelRect.adjusted(8, 0, -8, 0),
                         Qt::AlignVCenter | Qt::AlignLeft, label);
    }
}
