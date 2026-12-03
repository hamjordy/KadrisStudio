#include "programmonitorwidget.h"

#include <QApplication>
#include <QColor>
#include <QImage>
#include <QMouseEvent>

#include <cassert>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    ProgramMonitorWidget monitor;
    monitor.resize(480, 270);
    QObject::connect(&monitor, &ProgramMonitorWidget::multicamAngleSelected,
        [&monitor](int angle) { monitor.setMulticamView(true, 0, angle); });

    QImage redFrame(8, 8, QImage::Format_ARGB32);
    redFrame.fill(qRgb(240, 20, 10));
    monitor.setFrame(0, redFrame);

    QImage rendered(monitor.size(), QImage::Format_ARGB32);
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    const QColor redPixel = rendered.pixelColor(rendered.width() / 2,
                                                 rendered.height() / 2);
    assert(redPixel.red() > 200 && redPixel.green() < 40 && redPixel.blue() < 30);

    QImage blueFrame(8, 8, QImage::Format_ARGB32);
    blueFrame.fill(qRgb(10, 30, 240));
    monitor.setFrame(1, blueFrame);
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    const QColor bluePixel = rendered.pixelColor(rendered.width() / 2,
                                                  rendered.height() / 2);
    assert(bluePixel.blue() > 200 && bluePixel.red() < 40);

    monitor.clearFrame(1);
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    const QColor restoredRed = rendered.pixelColor(rendered.width() / 2,
                                                     rendered.height() / 2);
    assert(restoredRed.red() > 200 && restoredRed.blue() < 30);

    monitor.setTrackColorGrade(0, -50, 0, 100, 0, 0, 0, 0, 0, 0);
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    const QColor gradedPixel = rendered.pixelColor(rendered.width() / 2,
                                                    rendered.height() / 2);
    assert(gradedPixel.red() < restoredRed.red());

    // Opacity must affect the composited program output, not the cached source frame.
    monitor.setTrackOpacity(0, 0);
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    const QColor transparentPixel = rendered.pixelColor(rendered.width() / 2,
                                                         rendered.height() / 2);
    assert(transparentPixel.red() < 15 && transparentPixel.green() < 15
           && transparentPixel.blue() < 15);

    monitor.setTrackOpacity(0, 100);
    monitor.setTrackTransform(0, 100, 100, 0);
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    const QColor movedPixel = rendered.pixelColor(rendered.width() / 2,
                                                   rendered.height() / 2);
    assert(movedPixel.red() < 15 && movedPixel.green() < 15
           && movedPixel.blue() < 15);

    monitor.setTrackTransform(0, 100, 0, 0);
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    const QColor restoredPixel = rendered.pixelColor(rendered.width() / 2,
                                                      rendered.height() / 2);
    assert(restoredPixel.red() > 150);

    // Blend modes should composite the upper layer against the lower layer.
    monitor.clearAllFrames();
    QImage baseFrame(8, 8, QImage::Format_ARGB32);
    baseFrame.fill(qRgb(200, 200, 200));
    QImage upperFrame(8, 8, QImage::Format_ARGB32);
    upperFrame.fill(qRgb(128, 128, 128));
    // Reset the earlier color-grade test so blend expectations use neutral pixels.
    monitor.setTrackColorGrade(0, 0, 0, 100, 0, 0, 0, 0, 0, 0);
    monitor.setTrackColorGrade(1, 0, 0, 100, 0, 0, 0, 0, 0, 0);
    monitor.setFrame(0, baseFrame);
    monitor.setFrame(1, upperFrame);

    monitor.setTrackBlendMode(1, 1); // Multiply
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    const QColor multiplied = rendered.pixelColor(rendered.width() / 2,
                                                   rendered.height() / 2);
    assert(multiplied.red() >= 95 && multiplied.red() <= 105);

    monitor.setTrackBlendMode(1, 2); // Screen
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    const QColor screened = rendered.pixelColor(rendered.width() / 2,
                                                 rendered.height() / 2);
    assert(screened.red() >= 225 && screened.red() <= 231);

    monitor.setTrackBlendMode(1, 3); // Overlay
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    const QColor overlaid = rendered.pixelColor(rendered.width() / 2,
                                                 rendered.height() / 2);
    assert(overlaid.red() >= 195 && overlaid.red() <= 205);

    monitor.setTrackBlendMode(1, 0); // Restore normal compositing.
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    const QColor normal = rendered.pixelColor(rendered.width() / 2,
                                               rendered.height() / 2);
    assert(normal.red() >= 125 && normal.red() <= 131);

    // Image effects are isolated per clip/layer: a vignette on one layer
    // must not leak into another layer's corrected frame.
    monitor.clearAllFrames();
    monitor.setTrackImageEffects(0, 0, 0, 100);
    monitor.setFrame(0, redFrame);
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    const QColor vignetteCorner = rendered.pixelColor(116, 11);
    monitor.clearFrame(0);
    monitor.setTrackImageEffects(1, 0, 0, 0);
    monitor.setFrame(1, redFrame);
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    const QColor unaffectedCorner = rendered.pixelColor(116, 11);
    assert(vignetteCorner.red() < unaffectedCorner.red() - 20);
    assert(unaffectedCorner.red() > 200);

    // The program monitor can composite three nested video tracks for each
    // of the three parent video tracks (nine independent layer slots).
    QImage nestedBottom(8, 8, QImage::Format_ARGB32);
    nestedBottom.fill(qRgb(20, 180, 40));
    QImage nestedTop(8, 8, QImage::Format_ARGB32);
    nestedTop.fill(qRgb(30, 40, 220));
    monitor.clearAllFrames();
    monitor.setFrame(6, nestedBottom);
    monitor.setFrame(8, nestedTop);
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    const QColor nestedComposite = rendered.pixelColor(rendered.width() / 2,
                                                         rendered.height() / 2);
    assert(nestedComposite.blue() > 200 && nestedComposite.green() < 60);
    monitor.clearFrame(8);
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    const QColor nestedBase = rendered.pixelColor(rendered.width() / 2,
                                                   rendered.height() / 2);
    assert(nestedBase.green() > 150 && nestedBase.blue() < 60);

    // Multicam monitor shows three selectable angles plus the live program output.
    monitor.clearAllFrames();
    QImage greenFrame(8, 8, QImage::Format_ARGB32);
    greenFrame.fill(qRgb(20, 220, 40));
    // Keep this UI test independent from image-effect state configured by earlier cases.
    for (int track = 0; track < 3; ++track)
        monitor.setTrackImageEffects(track, 0, 0, 0);
    monitor.setTrackColorGrade(0, 0, 0, 100, 0, 0, 0, 0, 0, 0);
    monitor.setTrackColorGrade(1, 0, 0, 100, 0, 0, 0, 0, 0, 0);
    monitor.setTrackColorGrade(2, 0, 0, 100, 0, 0, 0, 0, 0, 0);
    monitor.setFrame(0, redFrame);
    monitor.setFrame(1, greenFrame);
    monitor.setFrame(2, blueFrame);
    monitor.setMulticamView(true, 0, 1);
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    assert(rendered.pixelColor(100, 60).red() > 200);
    assert(rendered.pixelColor(360, 60).green() > 180);
    assert(rendered.pixelColor(100, 200).blue() > 200);
    assert(rendered.pixelColor(360, 200).green() > 180);
    // The live program tile visually crossfades the previous camera into the new angle.
    monitor.setMulticamTransition(0, 0.5);
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    const QColor blendedProgram = rendered.pixelColor(360, 200);
    assert(blendedProgram.red() > 90 && blendedProgram.red() < 160);
    assert(blendedProgram.green() > 90 && blendedProgram.green() < 160);
    monitor.setMulticamTransition(-1, 1.0);

    QMouseEvent chooseCameraThree(QEvent::MouseButtonPress, QPointF(100, 200),
        Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&monitor, &chooseCameraThree);
    rendered.fill(Qt::black);
    monitor.render(&rendered);
    assert(rendered.pixelColor(360, 200).blue() > 200);

    return 0;
}
