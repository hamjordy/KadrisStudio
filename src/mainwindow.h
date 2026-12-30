#pragma once

#include "source_range.h"
#include "subtitles.h"

#include <QHash>
#include <QMainWindow>
#include <QByteArray>
#include <QtGlobal>
#include <QComboBox>
#include <QElapsedTimer>
#include <QStringList>
#include <QJsonArray>
#include <QJsonObject>
#include <QVector>
#include <array>
#include "export_queue.h"

class QAudioOutput;
class QCloseEvent;
class QDragEnterEvent;
class QDropEvent;
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
class QAudioBufferOutput;
#endif
class QProgressBar;
class QListWidget;
class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QMediaPlayer;
class QProcess;
class QProgressDialog;
class QPushButton;
class QSlider;
class QTreeWidget;
class MediaLibraryTreeWidget;
class QTimer;
class ExportQueueRunner;
class QVideoSink;
class ProgramMonitorWidget;
class TimelineWidget;

class MainWindow final : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    void showWelcomeScreen();
    void loadScreenshotDemo();

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private slots:
    void newProject();
    void openProject();
    void openRecentProject(const QString &path);
    void saveProject();
    void saveProjectAs();
    void autosaveProject();
    void openRecoveryCenter();
    void importMedia();
    void relinkSelectedMedia();
    void relinkMissingMedia();
    void collectProjectMedia();
    void exportVideo();
    void openExportQueue();
    void startNextExportQueueJob();
    void persistExportQueue();
    void setSequenceFrameRate();
    void addSelectedMediaToTimeline();
    void createTitle();
    void importSubtitles();
    bool showSubtitleFrame(int slot, const QString &path, qint64 sourceMs);
    void addSourceToTimeline(const QString &path);
    void updateSourceRangeLabel();
    void playPause();
    void stopPlayback();
    void toggleSequencePlayback();
    void stopSequencePlayback(bool resetToStart = true);
    void tickSequencePlayback();
    void refreshPausedTimelinePreview();
    void stepSequenceFrame(int direction);
    void syncVideoTracks();
    void handleVideoTrackStatus(int track);
    void syncAudioTracks();
    void handleAudioTrackStatus(int track);
    void applyAudioMixerState();
    void undoTimelineEdit();
    void redoTimelineEdit();
    void resetTimelineHistory();
    QJsonObject captureTimelineState() const;
    void restoreTimelineState(const QJsonObject &state);

private:
    void buildInterface();
    void buildMenus();
    void selectMulticamAngle(int angle);
    void analyzeMulticamSynchronization();
    void alignMulticamAnglesByFirstClip();
    void synchronizeMulticamByAudio();
    void showLastMulticamAudioSyncReport();
    void addMediaPath(const QString &path);
    void loadPreview(const QString &path);
    bool writeProject(const QString &path);
    bool createProjectBackup(const QString &path);
    bool readProject(const QString &path);
    void updateWindowTitle();
    void rememberRecentProject(const QString &path);
    QString untitledRecoveryPath() const;
    void recoverUntitledProject();
    void updatePosition(qint64 position);
    void updateDuration(qint64 duration);
    QString formatTime(qint64 milliseconds) const;
    void updateSequenceTimeLabel();
    bool openSelectedNestedSequence();
    bool returnToParentSequence();
    void updateSequenceBreadcrumb();

    QByteArray m_defaultWorkspaceState;
    QString m_projectPath;
    QStringList m_mediaPaths;
    QStringList m_recentlyRelinkedMedia;
    MediaLibraryTreeWidget *m_mediaList = nullptr;
    QLabel *m_inspectorLabel = nullptr;
    QLabel *m_sourceLabel = nullptr;
    QLabel *m_timeLabel = nullptr;
    SourceRange m_sourceRange;
    QHash<QString, QVector<KadrisSubtitles::Cue>> m_subtitleCues;
    QHash<QString, QImage> m_subtitleImages;
    QString m_sourceRangePath;
    QLabel *m_sourceRangeLabel = nullptr;
    ProgramMonitorWidget *m_monitor = nullptr;
    QVideoSink *m_sourceSink = nullptr;
    QSlider *m_seekSlider = nullptr;
    QPushButton *m_playButton = nullptr;
    QPushButton *m_sequenceButton = nullptr;
    QLabel *m_sequenceTimeLabel = nullptr;
    QLabel *m_sequenceBreadcrumbLabel = nullptr;
    QPushButton *m_backToParentButton = nullptr;
    QPushButton *m_backToRootButton = nullptr;
    QTimer *m_sequenceTimer = nullptr;
    QTimer *m_autosaveTimer = nullptr;
    QElapsedTimer m_sequenceClock;
    qint64 m_sequenceClockOriginMs = 0;
    bool m_sequencePlaying = false;
    bool m_updatingPlayheadFromPlayback = false;
    qint64 m_sequencePositionMs = 0;
    QString m_lastMulticamAudioSyncReport;
    QString m_lastMulticamAudioSyncAt;
    int m_multicamActiveAngle = 0;
    int m_multicamPreviousAngle = -1;
    qint64 m_multicamTransitionStartMs = -1;
    std::array<QMediaPlayer *, 9> m_videoTrackPlayers{};
    std::array<QAudioOutput *, 9> m_videoTrackAudioOutputs{};
    std::array<QVideoSink *, 9> m_videoTrackSinks{};
    std::array<int, 9> m_activeVideoClipIds{{-1, -1, -1, -1, -1, -1, -1, -1, -1}};
    std::array<bool, 9> m_waitingForVideoTrack{{false, false, false, false, false, false, false, false, false}};
    std::array<bool, 9> m_failedVideoTrack{{false, false, false, false, false, false, false, false, false}};
    std::array<QMediaPlayer *, 8> m_audioTrackPlayers{};
    std::array<QAudioOutput *, 8> m_audioTrackOutputs{};
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    std::array<QAudioBufferOutput *, 8> m_audioBufferOutputs{};
    std::array<float, 8> m_audioSlotPeaks{};
