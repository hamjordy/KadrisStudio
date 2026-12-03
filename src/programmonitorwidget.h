#pragma once

#include <QImage>
#include <QString>
#include <QWidget>

class QMouseEvent;

#include <array>

class QPaintEvent;

class ProgramMonitorWidget final : public QWidget
{
    Q_OBJECT

public:
    explicit ProgramMonitorWidget(QWidget *parent = nullptr);

    void setFrame(int track, const QImage &frame);
    void clearFrame(int track);
    void clearAllFrames();
    void setCaption(const QString &caption);
    void setMulticamView(bool enabled, int parentTrack, int activeAngle);
    void setMulticamTransition(int previousAngle, qreal progress);

signals:
    void multicamAngleSelected(int angle);

public:
    void setColorCorrection(int brightness, int contrast, int saturation);
    void setColorWheels(int shadows, int midtones, int highlights);
    void setRgbCurves(int red, int green, int blue);
    void setTrackColorGrade(int track, int brightness, int contrast, int saturation,
                            int shadows, int midtones, int highlights,
                            int red, int green, int blue);
    void setTrackTransform(int track, int scale, int positionX, int positionY);
    void setTrackOpacity(int track, int opacity);
    void setTrackBlendMode(int track, int blendMode);
    void setImageEffects(int blur, int sharpen, int vignette);
    void setTrackImageEffects(int track, int blur, int sharpen, int vignette);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    void rebuildCorrectedFrames();
    void rebuildCorrectedFrame(int track);

    static constexpr int kLayerCount = 9;
    std::array<QImage, kLayerCount> m_frames;
    std::array<QImage, kLayerCount> m_correctedFrames;
    struct ColorGrade {
        int brightness = 0, contrast = 0, saturation = 100;
        int shadows = 0, midtones = 0, highlights = 0;
        int red = 0, green = 0, blue = 0;
    };
    std::array<ColorGrade, kLayerCount> m_colorGrades;
    struct TrackTransform { int scale = 100; int x = 0; int y = 0; int opacity = 100; int blendMode = 0; };
    std::array<TrackTransform, kLayerCount> m_transforms;
    struct ImageEffects { int blur = 0; int sharpen = 0; int vignette = 0; };
    std::array<ImageEffects, kLayerCount> m_imageEffects;
    QString m_caption;
    bool m_multicamView = false;
    int m_multicamParentTrack = 0;
    int m_multicamActiveAngle = 0;
    int m_multicamPreviousAngle = -1;
    qreal m_multicamTransitionProgress = 1.0;
};