#endif
    std::array<QProgressBar *, 2> m_audioPeakMeters{};
    std::array<QLabel *, 2> m_audioPeakLabels{};
    std::array<QPushButton *, 2> m_audioClipIndicators{};
    std::array<float, 2> m_audioPeakHold{};
    std::array<bool, 2> m_audioClipLatched{};
    QTimer *m_audioMeterTimer = nullptr;
    std::array<int, 8> m_activeAudioClipIds{{-1, -1, -1, -1, -1, -1, -1, -1}};
    std::array<bool, 8> m_waitingForAudioTrack{{false, false, false, false, false, false, false, false}};
    std::array<bool, 8> m_failedAudioTrack{{false, false, false, false, false, false, false, false}};
    std::array<QSlider *, 2> m_audioTrackFaders{};
    std::array<float, 2> m_audioTrackGains{{1.0f, 1.0f}};
    std::array<bool, 2> m_audioTrackMuted{{false, false}};
    std::array<bool, 2> m_audioTrackSolo{{false, false}};
    QSlider *m_masterVolumeSlider = nullptr;
    float m_masterGain = 1.0f;
    bool m_masterMuted = false;
    TimelineWidget *m_timeline = nullptr;
    std::array<QSlider *, 9> m_clipColorSliders{};
    std::array<QSlider *, 3> m_clipTransformSliders{};
    std::array<QSlider *, 3> m_imageEffectSliders{};
    QListWidget *m_appliedEffectsList = nullptr;
    QSlider *m_clipOpacitySlider = nullptr;
    QDoubleSpinBox *m_clipPlaybackRateSpin = nullptr;
    QDoubleSpinBox *m_clipTimelineStartSpin = nullptr;
    QDoubleSpinBox *m_clipSourceInSpin = nullptr;
    QDoubleSpinBox *m_clipSourceOutSpin = nullptr;
    QComboBox *m_clipBlendModeCombo = nullptr;
    QComboBox *m_keyframeInterpolationCombo = nullptr;
    std::array<QDoubleSpinBox *, 4> m_keyframeBezierControls{};
    QComboBox *m_transformInterpolationCombo = nullptr;
    std::array<QDoubleSpinBox *, 4> m_transformBezierControls{};
    QComboBox *m_audioKeyframeInterpolationCombo = nullptr;
    QLabel *m_audioKeyframeCountLabel = nullptr;
    std::array<QDoubleSpinBox *, 4> m_audioKeyframeBezierControls{};
    QSlider *m_clipAudioVolumeSlider = nullptr;
    QCheckBox *m_clipAudioMuteCheckBox = nullptr;
    QSlider *m_clipFadeInSlider = nullptr;
    QSlider *m_clipFadeOutSlider = nullptr;
    int m_selectedTimelineClipId = -1;
    QVector<QJsonObject> m_undoHistory;
    QVector<QJsonObject> m_redoHistory;
    QJsonObject m_lastTimelineState;
    QJsonObject m_copiedEffectSettings;
    bool m_restoringTimeline = false;
    bool m_projectDirty = false;
    struct NestedEditContext {
        QJsonObject parentState;
        int clipId = -1;
        QString name;
    };
    QVector<NestedEditContext> m_nestedEditStack;
    int m_sequenceFpsNumerator = 25;
    int m_sequenceFpsDenominator = 1;
    QMediaPlayer *m_player = nullptr;
    QAudioOutput *m_audioOutput = nullptr;
    QProcess *m_exportProcess = nullptr;
    QProgressDialog *m_exportProgress = nullptr;
    bool m_exportCancelled = false;
    ExportQueue m_exportQueue;
    ExportQueueRunner *m_exportQueueRunner = nullptr;
    QProgressBar *m_exportQueueProgress = nullptr;
    int m_activeExportQueueIndex = -1;
};
