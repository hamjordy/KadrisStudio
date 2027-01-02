#include "mainwindow.h"
#include "still_image.h"
#include "title_renderer.h"
#include "thumbnail_cache.h"
#include "language_settings.h"
#include "project_format.h"
#include "project_recovery.h"
#include "audio_crossfade.h"
#include "audio_sync.h"
#include "ffmpeg_tool_paths.h"
#include "timelinewidget.h"
#include "programmonitorwidget.h"
#include "frame_timebase.h"
#include "playback_time.h"
#include "video_frame_timing.h"
#include "project_media_paths.h"
#include "project_media_collection.h"
#include "ffmpeg_export.h"
#include "export_progress.h"
#include "export_queue_dialog.h"
#include "export_queue_runner.h"

#include <QAction>
#include <QActionGroup>
#include <QAbstractItemView>
#include <QCheckBox>
#include <QClipboard>
#include <QApplication>
#include <QDesktopServices>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <functional>
#include <utility>

#include <QMap>
#include <QBrush>
#include <QColor>
#include <QCloseEvent>
#include <QAudioOutput>
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
#include <QAudioBuffer>
#include <QAudioBufferOutput>
#endif
#include <QToolButton>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QSpinBox>
#include <QComboBox>
#include <QEventLoop>
#include <QTemporaryDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QDialog>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QDir>
#include <QDirIterator>
#include <QGroupBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QMediaPlayer>
#include <QMenu>
#include <QMenuBar>
#include <QKeySequence>
#include <QMessageBox>
#include <QPushButton>
#include <QProcess>
#include <QProgressDialog>
#include <QProgressBar>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPointer>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScreen>
#include <QSettings>
#include <QSlider>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>
#include <QVideoSink>
#include <QVideoFrame>
#include <QUrl>
#include <QUuid>

class MediaLibraryTreeWidget final : public QTreeWidget
{
public:
    using QTreeWidget::QTreeWidget;

    void setImportHandler(std::function<void(const QStringList &)> handler)
    {
        m_importHandler = std::move(handler);
        setAcceptDrops(true);
        setDropIndicatorShown(true);
    }

protected:
    void startDrag(Qt::DropActions supportedActions) override
    {
        QStringList selectedPaths;
        for (QTreeWidgetItem *item : selectedItems()) {
            if (!item || !item->parent()) continue;
            selectedPaths.append(item->data(0, Qt::UserRole).toString());
        }
        const QStringList uniquePaths =
            ProjectMediaPaths::uniqueExistingRegularFiles(selectedPaths);
        QList<QUrl> urls;
        for (const QString &path : uniquePaths)
            urls.append(QUrl::fromLocalFile(path));
        if (urls.isEmpty()) return;
        auto *mimeData = new QMimeData;
        mimeData->setUrls(urls);
        auto *drag = new QDrag(this);
        drag->setMimeData(mimeData);
        drag->exec(supportedActions, Qt::CopyAction);
    }

    void dragEnterEvent(QDragEnterEvent *event) override
    {
        if (event && event->mimeData() && event->mimeData()->hasUrls()) {
            event->acceptProposedAction();
            return;
        }
        if (event) event->ignore();
    }

    void dragMoveEvent(QDragMoveEvent *event) override
    {
        if (event && event->mimeData() && event->mimeData()->hasUrls())
            event->acceptProposedAction();
        else if (event)
            event->ignore();
    }

    void dropEvent(QDropEvent *event) override
    {
        if (!event || !event->mimeData() || !event->mimeData()->hasUrls()
            || !m_importHandler) {
            if (event) event->ignore();
            return;
        }

        QStringList paths;

        for (const QUrl &url : event->mimeData()->urls()) {
            if (!url.isLocalFile()) continue;
            const QString path = url.toLocalFile();
            const QFileInfo info(path);
            if (info.isFile() && ProjectMediaPaths::isSupportedMediaFile(path))
                paths.append(path);
        }
        if (paths.isEmpty()) {
            event->ignore();
            return;
        }
        // Multiple dropped URLs may point to the same file (including aliases).
        // Normalize and deduplicate them before invoking the import workflow.
        const QStringList uniquePaths =
            ProjectMediaPaths::uniqueExistingRegularFiles(paths);
        if (uniquePaths.isEmpty()) {
            event->ignore();
            return;
        }
        m_importHandler(uniquePaths);
        event->acceptProposedAction();
    }

private:
    std::function<void(const QStringList &)> m_importHandler;
};

#include <cmath>
#include <cstring>
#include <vector>
#include <memory>
#include <algorithm>

namespace {
float faderToLinearGain(int value)
{
    if (value <= 0) return 0.0f;
    const double decibels = (static_cast<double>(value) / 100.0 - 1.0) * 60.0;
    return static_cast<float>(std::pow(10.0, decibels / 20.0));
}

QString faderToLabel(int value)
{
    if (value <= 0) return QStringLiteral("-INF dB");
    const double decibels = (static_cast<double>(value) / 100.0 - 1.0) * 60.0;
    return QStringLiteral("%1 dB").arg(decibels, 0, 'f', 1);
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
float decodedBufferPeak(const QAudioBuffer &buffer)
{
    if (!buffer.isValid() || buffer.frameCount() <= 0
        || buffer.format().channelCount() <= 0)
        return 0.0f;

    const qsizetype sampleCount = static_cast<qsizetype>(buffer.frameCount())
        * buffer.format().channelCount();
    if (sampleCount <= 0) return 0.0f;

    float peak = 0.0f;
    switch (buffer.format().sampleFormat()) {
    case QAudioFormat::UInt8: {
        const auto *samples = buffer.constData<quint8>();
        for (qsizetype i = 0; i < sampleCount; ++i)
            peak = qMax(peak, qAbs((static_cast<float>(samples[i]) - 128.0f) / 128.0f));
        break;
    }
    case QAudioFormat::Int16: {
        const auto *samples = buffer.constData<qint16>();
        for (qsizetype i = 0; i < sampleCount; ++i)
            peak = qMax(peak, qAbs(static_cast<float>(samples[i]) / 32768.0f));
        break;
    }
    case QAudioFormat::Int32: {
        const auto *samples = buffer.constData<qint32>();
        for (qsizetype i = 0; i < sampleCount; ++i)
            peak = qMax(peak, qAbs(static_cast<float>(
                static_cast<double>(samples[i]) / 2147483648.0)));
        break;
    }
    case QAudioFormat::Float: {
        const auto *samples = buffer.constData<float>();
        for (qsizetype i = 0; i < sampleCount; ++i) {
            if (std::isfinite(samples[i]))
                peak = qMax(peak, qAbs(samples[i]));
        }
        break;
    }
    case QAudioFormat::Unknown:
    default:
        break;
    }
    return qBound(0.0f, peak, 1.0f);
}

int peakToMeterValue(float peak)
{
    if (peak <= 0.001f) return 0;
    const double db = 20.0 * std::log10(static_cast<double>(peak));
    return qBound(0, qRound((db + 60.0) / 60.0 * 1000.0), 1000);
}

QString peakToLabel(float peak)
{
    if (peak <= 0.001f) return QStringLiteral("-INF dBFS");
    const double db = 20.0 * std::log10(static_cast<double>(peak));
    return QStringLiteral("%1 dBFS").arg(db, 0, 'f', 1);
}
#endif

void applyLanguageToWidgetTree(QWidget *root, const QString &language)
{
    if (!root) return;
    const auto translated = [&language](QObject *object, const char *key,
                                        const QString &current) {
        const QByteArray propertyName(key);
        if (!object->property(key).isValid())
            object->setProperty(key, current);
        return KadrisLanguage::uiText(
            language, object->property(key).toString());
    };
    const auto widgets = root->findChildren<QWidget *>();
    for (QWidget *widget : widgets) {
        if (auto *button = qobject_cast<QAbstractButton *>(widget))
            button->setText(translated(button, "_kadrisOriginalText", button->text()));
        if (auto *label = qobject_cast<QLabel *>(widget))
            label->setText(translated(label, "_kadrisOriginalText", label->text()));
        if (auto *group = qobject_cast<QGroupBox *>(widget))
            group->setTitle(translated(group, "_kadrisOriginalTitle", group->title()));
        if (auto *dock = qobject_cast<QDockWidget *>(widget))
            dock->setWindowTitle(translated(dock, "_kadrisOriginalTitle", dock->windowTitle()));
        if (auto *combo = qobject_cast<QComboBox *>(widget)) {
            for (int i = 0; i < combo->count(); ++i) {
                const int role = Qt::UserRole + 73;
                if (!combo->itemData(i, role).isValid())
                    combo->setItemData(i, combo->itemText(i), role);
                combo->setItemText(i, KadrisLanguage::uiText(
                    language, combo->itemData(i, role).toString()));
            }
        }
        if (auto *tree = qobject_cast<QTreeWidget *>(widget)) {
            if (tree->headerItem()) {
                for (int i = 0; i < tree->columnCount(); ++i) {
                    const QByteArray key = QByteArray("_kadrisHeader_") + QByteArray::number(i);
                    if (!tree->property(key.constData()).isValid())
                        tree->setProperty(key.constData(), tree->headerItem()->text(i));
                    tree->headerItem()->setText(i, KadrisLanguage::uiText(
                        language, tree->property(key.constData()).toString()));
                }
            }
        }
        if (auto *list = qobject_cast<QListWidget *>(widget)) {
            for (int i = 0; i < list->count(); ++i) {
                const int role = Qt::UserRole + 73;
                if (!list->item(i)->data(role).isValid())
                    list->item(i)->setData(role, list->item(i)->text());
                list->item(i)->setText(KadrisLanguage::uiText(
                    language, list->item(i)->data(role).toString()));
            }
        }
        if (auto *edit = qobject_cast<QLineEdit *>(widget))
            edit->setPlaceholderText(translated(edit, "_kadrisOriginalPlaceholder",
                                                 edit->placeholderText()));
        widget->setToolTip(translated(widget, "_kadrisOriginalToolTip",
                                      widget->toolTip()));
    }
    for (QMenu *menu : root->findChildren<QMenu *>()) {
        menu->setTitle(translated(menu, "_kadrisOriginalTitle", menu->title()));
        for (QAction *action : menu->actions()) {
            action->setText(translated(action, "_kadrisOriginalText", action->text()));
            action->setToolTip(translated(action, "_kadrisOriginalToolTip",
                                          action->toolTip()));
        }
    }
}


QString uiText(const QString &source)
{
    return KadrisLanguage::uiText(
        qApp->property("kadrisLanguage").toString(), source);
}

}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    m_player = new QMediaPlayer(this);
    m_audioOutput = new QAudioOutput(this);
    m_player->setAudioOutput(m_audioOutput);
    m_sourceSink = new QVideoSink(this);
    m_player->setVideoSink(m_sourceSink);

    connect(m_sourceSink, &QVideoSink::videoFrameChanged, this,
        [this](const QVideoFrame &frame) {
            if (m_sequencePlaying || !m_monitor || !frame.isValid())
                return;

            // Source-preview decoder callbacks can also arrive after a seek.
            // Reject frames whose presentation timestamp no longer matches
            // the source player's current position.
            if (!kadrisVideoFrameMatchesPlaybackPosition(
                    frame.startTime(), m_player->position()))
                return;

            m_monitor->setFrame(0, frame.toImage());
        });

    for (int slot = 0; slot < 9; ++slot) {
        m_videoTrackPlayers[slot] = new QMediaPlayer(this);
        m_videoTrackAudioOutputs[slot] = new QAudioOutput(this);
        m_videoTrackAudioOutputs[slot]->setMuted(true);
        m_videoTrackAudioOutputs[slot]->setVolume(1.0f);
        m_videoTrackPlayers[slot]->setAudioOutput(m_videoTrackAudioOutputs[slot]);
        m_videoTrackSinks[slot] = new QVideoSink(this);
        m_videoTrackPlayers[slot]->setVideoSink(m_videoTrackSinks[slot]);

        connect(m_videoTrackSinks[slot], &QVideoSink::videoFrameChanged, this,
            [this, slot](const QVideoFrame &frame) {
                if (!m_monitor || !frame.isValid() || !m_timeline
                    || m_activeVideoClipIds[slot] < 0)
                    return;

                // Decoder callbacks can arrive after a clip has been replaced.
                // Accept a frame only while this slot still points at the clip
                // and source URL currently selected at the playhead.
                const int parentTrack = slot / 3;
                const int childLayer = slot % 3;
                const auto clips = m_timeline->clipsAtTimeOnTrack(
                    m_sequencePositionMs, parentTrack);
                const auto activeClip = std::find_if(clips.cbegin(), clips.cend(),
                    [this, slot, childLayer](const TimelineWidget::ClipInfo &clip) {
                        const int layer = clip.nestedTrack < 0 ? 0 : clip.nestedTrack;
                        return layer == childLayer
                            && clip.id == m_activeVideoClipIds[slot]
                            && QUrl::fromLocalFile(clip.path)
                                == m_videoTrackPlayers[slot]->source();
                    });
                if (activeClip == clips.cend()) return;

                // Compare against the sequence clock, not the decoder's reported
                // position: after a seek that position may still describe the old frame.
                // Unknown backend timestamps remain accepted by the timing helper.
                const qint64 expectedSourcePosition = kadrisSourcePositionMilliseconds(
                    activeClip->sourceInMs, m_sequencePositionMs,
                    activeClip->timelineStartMs, activeClip->playbackRate);
                const qint64 frameToleranceMs = FrameTimebase(
                    m_sequenceFpsNumerator, m_sequenceFpsDenominator)
                    .frameWindowMilliseconds(2);
                if (!kadrisVideoFrameMatchesPlaybackPosition(
                        frame.startTime(), expectedSourcePosition, frameToleranceMs))
                    return;
                m_monitor->setFrame(slot, frame.toImage());
            });
        connect(m_videoTrackPlayers[slot], &QMediaPlayer::mediaStatusChanged, this,
            [this, slot](QMediaPlayer::MediaStatus) {
                handleVideoTrackStatus(slot);
            });
        connect(m_videoTrackPlayers[slot], &QMediaPlayer::errorOccurred, this,
            [this, slot](QMediaPlayer::Error, const QString &message) {
                m_waitingForVideoTrack[slot] = false;
                m_failedVideoTrack[slot] = true;
                if (m_monitor) m_monitor->clearFrame(slot);
                statusBar()->showMessage(
                    QString("Video layer %1: %2").arg(slot + 1).arg(message), 6000);
            });
    }

    for (int track = 0; track < 8; ++track) {
        m_audioTrackPlayers[track] = new QMediaPlayer(this);
        m_audioTrackOutputs[track] = new QAudioOutput(this);
        m_audioTrackOutputs[track]->setVolume(1.0f);
        m_audioTrackPlayers[track]->setAudioOutput(m_audioTrackOutputs[track]);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        m_audioBufferOutputs[track] = new QAudioBufferOutput(this);
        m_audioTrackPlayers[track]->setAudioBufferOutput(m_audioBufferOutputs[track]);
        connect(m_audioBufferOutputs[track], &QAudioBufferOutput::audioBufferReceived,
            this, [this, track](const QAudioBuffer &buffer) {
                m_audioSlotPeaks[track] = qMax(
                    m_audioSlotPeaks[track], decodedBufferPeak(buffer));
            });
#endif

        connect(m_audioTrackPlayers[track], &QMediaPlayer::mediaStatusChanged, this,
            [this, track](QMediaPlayer::MediaStatus) {
                handleAudioTrackStatus(track);
            });
        connect(m_audioTrackPlayers[track], &QMediaPlayer::errorOccurred, this,
            [this, track](QMediaPlayer::Error, const QString &message) {
                m_waitingForAudioTrack[track] = false;
                m_failedAudioTrack[track] = true;
                statusBar()->showMessage(
                    QString("Audio track %1: %2").arg(track + 1).arg(message), 7000);
            });
    }

    buildInterface();
    QSettings exportQueueSettings;
    const QByteArray savedExportQueue = exportQueueSettings.value("ExportQueue/Jobs").toByteArray();
    if (!savedExportQueue.isEmpty()) {
        const QJsonDocument document = QJsonDocument::fromJson(savedExportQueue);
        QString restoreError;
        if (!document.isArray() || !m_exportQueue.restore(document.array(), &restoreError))
            statusBar()->showMessage(QString("Saved export queue could not be restored: %1").arg(restoreError), 7000);
    }
    setAcceptDrops(true);
    applyLanguageToWidgetTree(this, qApp->property("kadrisLanguage").toString());
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    m_audioMeterTimer = new QTimer(this);
    m_audioMeterTimer->setInterval(50);
    connect(m_audioMeterTimer, &QTimer::timeout, this, [this]() {
        for (int parentIndex = 0; parentIndex < 2; ++parentIndex) {
            float outputPeak = 0.0f;
            for (int slot = parentIndex * 4; slot < parentIndex * 4 + 4; ++slot) {
                const QAudioOutput *output = m_audioTrackOutputs[slot];
                if (output && !output->isMuted())
                    outputPeak = qMax(outputPeak,
                        m_audioSlotPeaks[slot] * output->volume());
                m_audioSlotPeaks[slot] *= 0.88f;
                if (m_audioSlotPeaks[slot] < 0.001f)
                    m_audioSlotPeaks[slot] = 0.0f;
            }
            const float displayedPeak = KadrisAudio::updatePeakHold(
                outputPeak, m_audioPeakHold[parentIndex], m_audioClipLatched[parentIndex]);
            if (m_audioPeakMeters[parentIndex])
                m_audioPeakMeters[parentIndex]->setValue(peakToMeterValue(displayedPeak));
            if (m_audioPeakLabels[parentIndex])
                m_audioPeakLabels[parentIndex]->setText(
                    QStringLiteral("PEAK %1").arg(peakToLabel(m_audioPeakHold[parentIndex])));
            if (m_audioClipIndicators[parentIndex])
                m_audioClipIndicators[parentIndex]->setVisible(
                    m_audioClipLatched[parentIndex]);
        }
    });
    m_audioMeterTimer->start();
#endif
    applyAudioMixerState();
    m_exportQueueRunner = new ExportQueueRunner(this);
    // A running FFmpeg process cannot survive an application crash. The queue
    // restores that job as pending; remove only its uncommitted intermediate
    // files so the next attempt starts cleanly and disk space is reclaimed.
    for (const ExportQueue::Job &job : m_exportQueue.jobs()) {
        if (job.status == ExportQueue::Status::Queued)
            ExportQueueRunner::cleanupInterruptedTemporaryFiles(job.outputPath);
    }
    m_exportQueueProgress = new QProgressBar(this);
    m_exportQueueProgress->setRange(0, 1000);
    m_exportQueueProgress->setValue(0);
    m_exportQueueProgress->setTextVisible(true);
    m_exportQueueProgress->setFixedWidth(190);
    m_exportQueueProgress->setFormat("%p%");
    m_exportQueueProgress->hide();
    statusBar()->addPermanentWidget(m_exportQueueProgress);
    connect(m_exportQueueRunner, &ExportQueueRunner::progressChanged, this,
        [this](int progress) {
            if (!m_exportQueueProgress) return;
            m_exportQueueProgress->show();
            if (progress < 0) {
                m_exportQueueProgress->setRange(0, 0);
                m_exportQueueProgress->setFormat(uiText("Rendering..."));
            } else {
                m_exportQueueProgress->setRange(0, 1000);
                m_exportQueueProgress->setValue(qBound(0, progress, 1000));
                m_exportQueueProgress->setFormat("%p%");
            }
            statusBar()->showMessage(uiText("Rendering queued export..."));
        });
    connect(m_exportQueueRunner, &ExportQueueRunner::finished, this,
        [this](bool succeeded, bool cancelled, const QString &error) {
            if (m_activeExportQueueIndex >= 0)
                m_exportQueue.finish(m_activeExportQueueIndex, succeeded, error, cancelled);
            m_activeExportQueueIndex = -1;
            persistExportQueue();
            if (m_exportQueueProgress) m_exportQueueProgress->hide();
            statusBar()->showMessage(cancelled
                ? uiText("Queued export cancelled")
                : (succeeded ? uiText("Queued export completed successfully")
                    : QString("%1: %2").arg(uiText("Queued export failed"), error)), 8000);
            QTimer::singleShot(0, this, &MainWindow::startNextExportQueueJob);
        });
    buildMenus();

    // Dock topology changed when the Program Monitor became independently dockable.
    // Older saved states can restore incompatible split geometry and collapse the
    // central editor area, so migrate once to the new default layout.
    QSettings workspaceSettings;
    constexpr int workspaceLayoutVersion = 2;
    const int savedLayoutVersion =
        workspaceSettings.value("Workspace/LayoutVersion", 0).toInt();
    if (savedLayoutVersion < workspaceLayoutVersion) {
        workspaceSettings.remove("Workspace/Layout");
        workspaceSettings.setValue("Workspace/LayoutVersion", workspaceLayoutVersion);
        workspaceSettings.sync();
    } else {
        const QByteArray savedWorkspace =
            workspaceSettings.value("Workspace/Layout").toByteArray();
        if (!savedWorkspace.isEmpty() && !restoreState(savedWorkspace, 1))
            statusBar()->showMessage(
                "Saved workspace layout could not be restored; using defaults", 5000);
    }

    connect(m_player, &QMediaPlayer::positionChanged, this, &MainWindow::updatePosition);
    connect(m_player, &QMediaPlayer::durationChanged, this, &MainWindow::updateDuration);
    connect(m_player, &QMediaPlayer::errorOccurred, this,
        [this](QMediaPlayer::Error, const QString &message) {
            statusBar()->showMessage(QString("Source playback error: %1").arg(message), 8000);
        });
    connect(m_player, &QMediaPlayer::playbackStateChanged, this,
        [this](QMediaPlayer::PlaybackState state) {
            m_playButton->setText(state == QMediaPlayer::PlayingState ? "Pause" : "Source Play");
        });

    m_sequenceTimer = new QTimer(this);
    m_sequenceTimer->setInterval(16);
    connect(m_sequenceTimer, &QTimer::timeout, this, &MainWindow::tickSequencePlayback);

    // Keep a crash-recovery snapshot beside the saved project once per minute.
    m_autosaveTimer = new QTimer(this);
    m_autosaveTimer->setInterval(60000);
    connect(m_autosaveTimer, &QTimer::timeout, this, &MainWindow::autosaveProject);
    m_autosaveTimer->start();

    // Offer recovery of an unsaved session from the previous application run.
    QTimer::singleShot(0, this, &MainWindow::recoverUntitledProject);

    connect(m_timeline, &TimelineWidget::nestedSequenceDoubleClicked, this,
        [this](int) {
            if (!openSelectedNestedSequence())
                statusBar()->showMessage("This nested sequence could not be opened", 4000);
        });
    connect(m_timeline, &TimelineWidget::clipActivated, this,
        [this](const QString &path) {
            m_inspectorLabel->setText(QString("Timeline clip: %1\n\n"
                "Use the timeline controls to move, trim, split, or remove this clip.")
                .arg(QFileInfo(path).fileName()));
        });
    connect(m_timeline, &TimelineWidget::clipSelectionChanged, this,
        [this](int clipId, const QString &path, int track) {
            m_selectedTimelineClipId = clipId;
            if (clipId < 0) {
                m_inspectorLabel->setText("No timeline clip selected. Color controls are stored per clip.");
                m_clipPlaybackRateSpin->setEnabled(false);
                m_clipTimelineStartSpin->setEnabled(false);
                m_clipSourceInSpin->setEnabled(false);
                m_clipSourceOutSpin->setEnabled(false);
                return;
            }
            TimelineWidget::ClipInfo clip;
            if (!m_timeline->selectedClipInfo(&clip)) return;
            const QSignalBlocker b0(m_clipColorSliders[0]);
            const QSignalBlocker b1(m_clipColorSliders[1]);
            const QSignalBlocker b2(m_clipColorSliders[2]);
            const QSignalBlocker b3(m_clipColorSliders[3]);
            const QSignalBlocker b4(m_clipColorSliders[4]);
            const QSignalBlocker b5(m_clipColorSliders[5]);
            const QSignalBlocker b6(m_clipColorSliders[6]);
            const QSignalBlocker b7(m_clipColorSliders[7]);
            const QSignalBlocker b8(m_clipColorSliders[8]);
            const QSignalBlocker t0(m_clipTransformSliders[0]);
            const QSignalBlocker t1(m_clipTransformSliders[1]);
            const QSignalBlocker t2(m_clipTransformSliders[2]);
            const QSignalBlocker opacityBlocker(m_clipOpacitySlider);
            const QSignalBlocker playbackRateBlocker(m_clipPlaybackRateSpin);
            const QSignalBlocker timelineStartBlocker(m_clipTimelineStartSpin);
            const QSignalBlocker sourceInBlocker(m_clipSourceInSpin);
            const QSignalBlocker sourceOutBlocker(m_clipSourceOutSpin);
            const QSignalBlocker blendBlocker(m_clipBlendModeCombo);
            const QSignalBlocker interpolationBlocker(m_keyframeInterpolationCombo);
            const QSignalBlocker bezierX1Blocker(m_keyframeBezierControls[0]);
            const QSignalBlocker bezierY1Blocker(m_keyframeBezierControls[1]);
            const QSignalBlocker bezierX2Blocker(m_keyframeBezierControls[2]);
            const QSignalBlocker bezierY2Blocker(m_keyframeBezierControls[3]);
            const QSignalBlocker transformInterpolationBlocker(m_transformInterpolationCombo);
            const QSignalBlocker transformBezier0Blocker(m_transformBezierControls[0]);
            const QSignalBlocker transformBezier1Blocker(m_transformBezierControls[1]);
            const QSignalBlocker transformBezier2Blocker(m_transformBezierControls[2]);
            const QSignalBlocker transformBezier3Blocker(m_transformBezierControls[3]);
            const QSignalBlocker audioVolumeBlocker(m_clipAudioVolumeSlider);
            const QSignalBlocker clipAudioMuteBlocker(m_clipAudioMuteCheckBox);
            const QSignalBlocker fadeInBlocker(m_clipFadeInSlider);
            const QSignalBlocker fadeOutBlocker(m_clipFadeOutSlider);
            const QSignalBlocker audioInterpolationBlocker(m_audioKeyframeInterpolationCombo);
            const QSignalBlocker audioBezier0Blocker(m_audioKeyframeBezierControls[0]);
            const QSignalBlocker audioBezier1Blocker(m_audioKeyframeBezierControls[1]);
            const QSignalBlocker audioBezier2Blocker(m_audioKeyframeBezierControls[2]);
            const QSignalBlocker audioBezier3Blocker(m_audioKeyframeBezierControls[3]);
            m_clipColorSliders[0]->setValue(clip.brightness);
            m_clipColorSliders[1]->setValue(clip.contrast);
            m_clipColorSliders[2]->setValue(clip.saturation);
            m_clipColorSliders[3]->setValue(clip.shadows);
            m_clipColorSliders[4]->setValue(clip.midtones);
            m_clipColorSliders[5]->setValue(clip.highlights);
            m_clipColorSliders[6]->setValue(clip.redCurve);
            m_clipColorSliders[7]->setValue(clip.greenCurve);
            m_clipColorSliders[8]->setValue(clip.blueCurve);
            m_clipTransformSliders[0]->setValue(clip.scale);
            m_clipTransformSliders[1]->setValue(clip.positionX);
            m_clipTransformSliders[2]->setValue(clip.positionY);
            m_clipOpacitySlider->setValue(clip.opacity);
            m_clipPlaybackRateSpin->setValue(clip.playbackRate);
            m_clipPlaybackRateSpin->setEnabled(!m_timeline->isTrackLocked(clip.track));
            const bool timingEditable = !m_timeline->isTrackLocked(clip.track);
            m_clipTimelineStartSpin->setValue(clip.timelineStartMs / 1000.0);
            m_clipSourceInSpin->setValue(clip.sourceInMs / 1000.0);
            m_clipSourceOutSpin->setValue((clip.sourceInMs
                + qRound64(clip.durationMs * clip.playbackRate)) / 1000.0);
            m_clipTimelineStartSpin->setEnabled(timingEditable);
            m_clipSourceInSpin->setEnabled(timingEditable);
            m_clipSourceOutSpin->setEnabled(timingEditable);
            m_clipBlendModeCombo->setCurrentIndex(clip.blendMode);
            m_keyframeInterpolationCombo->setCurrentIndex(clip.keyframeInterpolation);
            m_keyframeBezierControls[0]->setValue(clip.bezierX1);
            m_keyframeBezierControls[1]->setValue(clip.bezierY1);
            m_keyframeBezierControls[2]->setValue(clip.bezierX2);
            m_keyframeBezierControls[3]->setValue(clip.bezierY2);
            int transformInterpolation = 0;
            double tx1 = 0.25, ty1 = 0.1, tx2 = 0.25, ty2 = 1.0;
            const bool hasTransformKeyframe = m_timeline->transformKeyframeSettings(
                clipId, m_timeline->playheadMs(), &transformInterpolation, &tx1, &ty1, &tx2, &ty2);
            m_transformInterpolationCombo->setEnabled(hasTransformKeyframe);
            for (QDoubleSpinBox *control : m_transformBezierControls)
                control->setEnabled(hasTransformKeyframe);
            if (hasTransformKeyframe) {
                m_transformInterpolationCombo->setCurrentIndex(transformInterpolation);
                m_transformBezierControls[0]->setValue(tx1);
                m_transformBezierControls[1]->setValue(ty1);
                m_transformBezierControls[2]->setValue(tx2);
                m_transformBezierControls[3]->setValue(ty2);
            }
            int audioInterpolation = 0;
            double ax1 = 0.25, ay1 = 0.1, ax2 = 0.25, ay2 = 1.0;
            const bool hasAudioKeyframe = m_timeline->audioVolumeKeyframeSettings(
                clipId, m_timeline->playheadMs(), &audioInterpolation, &ax1, &ay1, &ax2, &ay2);
            m_audioKeyframeInterpolationCombo->setEnabled(hasAudioKeyframe);
            for (QDoubleSpinBox *control : m_audioKeyframeBezierControls)
                control->setEnabled(hasAudioKeyframe);
            if (hasAudioKeyframe) {
                m_audioKeyframeInterpolationCombo->setCurrentIndex(audioInterpolation);
                m_audioKeyframeBezierControls[0]->setValue(ax1);
                m_audioKeyframeBezierControls[1]->setValue(ay1);
                m_audioKeyframeBezierControls[2]->setValue(ax2);
                m_audioKeyframeBezierControls[3]->setValue(ay2);
            }
            m_audioKeyframeCountLabel->setText(QString("Volume keyframes: %1")
                .arg(m_timeline->audioVolumeKeyframeCount(clipId)));
            m_clipAudioVolumeSlider->setValue(clip.audioVolume);
            m_clipAudioMuteCheckBox->setChecked(clip.audioMuted);
            m_clipFadeInSlider->setValue(clip.fadeInMs);
            m_clipFadeOutSlider->setValue(clip.fadeOutMs);
            if (clip.track < 3)
                m_monitor->setTrackTransform(clip.track, clip.scale, clip.positionX, clip.positionY);
            if (clip.track < 3) m_monitor->setTrackOpacity(clip.track, clip.opacity);
            if (clip.track < 3) m_monitor->setTrackBlendMode(clip.track, clip.blendMode);
            {
                const QSignalBlocker blurBlocker(m_imageEffectSliders[0]);
                const QSignalBlocker sharpenBlocker(m_imageEffectSliders[1]);
                const QSignalBlocker vignetteBlocker(m_imageEffectSliders[2]);
                m_imageEffectSliders[0]->setValue(clip.blur);
                m_imageEffectSliders[1]->setValue(clip.sharpen);
                m_imageEffectSliders[2]->setValue(clip.vignette);
                if (m_appliedEffectsList) {
                    const QSignalBlocker listBlocker(m_appliedEffectsList);
                    for (int i = 0; i < m_appliedEffectsList->count(); ++i) {
                        QListWidgetItem *item = m_appliedEffectsList->item(i);
                        const QString effect = item->data(Qt::UserRole).toString();
                        const int value = effect == "Blur" ? clip.blur
                            : effect == "Sharpen" ? clip.sharpen : clip.vignette;
                        item->setCheckState(value > 0 ? Qt::Checked : Qt::Unchecked);
                    }
                }
            }
            if (clip.track < 3) m_monitor->setTrackImageEffects(clip.track, clip.blur, clip.sharpen, clip.vignette);
            if (clip.track < 3) {
                m_monitor->setTrackColorGrade(clip.track, clip.brightness, clip.contrast,
                    clip.saturation, clip.shadows, clip.midtones, clip.highlights,
                    clip.redCurve, clip.greenCurve, clip.blueCurve);
            }
            if (clip.nestedSequence) {
                m_inspectorLabel->setText(QString(
                    "Nested sequence: %1\\nClip ID: %2\\nTrack: %3\\nContained clips: %4\\n\\n"
                    "Double-click or choose Sequence > Open Selected Nested Sequence to edit its contents.\\n"
                    "Use Ctrl+Shift+U to unnest and return its clips to the parent timeline.")
                    .arg(clip.nestedName).arg(clipId)
                    .arg(track < 3 ? QString("V%1").arg(track + 1) : QString("A%1").arg(track - 2))
                    .arg(clip.nestedClips.size()));
            } else {
                m_inspectorLabel->setText(QString("Selected clip: %1\\nClip ID: %2\\nTrack: %3\\n\\nColor settings are saved with this clip.")
                    .arg(QFileInfo(path).fileName()).arg(clipId)
                    .arg(track < 3 ? QString("V%1").arg(track + 1) : QString("A%1").arg(track - 2)));
            }
        });
    connect(m_timeline, &TimelineWidget::playheadChanged, this,
        [this](qint64 position) {
            m_sequencePositionMs = position;
            if (m_sequencePlaying && !m_updatingPlayheadFromPlayback) {
                // A user seek becomes the new monotonic playback-clock origin.
                m_sequenceClockOriginMs = position;
                m_sequenceClock.restart();
                syncVideoTracks();
                syncAudioTracks();
            }
            updateSequenceTimeLabel();
            if (m_selectedTimelineClipId >= 0 && m_audioKeyframeInterpolationCombo) {
                int interpolation = 0;
                double x1 = 0.25, y1 = 0.1, x2 = 0.25, y2 = 1.0;
                const bool found = m_timeline->audioVolumeKeyframeSettings(
                    m_selectedTimelineClipId, position, &interpolation, &x1, &y1, &x2, &y2);
                const QSignalBlocker comboBlocker(m_audioKeyframeInterpolationCombo);
                const QSignalBlocker x1Blocker(m_audioKeyframeBezierControls[0]);
                const QSignalBlocker y1Blocker(m_audioKeyframeBezierControls[1]);
                const QSignalBlocker x2Blocker(m_audioKeyframeBezierControls[2]);
                const QSignalBlocker y2Blocker(m_audioKeyframeBezierControls[3]);
                m_audioKeyframeInterpolationCombo->setEnabled(found);
                for (QDoubleSpinBox *control : m_audioKeyframeBezierControls)
                    control->setEnabled(found);
                if (found) {
                    m_audioKeyframeInterpolationCombo->setCurrentIndex(interpolation);
                    m_audioKeyframeBezierControls[0]->setValue(x1);
                    m_audioKeyframeBezierControls[1]->setValue(y1);
                    m_audioKeyframeBezierControls[2]->setValue(x2);
                    m_audioKeyframeBezierControls[3]->setValue(y2);
                }
            }
            if (m_selectedTimelineClipId >= 0 && m_transformInterpolationCombo) {
                int interpolation = 0;
                double x1 = 0.25, y1 = 0.1, x2 = 0.25, y2 = 1.0;
                const bool found = m_timeline->transformKeyframeSettings(
                    m_selectedTimelineClipId, position, &interpolation, &x1, &y1, &x2, &y2);
                const QSignalBlocker comboBlocker(m_transformInterpolationCombo);
                const QSignalBlocker x1Blocker(m_transformBezierControls[0]);
                const QSignalBlocker y1Blocker(m_transformBezierControls[1]);
                const QSignalBlocker x2Blocker(m_transformBezierControls[2]);
                const QSignalBlocker y2Blocker(m_transformBezierControls[3]);
                m_transformInterpolationCombo->setEnabled(found);
                for (QDoubleSpinBox *control : m_transformBezierControls)
                    control->setEnabled(found);
                if (found) {
                    m_transformInterpolationCombo->setCurrentIndex(interpolation);
                    m_transformBezierControls[0]->setValue(x1);
                    m_transformBezierControls[1]->setValue(y1);
                    m_transformBezierControls[2]->setValue(x2);
                    m_transformBezierControls[3]->setValue(y2);
                }
            }
            if (m_sequencePlaying) {
                // A manual timeline seek must reload every active track at its new source in-point.
                m_sequenceClockOriginMs = position;
                if (m_sequenceClock.isValid()) m_sequenceClock.restart();
                else m_sequenceClock.start();

                for (int slot = 0; slot < 9; ++slot) {
                    m_videoTrackPlayers[slot]->stop();
                    m_videoTrackPlayers[slot]->setSource(QUrl());
                    m_activeVideoClipIds[slot] = -1;
                    m_waitingForVideoTrack[slot] = false;
                    m_failedVideoTrack[slot] = false;
                    m_monitor->clearFrame(slot);
                }
                for (int track = 0; track < 8; ++track) {
                    m_audioTrackPlayers[track]->stop();
                    m_audioTrackPlayers[track]->setSource(QUrl());
                    m_activeAudioClipIds[track] = -1;
                    m_waitingForAudioTrack[track] = false;
                    m_failedAudioTrack[track] = false;
                }
                syncVideoTracks();
                syncAudioTracks();
            } else {
                refreshPausedTimelinePreview();
            }
        });
    connect(m_timeline, &TimelineWidget::trackStateChanged, this,
        [this](int track) {
            if (track >= 0 && track < 3 && m_sequencePlaying) syncVideoTracks();
            if (track >= 3 && track < 5) applyAudioMixerState();
            statusBar()->showMessage(QString("%1 %2")
                .arg(track < 3 ? "VIDEO" : "AUDIO")
                .arg(track < 3 ? track + 1 : track - 2) + " track settings updated", 2500);
        });
        m_lastTimelineState = captureTimelineState();
    connect(m_timeline, &TimelineWidget::timelineEdited, this,
        [this]() {
            const QJsonObject currentState = captureTimelineState();
            if (!m_restoringTimeline && currentState != m_lastTimelineState) {
                m_projectDirty = true;
                m_undoHistory.append(m_lastTimelineState);
                if (m_undoHistory.size() > 100) m_undoHistory.removeFirst();
                m_redoHistory.clear();
                m_lastTimelineState = currentState;
            }
            if (m_sequencePlaying) {
                stopSequencePlayback(false);
                statusBar()->showMessage("Timeline changed — playback stopped", 4000);
            }
        });

    updateWindowTitle();
    statusBar()->showMessage("Ready — create a project or import media");

    // Fit the initial editor window to the actual desktop. A fixed 1440x900
    // window clips the Inspector and Timeline on smaller displays and in CI.
    QScreen *screen = QApplication::primaryScreen();
    const QRect available = screen
        ? screen->availableGeometry() : QRect(0, 0, 1280, 800);
    // Never force a 900x680 minimum onto a smaller desktop: that makes the
    // window extend beyond the usable screen area (especially with DPI scaling).
    const int maxWidth = qMax(640, qMin(1600, available.width() - 32));
    const int maxHeight = qMax(360, qMin(900, available.height() - 48));
    // Keep the editor window at 16:9 on a Full HD desktop while respecting
    // the actual available logical geometry (including Windows DPI scaling).
    int initialWidth = qMin(maxWidth, qRound(maxHeight * 16.0 / 9.0));
    int initialHeight = qRound(initialWidth * 9.0 / 16.0);
    if (initialHeight > maxHeight) {
        initialHeight = maxHeight;
        initialWidth = qRound(initialHeight * 16.0 / 9.0);
    }
    setMinimumSize(640, 360);
    resize(initialWidth, initialHeight);
    if (available.isValid()) {
        const int x = available.x() + qMax(0, (available.width() - initialWidth) / 2);
        const int y = available.y() + qMax(0, (available.height() - initialHeight) / 2);
        move(x, y);
    }
}

void MainWindow::rememberRecentProject(const QString &path)
{
    if (path.isEmpty() || !path.endsWith(".kadris", Qt::CaseInsensitive))
        return;
    QSettings settings;
    QStringList recent = settings.value("RecentProjects").toStringList();
    recent.removeAll(path);
    recent.prepend(path);
    while (recent.size() > 10)
        recent.removeLast();
    settings.setValue("RecentProjects", recent);
}

void MainWindow::loadScreenshotDemo()
{
    // Use real timeline serialization so the automated screenshot exercises the
    // same nested-sequence model that projects save and reopen.
    const QJsonObject openingClip{
        {"id", 9101}, {"path", "Demo_Footage_Opening.mp4"}, {"track", 0},
        {"timelineStartMs", 0}, {"sourceInMs", 0}, {"durationMs", 2000},
        {"sourceDurationMs", 2000}, {"durationKnown", true}
    };
    const QJsonObject nestedWideShot{
        {"id", 9102}, {"path", "Demo_Footage_Wide.mp4"}, {"track", 0},
        {"timelineStartMs", 0}, {"sourceInMs", 0}, {"durationMs", 1500},
        {"sourceDurationMs", 1500}, {"durationKnown", true}
    };
    const QJsonObject nestedCloseUp{
        {"id", 9103}, {"path", "Demo_Footage_Closeup.mp4"}, {"track", 1},
        {"timelineStartMs", 1500}, {"sourceInMs", 250}, {"durationMs", 1500},
        {"sourceDurationMs", 1750}, {"durationKnown", true}
    };
    const QJsonObject montageNest{
        {"id", 9104}, {"path", "nest://9104"}, {"track", 0},
        {"timelineStartMs", 2000}, {"sourceInMs", 0}, {"durationMs", 3000},
        {"sourceDurationMs", 3000}, {"durationKnown", true},
        {"nestedSequence", true}, {"nestedName", "Mountain Montage"},
        {"nestedClips", QJsonArray{nestedWideShot, nestedCloseUp}},
        {"nestedTrackStates", m_timeline->trackStatesToJson()}
    };
    const QJsonObject closingClip{
        {"id", 9105}, {"path", "Demo_Footage_Sunset.mp4"}, {"track", 0},
        {"timelineStartMs", 5000}, {"sourceInMs", 0}, {"durationMs", 2000},
        {"sourceDurationMs", 2000}, {"durationKnown", true}
    };

    m_nestedEditStack.clear();
    updateSequenceBreadcrumb();
    m_timeline->fromJson(QJsonArray{openingClip, montageNest, closingClip});
    m_timeline->markersFromJson(QJsonArray{
        QJsonObject{{"timeMs", 0}, {"label", "Opening"}},
        QJsonObject{{"timeMs", 2000}, {"label", "Montage"}},
        QJsonObject{{"timeMs", 5000}, {"label", "Closing"}}
    });
    m_timeline->selectClipById(9104);
    m_projectPath.clear();
    m_projectDirty = false;
    setWindowTitle("Nest Demo — Kadris Studio");
    m_inspectorLabel->setText(
        "NESTED SEQUENCE: Mountain Montage\n"
        "2 clips · 2 tracks · 3 seconds\n\n"
        "Double-click the Nest to open it. Use Unnest to restore its clips.");
    // Give the automated editor demo a visible, self-contained preview frame.
    // This is generated artwork, not bundled or licensed source footage.
    QImage demoFrame(1280, 720, QImage::Format_ARGB32_Premultiplied);
    demoFrame.fill(QColor(19, 28, 48));
    {
        QPainter painter(&demoFrame);
        painter.setRenderHint(QPainter::Antialiasing, true);
        QLinearGradient sky(0, 0, 0, 720);
        sky.setColorAt(0.0, QColor(22, 38, 72));
        sky.setColorAt(0.62, QColor(91, 83, 119));
        sky.setColorAt(1.0, QColor(226, 139, 103));
        painter.fillRect(demoFrame.rect(), sky);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(255, 202, 139));
        painter.drawEllipse(QRectF(880, 130, 116, 116));

        QPainterPath distantRidge;
        distantRidge.moveTo(0, 500);
        distantRidge.lineTo(170, 290);
        distantRidge.lineTo(300, 410);
        distantRidge.lineTo(480, 235);
        distantRidge.lineTo(680, 455);
        distantRidge.lineTo(850, 310);
        distantRidge.lineTo(1080, 470);
        distantRidge.lineTo(1280, 340);
        distantRidge.lineTo(1280, 720);
        distantRidge.lineTo(0, 720);
        distantRidge.closeSubpath();
        painter.setBrush(QColor(54, 72, 101));
        painter.drawPath(distantRidge);

        QPainterPath foreground;
        foreground.moveTo(0, 570);
        foreground.lineTo(210, 430);
        foreground.lineTo(410, 570);
        foreground.lineTo(650, 390);
        foreground.lineTo(900, 590);
        foreground.lineTo(1110, 440);
        foreground.lineTo(1280, 540);
        foreground.lineTo(1280, 720);
        foreground.lineTo(0, 720);
        foreground.closeSubpath();
        painter.setBrush(QColor(27, 45, 59));
        painter.drawPath(foreground);

        painter.setPen(QColor(245, 239, 230));
        QFont titleFont = painter.font();
        titleFont.setPixelSize(34);
        titleFont.setBold(true);
        painter.setFont(titleFont);
        painter.drawText(QRect(58, 570, 700, 54), Qt::AlignLeft | Qt::AlignVCenter,
                         "MOUNTAIN MONTAGE");
        QFont subtitleFont = painter.font();
        subtitleFont.setPixelSize(17);
        subtitleFont.setBold(false);
        painter.setFont(subtitleFont);
        painter.setPen(QColor(225, 219, 218));
        painter.drawText(QRect(60, 624, 700, 34), Qt::AlignLeft | Qt::AlignVCenter,
                         "KadrisStudio preview  •  Generated demo artwork");
    }
    m_monitor->setFrame(0, demoFrame);
    m_monitor->setCaption("Mountain Montage — Demo Preview");
    statusBar()->showMessage("Screenshot demo loaded — select or open the Mountain Montage Nest", 7000);
}

void MainWindow::showWelcomeScreen()
{
    QDialog dialog(this);
    dialog.setObjectName("welcomeDialog");
    dialog.setWindowTitle("Welcome to KadrisStudio");
    dialog.setModal(true);
    dialog.setMinimumSize(900, 590);
    dialog.resize(980, 640);

    auto *root = new QVBoxLayout(&dialog);
    root->setContentsMargins(30, 26, 30, 26);
    root->setSpacing(18);

    auto *brand = new QLabel("K A D R I S  S T U D I O");
    brand->setObjectName("welcomeBrand");
    root->addWidget(brand);

    auto *headline = new QLabel("Make something extraordinary.");
    headline->setObjectName("welcomeHeadline");
    root->addWidget(headline);

    auto *subtitle = new QLabel(
        "Your creative workspace for video, sound and storytelling.");
    subtitle->setObjectName("welcomeSubtitle");
    root->addWidget(subtitle);

    auto *columns = new QHBoxLayout();
    columns->setSpacing(18);

    auto *startPanel = new QFrame();
    startPanel->setObjectName("welcomePanel");
    auto *startLayout = new QVBoxLayout(startPanel);
    startLayout->setContentsMargins(22, 22, 22, 22);
    startLayout->setSpacing(14);
    auto *startTitle = new QLabel("START CREATING");
    startTitle->setObjectName("sectionTitle");
    startLayout->addWidget(startTitle);

    auto *newButton = new QPushButton("＋   New Project");
    newButton->setObjectName("welcomePrimary");
    newButton->setMinimumHeight(54);
    auto *openButton = new QPushButton("Open Project…");
    openButton->setObjectName("welcomeSecondary");
    openButton->setMinimumHeight(48);
    startLayout->addWidget(newButton);
    startLayout->addWidget(openButton);

    auto *tips = new QLabel(
        "Start with an empty timeline, then import your video, audio and image files.\n\n"
        "Tip: save your project in its own folder to keep media organised.");
    tips->setObjectName("mutedLabel");
    tips->setWordWrap(true);
    startLayout->addSpacing(10);
    startLayout->addWidget(tips);
    startLayout->addStretch();

    auto *recentPanel = new QFrame();
    recentPanel->setObjectName("welcomePanel");
    auto *recentLayout = new QVBoxLayout(recentPanel);
    recentLayout->setContentsMargins(22, 22, 22, 22);
    recentLayout->setSpacing(12);
    auto *recentTitle = new QLabel("RECENT PROJECTS");
    recentTitle->setObjectName("sectionTitle");
    recentLayout->addWidget(recentTitle);

    auto *recentList = new QListWidget();
    recentList->setObjectName("welcomeRecentList");
    recentList->setMinimumWidth(420);
    recentList->setSpacing(4);
    QSettings settings;
    const QStringList recentProjects = settings.value("RecentProjects").toStringList();
    for (const QString &path : recentProjects) {
        if (!QFileInfo::exists(path))
            continue;
        auto *item = new QListWidgetItem(
            QString("%1\n%2").arg(QFileInfo(path).completeBaseName(), path));
        item->setData(Qt::UserRole, path);
        recentList->addItem(item);
    }
    if (recentList->count() > 0)
        recentList->setCurrentRow(0);
    if (recentList->count() == 0) {
        auto *empty = new QLabel("Your recent projects will appear here.");
        empty->setObjectName("welcomeEmptyState");
        empty->setWordWrap(true);
        empty->setAlignment(Qt::AlignCenter);
        empty->setMinimumHeight(110);
        recentLayout->addWidget(empty, 1);
    } else {
        recentLayout->addWidget(recentList, 1);
    }

    auto *openRecentButton = new QPushButton("Open Selected Project");
    openRecentButton->setObjectName("welcomeRecentAction");
    openRecentButton->setMinimumHeight(42);
    openRecentButton->setEnabled(recentList->currentItem() != nullptr);
    recentLayout->addWidget(openRecentButton);
    connect(recentList, &QListWidget::currentRowChanged,
        openRecentButton, [openRecentButton](int row) {
            openRecentButton->setEnabled(row >= 0);
        });

    columns->addWidget(startPanel, 1);
    columns->addWidget(recentPanel, 2);
    root->addLayout(columns, 1);

    auto *footer = new QHBoxLayout();
    auto *version = new QLabel("KadrisStudio 0.1.0 Beta  •  Windows x64");
    version->setObjectName("mutedLabel");
    auto *continueButton = new QPushButton("Continue to Editor");
    continueButton->setObjectName("welcomeContinue");
    footer->addWidget(version);
    footer->addStretch();
    footer->addWidget(continueButton);
    root->addLayout(footer);

    int selectedAction = 0;
    connect(newButton, &QPushButton::clicked, &dialog, [&]() {
        selectedAction = 1;
        dialog.accept();
    });
    connect(openButton, &QPushButton::clicked, &dialog, [&]() {
        selectedAction = 2;
        dialog.accept();
    });
    connect(continueButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(openRecentButton, &QPushButton::clicked, &dialog, [&]() {
        selectedAction = 3;
        dialog.accept();
    });
    connect(recentList, &QListWidget::itemDoubleClicked,
        &dialog, [&](QListWidgetItem *) {
            selectedAction = 3;
            dialog.accept();
        });

    if (dialog.exec() != QDialog::Accepted)
        return;

    if (selectedAction == 1) {
        newProject();
    } else if (selectedAction == 2) {
        openProject();
    } else if (selectedAction == 3) {
        QListWidgetItem *item = recentList->currentItem();
        if (item)
            openRecentProject(item->data(Qt::UserRole).toString());
    }
}

void MainWindow::buildInterface()
{
    // Use a nested, editor-style dock layout rather than stacking every panel
    // around the preview as unrelated floating-style panes.
    setDockNestingEnabled(true);
    // Let the timeline span the full editor width, including beneath the side docks.
    setCorner(Qt::BottomLeftCorner, Qt::BottomDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::BottomDockWidgetArea);
    setTabPosition(Qt::AllDockWidgetAreas, QTabWidget::North);
    setDockOptions(QMainWindow::AnimatedDocks | QMainWindow::AllowNestedDocks
                   | QMainWindow::AllowTabbedDocks | QMainWindow::GroupedDragging);

    auto *central = new QWidget(this);
    central->setObjectName("programMonitorWorkspace");
    // Reserve enough horizontal space for a usable 16:9 preview even when
    // the application is opened on a compact 1024-pixel desktop.
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(10, 8, 10, 8);
    layout->setSpacing(8);

    auto *header = new QHBoxLayout();
    auto *title = new QLabel("PROGRAM MONITOR");
    title->setObjectName("sectionTitle");
    m_sourceLabel = new QLabel("No source loaded");
    m_sourceLabel->setObjectName("mutedLabel");
    header->addWidget(title);
    header->addStretch();
    header->addWidget(m_sourceLabel);
    layout->addLayout(header);

    m_monitor = new ProgramMonitorWidget(central);
    m_monitor->setObjectName("programMonitorSurface");
    connect(m_monitor, &ProgramMonitorWidget::multicamAngleSelected, this,
        [this](int angle) { selectMulticamAngle(angle); });
    m_monitor->setMinimumSize(240, 135);
    m_monitor->setCaption("Source and timeline preview");
    layout->addWidget(m_monitor, 1);
    auto *transport = new QHBoxLayout();
    m_playButton = new QPushButton("Play");
    m_playButton->setToolTip("Play or pause the source preview");
    m_playButton->setObjectName("sourcePlayButton");
    auto *stopSource = new QPushButton("Stop");
    stopSource->setObjectName("sourceStopButton");
    stopSource->setToolTip("Stop source playback and return to the start");
    m_seekSlider = new QSlider(Qt::Horizontal);
    m_seekSlider->setObjectName("sourceSeekSlider");
    m_seekSlider->setRange(0, 0);
    m_timeLabel = new QLabel("00:00 / 00:00");
    m_timeLabel->setObjectName("timecodeLabel");
    m_timeLabel->setMinimumWidth(82);

    m_sequenceButton = new QPushButton("Play");
    m_sequenceButton->setToolTip("Play or pause the timeline sequence");
    m_sequenceButton->setObjectName("sequencePlayButton");
    auto *stopSequence = new QPushButton("Stop");
    stopSequence->setObjectName("sequenceStopButton");
    stopSequence->setToolTip("Stop timeline playback and return to the playhead");
    m_sequenceTimeLabel = new QLabel("00:00:00:00");
    m_sequenceTimeLabel->setObjectName("timecodeLabel");
    m_sequenceTimeLabel->setMinimumWidth(86);

    connect(m_playButton, &QPushButton::clicked, this, &MainWindow::playPause);
    connect(stopSource, &QPushButton::clicked, this, &MainWindow::stopPlayback);
    connect(m_seekSlider, &QSlider::sliderMoved, this,
        [this](int value) { m_player->setPosition(value); });
    connect(m_sequenceButton, &QPushButton::clicked,
            this, &MainWindow::toggleSequencePlayback);
    connect(stopSequence, &QPushButton::clicked, this,
            [this]() { stopSequencePlayback(true); });

    transport->addWidget(m_playButton);
    transport->addWidget(stopSource);
    transport->addWidget(m_seekSlider, 1);
    transport->addWidget(m_timeLabel);
    layout->addLayout(transport);
    auto *markRow = new QVBoxLayout();
    auto *markButtons = new QHBoxLayout();
    markButtons->setSpacing(4);
    const auto addMarkButton = [this, markButtons](const QString &text, const QString &key,
                                               const QString &tip, auto handler) {
        auto *action = new QAction(text, this);
        action->setShortcut(QKeySequence(key));
        action->setToolTip(QString("%1 (%2)").arg(tip, key));
        connect(action, &QAction::triggered, this, handler);
        addAction(action);
        auto *button = new QToolButton();
        button->setObjectName("sourceMarkButton");
        button->setDefaultAction(action);
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        button->setAutoRaise(true);
        button->setMinimumWidth(0);
        button->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
        markButtons->addWidget(button);
    };
    const auto mark = [this](bool isIn) {
        if (m_player->source().isEmpty() || m_player->duration() <= 0) {
            statusBar()->showMessage("Load a video or audio source before marking", 3000);
            return;
        }
        const QString sourcePath = m_player->source().toLocalFile();
        if (sourcePath.isEmpty()) {
            statusBar()->showMessage("Load a local media source before marking", 3000);
            return;
        }
        // In/out marks belong to one source clip only. Never combine marks
        // from two different files that happen to be open in the Source Monitor.
        if (m_sourceRangePath != sourcePath) {
            m_sourceRange = SourceRange{};
            m_sourceRangePath = sourcePath;
        }
        if (isIn) m_sourceRange.markIn(m_player->position());
        else m_sourceRange.markOut(m_player->position());
        updateSourceRangeLabel();
    };
    addMarkButton("IN", "I", "Start of the part to use", [mark]() { mark(true); });
    addMarkButton("OUT", "O", "End of the part to use", [mark]() { mark(false); });
    addMarkButton("CLR", "Ctrl+Shift+X", "Remove the in and out marks", [this]() {
        m_sourceRange = SourceRange{};
        m_sourceRangePath.clear();
        updateSourceRangeLabel();
    });
    addMarkButton("ADD", ",", "Append the source to the timeline", [this]() {
        const QString path = m_player->source().toLocalFile();
        if (path.isEmpty()) {
            statusBar()->showMessage("Load a media source first", 3000);
            return;
        }
        if (m_sourceRange.isMarked() && m_sourceRangePath == path
            && m_player->source() == QUrl::fromLocalFile(path)
            && m_sourceRange.lengthMs(m_player->duration()) <= 0) {
            statusBar()->showMessage(
                "The marked source range is empty. Set a valid IN and OUT range before adding it.",
                4000);
            return;
        }
        if (m_sequencePlaying) stopSequencePlayback(false);
        addSourceToTimeline(path);
        m_projectDirty = true;
    });
    m_sourceRangeLabel = new QLabel();
    m_sourceRangeLabel->setObjectName("timecodeLabel");
    markButtons->addStretch(1);
    markButtons->addWidget(m_sourceRangeLabel);
    markRow->addLayout(markButtons);
    updateSourceRangeLabel();
    layout->addLayout(markRow);
    auto *sequenceTransport = new QHBoxLayout();
    auto *sequenceLabel = new QLabel("SEQUENCE");
    sequenceLabel->setObjectName("sectionTitle");
    sequenceLabel->setText("SEQ");
    sequenceTransport->addWidget(sequenceLabel);
    sequenceTransport->addWidget(m_sequenceButton);
    sequenceTransport->addWidget(stopSequence);
    sequenceTransport->addStretch();
    sequenceTransport->addWidget(m_sequenceTimeLabel);
    layout->addLayout(sequenceTransport);

    auto *breadcrumbBar = new QHBoxLayout();
    m_sequenceBreadcrumbLabel = new QLabel("ROOT SEQUENCE");
    m_sequenceBreadcrumbLabel->setObjectName("mutedLabel");
    m_sequenceBreadcrumbLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_backToParentButton = new QPushButton("← Parent");
    m_backToParentButton->setToolTip("Return to the sequence that contains this Nest (Shift+Enter)");
    m_backToParentButton->setEnabled(false);
    connect(m_backToParentButton, &QPushButton::clicked, this, [this]() {
        if (!returnToParentSequence())
            statusBar()->showMessage("You are already in the root sequence", 3000);
    });
    breadcrumbBar->addWidget(new QLabel("EDITING:"));
    m_backToRootButton = new QPushButton("↥ Root");
    m_backToRootButton->setToolTip("Return to the root timeline, preserving every nested edit");
    m_backToRootButton->setEnabled(false);
    connect(m_backToRootButton, &QPushButton::clicked, this, [this]() {
        while (!m_nestedEditStack.isEmpty()) {
            if (!returnToParentSequence()) {
                statusBar()->showMessage("Could not return to the root sequence; nested edits remain open", 5000);
                return;
            }
        }
        statusBar()->showMessage("Returned to root sequence", 3500);
    });
    breadcrumbBar->addWidget(m_sequenceBreadcrumbLabel, 1);
    breadcrumbBar->addWidget(m_backToParentButton);
    breadcrumbBar->addWidget(m_backToRootButton);
    layout->addLayout(breadcrumbBar);

    // Host the Program Monitor in a real dock so it can be moved, tabified,
    // resized, or floated independently from the rest of the workspace.
    auto *programMonitorDock = new QDockWidget("Program Monitor", this);
    programMonitorDock->setObjectName("programMonitorDock");
    programMonitorDock->setWidget(central);
    programMonitorDock->setAllowedAreas(Qt::AllDockWidgetAreas);
    programMonitorDock->setFeatures(QDockWidget::DockWidgetMovable
                                    | QDockWidget::DockWidgetFloatable
                                    | QDockWidget::DockWidgetClosable);
    // Keep the Program Monitor in the main left/center editing region.
    // The top dock area competes with the application toolbar on compact displays.
    addDockWidget(Qt::LeftDockWidgetArea, programMonitorDock);

    // QMainWindow needs a central widget to arrange dock areas reliably.
    // Keep it intentionally empty and collapsible: the editor itself lives in
    // the dock panels, so a placeholder must not compete with them on small screens.
    setDockNestingEnabled(true);
    auto *workspaceHost = new QWidget(this);
    workspaceHost->setObjectName("editorWorkspaceHost");
    // The central host is deliberately collapsible: the editor surfaces are
    // dock widgets, so a fixed-width placeholder steals space from the monitor.
    workspaceHost->setMinimumSize(0, 0);
    workspaceHost->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    setCentralWidget(workspaceHost);

    auto *mediaDock = new QDockWidget("Media", this);
    mediaDock->setObjectName("mediaDock");
    mediaDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    mediaDock->setMinimumWidth(260);
    auto *mediaPanel = new QWidget(mediaDock);
    auto *mediaLayout = new QVBoxLayout(mediaPanel);
    mediaLayout->setContentsMargins(8, 8, 8, 8);
    mediaLayout->setSpacing(10);
    auto *buttons = new QHBoxLayout();
    auto *importButton = new QPushButton("Import");
    importButton->setObjectName("mediaImportButton");
    auto *addButton = new QPushButton("Add");
    addButton->setObjectName("mediaAddButton");
    addButton->setToolTip("Add the selected media item to the timeline");
    connect(importButton, &QPushButton::clicked, this, &MainWindow::importMedia);
    connect(addButton, &QPushButton::clicked, this, &MainWindow::addSelectedMediaToTimeline);
    buttons->addWidget(importButton);
    buttons->addWidget(addButton);
    mediaLayout->addLayout(buttons);

    auto *mediaSearch = new QLineEdit(mediaPanel);
    mediaSearch->setObjectName("mediaSearch");
    mediaSearch->setPlaceholderText("Search media by name, format, or path...");
    mediaSearch->setClearButtonEnabled(true);
    mediaSearch->setToolTip("Filter the Media panel without removing items from the project.");
    mediaLayout->addWidget(mediaSearch);

    auto *mediaControls = new QVBoxLayout();
    auto *typeFilter = new QComboBox(mediaPanel);
    typeFilter->setObjectName("mediaTypeFilter");
    typeFilter->addItems({"All media", "Video", "Audio", "Images", "Favorites", "Color labeled", "Missing media"});
    typeFilter->setToolTip("Filter by media type, favorites, color labels, or missing source files.");
    auto *sortOrder = new QComboBox(mediaPanel);
    sortOrder->setObjectName("mediaSortOrder");
    sortOrder->addItems({"Name (A–Z)", "Type", "Date modified (newest)"});
    sortOrder->setToolTip("Sort the Media Library.");
    mediaControls->addWidget(typeFilter);
    mediaControls->addWidget(sortOrder);
    auto *importFolderButton = new QPushButton("Add Folder…", mediaPanel);
    importFolderButton->setObjectName("mediaFolderButton");
    importFolderButton->setToolTip("Recursively import supported media from a folder");
    mediaControls->addWidget(importFolderButton);
    connect(importFolderButton, &QPushButton::clicked, this, [this]() {
        const QString folder = QFileDialog::getExistingDirectory(this, "Import Media Folder");
        if (folder.isEmpty()) return;
        const QStringList filters = {
            "*.mp4", "*.mov", "*.mkv", "*.avi", "*.webm", "*.m4v", "*.wmv",
            "*.mp3", "*.wav", "*.aac", "*.flac", "*.ogg", "*.m4a", "*.wma",
            "*.png", "*.jpg", "*.jpeg", "*.tif", "*.tiff", "*.bmp", "*.gif", "*.webp"
        };
        QDirIterator iterator(folder, filters, QDir::Files, QDirIterator::Subdirectories);
        int imported = 0;
        while (iterator.hasNext()) {
            const QString mediaPath = iterator.next();
            if (m_mediaPaths.contains(mediaPath)) continue;
            addMediaPath(mediaPath);
            ++imported;
        }
        statusBar()->showMessage(
            QString("Imported %1 new media item(s) from folder").arg(imported), 5000);
    });
    mediaLayout->addLayout(mediaControls);

    m_mediaList = new MediaLibraryTreeWidget(mediaPanel);
    m_mediaList->setImportHandler([this](const QStringList &paths) {
        int imported = 0;
        for (const QString &path : paths) {
            const int before = m_mediaPaths.size();
            addMediaPath(path);
            if (m_mediaPaths.size() > before) ++imported;
        }
        if (imported > 0)
            statusBar()->showMessage(
                uiText("Imported %1 media item(s) by drag and drop").arg(imported), 5000);
    });
    m_mediaList->setObjectName("mediaLibraryTree");
    m_mediaList->setHeaderLabels({"Name", "Format", "Modified"});
    m_mediaList->setRootIsDecorated(false);
    m_mediaList->setIconSize(QSize(48, 27));
    // Video thumbnails arrive later; match them to their items by path.
    connect(&ThumbnailCache::instance(), &ThumbnailCache::ready, this, [this](const QString &path) {
        for (QTreeWidgetItemIterator it(m_mediaList); *it; ++it) {
            if ((*it)->data(0, Qt::UserRole).toString() == path)
                (*it)->setIcon(0, QIcon(ThumbnailCache::instance().thumbnail(path)));
        }
    });
    m_mediaList->setAlternatingRowColors(true);
    m_mediaList->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_mediaList->setColumnWidth(0, 150);
    m_mediaList->setColumnWidth(1, 72);
    m_mediaList->setColumnHidden(2, true);
    m_mediaList->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_mediaList->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_mediaList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_mediaList->setSortingEnabled(true);
    m_mediaList->setDragEnabled(true);
    m_mediaList->setDragDropMode(QAbstractItemView::DragDrop);
    m_mediaList->setDefaultDropAction(Qt::CopyAction);
    m_mediaList->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_mediaList, &QTreeWidget::customContextMenuRequested, this,
        [this](const QPoint &position) {
            QTreeWidgetItem *item = m_mediaList->itemAt(position);
            if (!item) return;
            if (item->parent()) {
                if (!item->isSelected()) {
                    m_mediaList->clearSelection();
                    item->setSelected(true);
                }
                QList<QTreeWidgetItem *> selectedMedia;
                for (QTreeWidgetItem *selected : m_mediaList->selectedItems())
                    if (selected->parent()) selectedMedia.append(selected);
                if (selectedMedia.isEmpty()) selectedMedia.append(item);
                QMenu mediaMenu(this);
                QAction *favoriteAction = mediaMenu.addAction("Add to Favorites");
                QAction *unfavoriteAction = mediaMenu.addAction("Remove from Favorites");
                QMenu *labelMenu = mediaMenu.addMenu("Set Color Label");
                const QList<QPair<QString, QColor>> labels = {
                    {"None", QColor()}, {"Red", QColor("#d9534f")},
                    {"Orange", QColor("#e69a36")}, {"Yellow", QColor("#d8c64a")},
                    {"Green", QColor("#45a36b")}, {"Blue", QColor("#428bd1")},
                    {"Purple", QColor("#8b65c9")}
                };
                QList<QAction *> labelActions;
                for (const auto &label : labels) {
                    QAction *action = labelMenu->addAction(label.first);
                    action->setData(label.first);
                    labelActions.append(action);
                }
                QAction *addToTimelineAction = mediaMenu.addAction("Add to Timeline");
                addToTimelineAction->setEnabled(std::any_of(selectedMedia.cbegin(), selectedMedia.cend(),
                    [](QTreeWidgetItem *media) {
                        return QFileInfo::exists(media->data(0, Qt::UserRole).toString());
                    }));
                mediaMenu.addSeparator();
                QAction *openFolderAction = mediaMenu.addAction("Open Containing Folder");
                QAction *copyPathAction = mediaMenu.addAction("Copy File Path");
                QAction *propertiesAction = mediaMenu.addAction("Media Properties…");
                const QString contextMediaPath = item->data(0, Qt::UserRole).toString();
                const QFileInfo contextMediaInfo(contextMediaPath);
                openFolderAction->setEnabled(contextMediaInfo.exists());
                QAction *chosenMedia = mediaMenu.exec(m_mediaList->viewport()->mapToGlobal(position));
                if (chosenMedia == addToTimelineAction) {
                    addSelectedMediaToTimeline();
                } else if (chosenMedia == openFolderAction) {
                    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(contextMediaInfo.absolutePath())))
                        statusBar()->showMessage("Could not open the media folder", 5000);
                } else if (chosenMedia == copyPathAction) {
                    QApplication::clipboard()->setText(contextMediaPath);
                    statusBar()->showMessage("Media file path copied", 3000);
                } else if (chosenMedia == propertiesAction) {
                    const QString mediaPath = item->data(0, Qt::UserRole).toString();
                    const QFileInfo info(mediaPath);
                    const QString sizeText = info.exists()
                        ? QString("%1 bytes").arg(info.size()) : QStringLiteral("Unavailable");
                    const QString modifiedText = info.exists()
                        ? info.lastModified().toString(Qt::ISODate) : QStringLiteral("Unavailable");
                    const QString favoriteText = item->data(0, Qt::UserRole + 2).toBool()
                        ? QStringLiteral("Yes") : QStringLiteral("No");
                    const QString labelText = item->data(0, Qt::UserRole + 4).toString().isEmpty()
                        ? QStringLiteral("None") : item->data(0, Qt::UserRole + 4).toString();
                    QMessageBox::information(this, "Media Properties",
                        QString("Name: %1\\nFormat: %2\\nLocation: %3\\nFile size: %4\\n"
                                "Modified: %5\\nAvailable: %6\\nFavorite: %7\\nColor label: %8")
                            .arg(info.fileName(), info.suffix().toUpper(), mediaPath, sizeText,
                                 modifiedText, info.exists() ? QStringLiteral("Yes") : QStringLiteral("No"),
                                 favoriteText, labelText));
                } else if (chosenMedia == favoriteAction || chosenMedia == unfavoriteAction) {
                    const bool favorite = chosenMedia == favoriteAction;
                    for (QTreeWidgetItem *selected : selectedMedia) {
                        selected->setData(0, Qt::UserRole + 2, favorite);
                        const QString baseName = selected->data(0, Qt::UserRole + 3).toString();
                        if (!baseName.isEmpty())
                            selected->setText(0, (favorite ? "★ " : "") + baseName);
                    }
                    m_projectDirty = true;
                } else if (labelActions.contains(chosenMedia)) {
                    const int labelIndex = labelActions.indexOf(chosenMedia);
                    const QString label = chosenMedia->data().toString();
                    const QColor color = labels.at(labelIndex).second;
                    for (QTreeWidgetItem *selected : selectedMedia) {
                        selected->setData(0, Qt::UserRole + 4, label);
                        for (int column = 0; column < selected->columnCount(); ++column)
                            selected->setBackground(column, color.isValid() ? QBrush(color) : QBrush());
                    }
                    m_projectDirty = true;
                }
                return;
            }
            QTreeWidgetItem *folder = item;
            if (folder->data(0, Qt::UserRole + 1).toString().isEmpty()) return;
            QMenu menu(this);
            QAction *renameAction = menu.addAction("Rename Folder Display Name…");
            QAction *removeAction = menu.addAction("Remove Folder from Library");
            QAction *chosen = menu.exec(m_mediaList->viewport()->mapToGlobal(position));
            if (chosen == renameAction) {
                bool accepted = false;
                const QString name = QInputDialog::getText(this, "Rename Folder",
                    "Display name:", QLineEdit::Normal, folder->text(0), &accepted).trimmed();
                if (accepted && !name.isEmpty()) folder->setText(0, name);
            } else if (chosen == removeAction) {
                const auto answer = QMessageBox::question(this, "Remove Folder",
                    "Remove all media from this folder from the project library?\n"
                    "Files on disk will not be deleted.",
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                if (answer != QMessageBox::Yes) return;
                for (int child = folder->childCount() - 1; child >= 0; --child)
                    m_mediaPaths.removeAll(folder->child(child)->data(0, Qt::UserRole).toString());
                delete folder;
                m_projectDirty = true;
                statusBar()->showMessage("Folder removed from the Media Library; source files were kept", 5000);
            }
        });
    auto refreshMediaView = [this, mediaSearch, typeFilter, sortOrder]() {
        const QString query = mediaSearch->text().trimmed();
        const int type = typeFilter->currentIndex();
        const int sort = sortOrder->currentIndex();
        std::function<void(QTreeWidgetItem *)> filterFolder = [&](QTreeWidgetItem *folder) {
            bool anyVisible = false;
            for (int child = 0; child < folder->childCount(); ++child) {
                QTreeWidgetItem *media = folder->child(child);
                const QString path = media->data(0, Qt::UserRole).toString();
                const QFileInfo fileInfo(path);
                const bool missing = !fileInfo.exists();
                const QString baseName = media->data(0, Qt::UserRole + 3).toString();
                const bool favorite = media->data(0, Qt::UserRole + 2).toBool();
                media->setText(0, (favorite ? QStringLiteral("★ ") : QString())
                    + baseName + (missing ? QStringLiteral(" (missing)") : QString()));
                media->setText(2, missing ? QStringLiteral("Missing")
                    : fileInfo.lastModified().toString("yyyy-MM-dd HH:mm"));
                media->setToolTip(0, missing ? QStringLiteral("Source file is missing: ") + path : path);
                const QString searchableText = media->text(0) + " " + media->text(1) + " " + path;
                const QString suffix = fileInfo.suffix().toLower();
                const bool video = QStringList{"mp4", "mov", "mkv", "avi", "webm", "m4v", "wmv"}.contains(suffix);
                const bool audio = QStringList{"mp3", "wav", "aac", "flac", "ogg", "m4a", "wma"}.contains(suffix);
                const bool image = QStringList{"png", "jpg", "jpeg", "bmp", "gif", "webp", "tif", "tiff"}.contains(suffix);
                const bool colorLabeled = !media->data(0, Qt::UserRole + 4).toString().isEmpty();
                const bool typeMatches = type == 0 || (type == 1 && video)
                    || (type == 2 && audio) || (type == 3 && image)
                    || (type == 4 && favorite) || (type == 5 && colorLabeled)
                    || (type == 6 && missing);
                const bool queryMatches = query.isEmpty()
                    || searchableText.contains(query, Qt::CaseInsensitive);
                media->setHidden(!typeMatches || !queryMatches);
                anyVisible = anyVisible || !media->isHidden();
            }
            folder->setHidden(!anyVisible);
        };
        for (int row = 0; row < m_mediaList->topLevelItemCount(); ++row)
            filterFolder(m_mediaList->topLevelItem(row));
        const int column = sort == 1 ? 1 : (sort == 2 ? 2 : 0);
        m_mediaList->sortItems(column, sort == 2 ? Qt::DescendingOrder : Qt::AscendingOrder);
    };
    connect(mediaSearch, &QLineEdit::textChanged, this, [refreshMediaView](const QString &) {
        refreshMediaView();
    });
    connect(typeFilter, qOverload<int>(&QComboBox::currentIndexChanged), this,
        [refreshMediaView](int) { refreshMediaView(); });
    connect(sortOrder, qOverload<int>(&QComboBox::currentIndexChanged), this,
        [refreshMediaView](int) { refreshMediaView(); });
    connect(m_mediaList, &QTreeWidget::itemClicked, this,
        [this](QTreeWidgetItem *item, int) {
            if (!item || !item->parent()) return;
            const QString path = item->data(0, Qt::UserRole).toString();
            if (QFileInfo::exists(path)) {
                loadPreview(path);
                statusBar()->showMessage(QString("Previewing %1").arg(QFileInfo(path).fileName()), 3000);
            } else {
                statusBar()->showMessage("This media file is missing. Relink it before previewing.", 5000);
            }
        });
    connect(m_mediaList, &QTreeWidget::itemDoubleClicked, this,
        [this](QTreeWidgetItem *item, int) {
            if (!item || !item->parent()) return;
            addSelectedMediaToTimeline();
        });
    mediaLayout->addWidget(m_mediaList, 1);
    mediaPanel->setMinimumWidth(0);
    mediaPanel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    mediaDock->setWidget(mediaPanel);
    addDockWidget(Qt::LeftDockWidgetArea, mediaDock);

    auto *inspectorDock = new QDockWidget("Inspector", this);
    inspectorDock->setObjectName("inspectorDock");
    auto *inspector = new QWidget(inspectorDock);
    auto *inspectorLayout = new QVBoxLayout(inspector);
    inspectorLayout->setContentsMargins(12, 12, 12, 12);
    inspectorLayout->setSpacing(10);
    auto *inspectorHeading = new QLabel("SOURCE INFORMATION");
    inspectorHeading->setObjectName("sectionTitle");
    m_inspectorLabel = new QLabel("Select a media item to load it in the source monitor.");
    m_inspectorLabel->setObjectName("mutedLabel");
    m_inspectorLabel->setWordWrap(true);
    m_inspectorLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    inspectorLayout->addWidget(inspectorHeading);
    inspectorLayout->addWidget(m_inspectorLabel);

    auto *colorHeading = new QLabel("COLOR CORRECTION");
    colorHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(colorHeading);
    auto *brightnessSlider = new QSlider(Qt::Horizontal);
    brightnessSlider->setObjectName("colorBrightnessSlider");
    auto *contrastSlider = new QSlider(Qt::Horizontal);
    contrastSlider->setObjectName("colorContrastSlider");
    auto *saturationSlider = new QSlider(Qt::Horizontal);
    saturationSlider->setObjectName("colorSaturationSlider");
    auto addMonitorSlider = [this, inspectorLayout, brightnessSlider, contrastSlider, saturationSlider](const QString &name,
            QSlider *slider, int minimum, int maximum, int initial) {
        auto *label = new QLabel(QString("%1: %2").arg(name).arg(initial));
        label->setObjectName("mutedLabel");
        slider->setObjectName("colorCorrectionSlider");
        slider->setToolTip(QString("Adjust %1 for the program monitor (%2 to %3).").arg(name).arg(minimum).arg(maximum));
        slider->setRange(minimum, maximum);
        slider->setValue(initial);
        connect(slider, &QSlider::valueChanged, this,
            [this, label, name, brightnessSlider, contrastSlider, saturationSlider](int value) {
                label->setText(QString("%1: %2").arg(name).arg(value));
                m_monitor->setColorCorrection(brightnessSlider->value(),
                    contrastSlider->value(), saturationSlider->value());
            });
        inspectorLayout->addWidget(label);
        inspectorLayout->addWidget(slider);
    };
    addMonitorSlider("Brightness", brightnessSlider, -100, 100, 0);
    addMonitorSlider("Contrast", contrastSlider, -100, 100, 0);
    addMonitorSlider("Saturation", saturationSlider, 0, 200, 100);
    auto *wheelsHeading = new QLabel("COLOR WHEELS — WARM / COOL");
    wheelsHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(wheelsHeading);
    auto *shadowWheel = new QSlider(Qt::Horizontal);
    shadowWheel->setObjectName("colorShadowsSlider");
    auto *midtoneWheel = new QSlider(Qt::Horizontal);
    midtoneWheel->setObjectName("colorMidtonesSlider");
    auto *highlightWheel = new QSlider(Qt::Horizontal);
    highlightWheel->setObjectName("colorHighlightsSlider");
    auto addWheelSlider = [this, inspectorLayout, shadowWheel, midtoneWheel, highlightWheel](
            const QString &name, QSlider *slider) {
        auto *label = new QLabel(name + ": 0");
        label->setObjectName("mutedLabel");
        slider->setObjectName("colorWheelSlider");
        slider->setToolTip(QString("Warm or cool the %1 tonal range.").arg(name.toLower()));
        slider->setRange(-100, 100);
        slider->setValue(0);
        connect(slider, &QSlider::valueChanged, this,
            [this, label, name, shadowWheel, midtoneWheel, highlightWheel](int value) {
                label->setText(QString("%1: %2").arg(name).arg(value));
                m_monitor->setColorWheels(shadowWheel->value(),
                    midtoneWheel->value(), highlightWheel->value());
            });
        inspectorLayout->addWidget(label);
        inspectorLayout->addWidget(slider);
    };
    addWheelSlider("Shadows", shadowWheel);
    addWheelSlider("Midtones", midtoneWheel);
    addWheelSlider("Highlights", highlightWheel);

    auto *curvesHeading = new QLabel("RGB TONE CURVES");
    curvesHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(curvesHeading);
    auto *redCurve = new QSlider(Qt::Horizontal);
    redCurve->setObjectName("colorRedCurveSlider");
    auto *greenCurve = new QSlider(Qt::Horizontal);
    greenCurve->setObjectName("colorGreenCurveSlider");
    auto *blueCurve = new QSlider(Qt::Horizontal);
    blueCurve->setObjectName("colorBlueCurveSlider");
    m_clipColorSliders = {{brightnessSlider, contrastSlider, saturationSlider,
        shadowWheel, midtoneWheel, highlightWheel, redCurve, greenCurve, blueCurve}};
    for (QSlider *slider : m_clipColorSliders) {
        connect(slider, &QSlider::valueChanged, this, [this](int) {
            if (m_selectedTimelineClipId < 0) return;
            m_timeline->setClipColorSettings(m_selectedTimelineClipId,
                m_clipColorSliders[0]->value(), m_clipColorSliders[1]->value(),
                m_clipColorSliders[2]->value(), m_clipColorSliders[3]->value(),
                m_clipColorSliders[4]->value(), m_clipColorSliders[5]->value(),
                m_clipColorSliders[6]->value(), m_clipColorSliders[7]->value(),
                m_clipColorSliders[8]->value());
            TimelineWidget::ClipInfo clip;
            if (m_timeline->selectedClipInfo(&clip) && clip.track < 3) {
                m_monitor->setTrackColorGrade(clip.track,
                    m_clipColorSliders[0]->value(), m_clipColorSliders[1]->value(),
                    m_clipColorSliders[2]->value(), m_clipColorSliders[3]->value(),
                    m_clipColorSliders[4]->value(), m_clipColorSliders[5]->value(),
                    m_clipColorSliders[6]->value(), m_clipColorSliders[7]->value(),
                    m_clipColorSliders[8]->value());
            }
        });
    }
    auto addCurveSlider = [this, inspectorLayout, redCurve, greenCurve, blueCurve](
            const QString &name, QSlider *slider) {
        auto *label = new QLabel(name + " curve: 0");
        label->setObjectName("mutedLabel");
        slider->setObjectName("rgbCurveSlider");
        slider->setToolTip(QString("Adjust the %1 channel tone curve.").arg(name));
        slider->setRange(-100, 100);
        slider->setValue(0);
        connect(slider, &QSlider::valueChanged, this,
            [this, label, name, redCurve, greenCurve, blueCurve](int value) {
                label->setText(QString("%1 curve: %2").arg(name).arg(value));
                m_monitor->setRgbCurves(redCurve->value(),
                    greenCurve->value(), blueCurve->value());
            });
        inspectorLayout->addWidget(label);
        inspectorLayout->addWidget(slider);
    };
    addCurveSlider("Red", redCurve);
    addCurveSlider("Green", greenCurve);
    addCurveSlider("Blue", blueCurve);

    auto *lookHeading = new QLabel("CREATIVE LOOK PRESETS");
    lookHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(lookHeading);
    auto *lookPresetCombo = new QComboBox();
    lookPresetCombo->setObjectName("colorLookPreset");
    lookPresetCombo->setObjectName("creativeLookPreset");
    lookPresetCombo->addItems({"Custom", "Warm Cinematic", "Cool Cinematic",
                               "High Contrast", "Monochrome"});
    lookPresetCombo->setToolTip("Apply a starting color look. Fine-tune any control afterwards.");
    connect(lookPresetCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
        [brightnessSlider, contrastSlider, saturationSlider, shadowWheel, midtoneWheel,
         highlightWheel, redCurve, greenCurve, blueCurve](int preset) {
            switch (preset) {
            case 1: // Warm cinematic
                brightnessSlider->setValue(2); contrastSlider->setValue(18);
                saturationSlider->setValue(112); shadowWheel->setValue(-8);
                midtoneWheel->setValue(12); highlightWheel->setValue(20);
                redCurve->setValue(10); greenCurve->setValue(0); blueCurve->setValue(-8);
                break;
            case 2: // Cool cinematic
                brightnessSlider->setValue(0); contrastSlider->setValue(20);
                saturationSlider->setValue(108); shadowWheel->setValue(-12);
                midtoneWheel->setValue(-5); highlightWheel->setValue(-18);
                redCurve->setValue(-8); greenCurve->setValue(0); blueCurve->setValue(12);
                break;
            case 3: // High contrast
                brightnessSlider->setValue(-2); contrastSlider->setValue(38);
                saturationSlider->setValue(112); shadowWheel->setValue(0);
                midtoneWheel->setValue(0); highlightWheel->setValue(0);
                redCurve->setValue(8); greenCurve->setValue(0); blueCurve->setValue(4);
                break;
            case 4: // Monochrome
                brightnessSlider->setValue(0); contrastSlider->setValue(22);
                saturationSlider->setValue(0); shadowWheel->setValue(0);
                midtoneWheel->setValue(0); highlightWheel->setValue(0);
                redCurve->setValue(0); greenCurve->setValue(0); blueCurve->setValue(0);
                break;
            default:
                return;
            }
        });
    inspectorLayout->addWidget(lookPresetCombo);

    auto *colorDock = new QDockWidget("Color", this);
    colorDock->setObjectName("colorDock");
    colorDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea
                               | Qt::BottomDockWidgetArea);
    colorDock->setMinimumWidth(220);
    auto *colorPanel = new QWidget(colorDock);
    auto *colorLayout = new QVBoxLayout(colorPanel);
    colorLayout->setContentsMargins(12, 12, 12, 12);
    colorLayout->setSpacing(10);
    const int colorStart = inspectorLayout->indexOf(colorHeading);
    const int colorEnd = inspectorLayout->indexOf(lookPresetCombo);
    if (colorStart >= 0 && colorEnd >= colorStart) {
        const int colorItemCount = colorEnd - colorStart + 1;
        for (int item = 0; item < colorItemCount; ++item) {
            QLayoutItem *layoutItem = inspectorLayout->takeAt(colorStart);
            if (!layoutItem) continue;
            if (QWidget *widget = layoutItem->widget()) {
                colorLayout->addWidget(widget);
                delete layoutItem;
            } else {
                colorLayout->addItem(layoutItem);
            }
        }
    }
    colorLayout->addStretch(1);
    colorDock->setWidget(colorPanel);
    addDockWidget(Qt::RightDockWidgetArea, colorDock);

    auto *effectsHeading = new QLabel("EFFECTS BROWSER");
    effectsHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(effectsHeading);
    auto *effectSearch = new QLineEdit();
    effectSearch->setObjectName("effectsSearchField");
    effectSearch->setPlaceholderText("Search effects...");
    effectSearch->setClearButtonEnabled(true);
    inspectorLayout->addWidget(effectSearch);
    auto *effectBrowser = new QListWidget();
    effectBrowser->setObjectName("effectsBrowser");
    effectBrowser->setMaximumHeight(150);
    effectBrowser->setSelectionMode(QAbstractItemView::SingleSelection);
    for (const QString &entry : QStringList{
            "BLUR  -  Soft focus", "SHARPEN  -  Detail enhancement",
            "VIGNETTE  -  Darken image edges"})
        effectBrowser->addItem(entry);
    inspectorLayout->addWidget(effectBrowser);

    auto *appliedEffectsHeading = new QLabel("APPLIED TO SELECTED CLIP");
    appliedEffectsHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(appliedEffectsHeading);
    m_appliedEffectsList = new QListWidget();
    m_appliedEffectsList->setObjectName("effectsAppliedList");
    m_appliedEffectsList->setMaximumHeight(120);
    m_appliedEffectsList->setToolTip("Toggle an effect on or off for the selected clip.");
    for (const QString &effectName : {QStringLiteral("Blur"),
                                      QStringLiteral("Sharpen"),
                                      QStringLiteral("Vignette")}) {
        auto *effectItem = new QListWidgetItem(effectName, m_appliedEffectsList);
        effectItem->setData(Qt::UserRole, effectName);
        effectItem->setFlags(effectItem->flags() | Qt::ItemIsUserCheckable);
        effectItem->setCheckState(Qt::Unchecked);
    }
    inspectorLayout->addWidget(m_appliedEffectsList);

    auto *addEffectButton = new QPushButton("Add Effect to Selected Clip");
    addEffectButton->setObjectName("inspectorPrimaryButton");
    inspectorLayout->addWidget(addEffectButton);
    connect(effectSearch, &QLineEdit::textChanged, this,
        [effectBrowser](const QString &query) {
            for (int i = 0; i < effectBrowser->count(); ++i)
                effectBrowser->item(i)->setHidden(
                    !effectBrowser->item(i)->text().contains(query, Qt::CaseInsensitive));
        });
    auto *blurSlider = new QSlider(Qt::Horizontal);
    blurSlider->setObjectName("effectBlurSlider");
    auto *sharpenSlider = new QSlider(Qt::Horizontal);
    sharpenSlider->setObjectName("effectSharpenSlider");
    auto *vignetteSlider = new QSlider(Qt::Horizontal);
    vignetteSlider->setObjectName("effectVignetteSlider");
    m_imageEffectSliders = {{blurSlider, sharpenSlider, vignetteSlider}};
    auto addImageEffectSlider = [this, inspectorLayout, blurSlider, sharpenSlider, vignetteSlider](
            const QString &name, QSlider *slider) {
        auto *label = new QLabel(name + ": 0%");
        label->setObjectName("mutedLabel");
        slider->setObjectName("colorCorrectionSlider");
        slider->setRange(0, 100);
        slider->setValue(0);
        slider->setToolTip(name + " strength (0–100%). Applied to the selected clip and program preview.");
        connect(slider, &QSlider::valueChanged, this,
            [this, label, name, blurSlider, sharpenSlider, vignetteSlider](int value) {
                label->setText(QString("%1: %2%").arg(name).arg(value));
                if (m_appliedEffectsList) {
                    const QSignalBlocker listBlocker(m_appliedEffectsList);
                    for (int i = 0; i < m_appliedEffectsList->count(); ++i) {
                        QListWidgetItem *item = m_appliedEffectsList->item(i);
                        if (item->data(Qt::UserRole).toString() == name)
                            item->setCheckState(value > 0 ? Qt::Checked : Qt::Unchecked);
                    }
                }
                if (m_timeline->selectedClipId() >= 0) {
                    TimelineWidget::ClipInfo clip;
                    if (m_timeline->selectedClipInfo(&clip) && clip.track < 3) {
                        m_timeline->setClipImageEffects(m_timeline->selectedClipId(),
                            blurSlider->value(), sharpenSlider->value(), vignetteSlider->value());
                        m_monitor->setTrackImageEffects(clip.track, blurSlider->value(),
                            sharpenSlider->value(), vignetteSlider->value());
                    }
                }
            });
        inspectorLayout->addWidget(label);
        inspectorLayout->addWidget(slider);
    };
    addImageEffectSlider("Blur", blurSlider);
    addImageEffectSlider("Sharpen", sharpenSlider);
    addImageEffectSlider("Vignette", vignetteSlider);

    // Give the effect browser and its live controls a dedicated dock. Moving
    // the existing widgets preserves their signal connections and clip state.
    auto *effectsDock = new QDockWidget("Effects", this);
    effectsDock->setObjectName("effectsDock");
    effectsDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea
                                 | Qt::BottomDockWidgetArea);
    effectsDock->setMinimumWidth(220);
    auto *effectsPanel = new QWidget(effectsDock);
    auto *effectsLayout = new QVBoxLayout(effectsPanel);
    effectsLayout->setContentsMargins(12, 12, 12, 12);
    effectsLayout->setSpacing(10);
    const int effectsStart = inspectorLayout->indexOf(effectsHeading);
    const int effectsEnd = inspectorLayout->indexOf(vignetteSlider);
    if (effectsStart >= 0 && effectsEnd >= effectsStart) {
        const int effectsItemCount = effectsEnd - effectsStart + 1;
        for (int item = 0; item < effectsItemCount; ++item) {
            QLayoutItem *layoutItem = inspectorLayout->takeAt(effectsStart);
            if (!layoutItem) continue;
            if (QWidget *widget = layoutItem->widget()) {
                effectsLayout->addWidget(widget);
                delete layoutItem;
            } else {
                effectsLayout->addItem(layoutItem);
            }
        }
    }
    effectsLayout->addStretch(1);
    effectsDock->setWidget(effectsPanel);
    addDockWidget(Qt::RightDockWidgetArea, effectsDock);

    connect(m_appliedEffectsList, &QListWidget::itemChanged, this,
        [this, blurSlider, sharpenSlider, vignetteSlider](QListWidgetItem *item) {
            const bool enabled = item->checkState() == Qt::Checked;
            const QString effect = item->data(Qt::UserRole).toString();
            QSlider *target = effect == "Blur" ? blurSlider
                : effect == "Sharpen" ? sharpenSlider : vignetteSlider;
            target->setValue(enabled ? qMax(target->value(), 35) : 0);
            statusBar()->showMessage(QString("%1 %2")
                .arg(effect, enabled ? "enabled" : "disabled"), 2500);
        });

    connect(addEffectButton, &QPushButton::clicked, this,
        [this, effectBrowser, blurSlider, sharpenSlider, vignetteSlider]() {
            if (m_selectedTimelineClipId < 0) {
                statusBar()->showMessage("Select a video clip before adding an effect", 3500);
                return;
            }
            const QListWidgetItem *item = effectBrowser->currentItem();
            if (!item) {
                statusBar()->showMessage("Choose an effect in the Effects Browser first", 3000);
                return;
            }
            const QString effect = item->text();
            const QString effectName = effect.startsWith("BLUR") ? "Blur"
                : effect.startsWith("SHARPEN") ? "Sharpen" : "Vignette";
            QSlider *target = effectName == "Blur" ? blurSlider
                : effectName == "Sharpen" ? sharpenSlider : vignetteSlider;
            QListWidgetItem *appliedItem = nullptr;
            for (int i = 0; i < m_appliedEffectsList->count(); ++i) {
                if (m_appliedEffectsList->item(i)->data(Qt::UserRole).toString() == effectName) {
                    appliedItem = m_appliedEffectsList->item(i);
                    break;
                }
            }
            appliedItem->setCheckState(Qt::Checked);
            target->setValue(qMax(target->value(), 35));
            statusBar()->showMessage(effectName + " applied to selected clip", 3500);
        });
    auto *resetEffects = new QPushButton("Reset Image Effects");
    connect(resetEffects, &QPushButton::clicked, this,
        [blurSlider, sharpenSlider, vignetteSlider]() {
            blurSlider->setValue(0);
            sharpenSlider->setValue(0);
            vignetteSlider->setValue(0);
        });
    inspectorLayout->addWidget(resetEffects);

    auto *copyEffectsButton = new QPushButton("Copy Effects from Selected Clip");
    auto *pasteEffectsButton = new QPushButton("Paste Effects to Selected Clip");
    pasteEffectsButton->setEnabled(false);
    inspectorLayout->addWidget(copyEffectsButton);
    inspectorLayout->addWidget(pasteEffectsButton);

    auto *effectPresetRow = new QWidget(inspector);
    auto *effectPresetLayout = new QHBoxLayout(effectPresetRow);
    effectPresetLayout->setContentsMargins(0, 0, 0, 0);
    auto *effectPresetCombo = new QComboBox(effectPresetRow);
    effectPresetCombo->addItem("Cinematic Vignette");
    effectPresetCombo->addItem("Crisp Detail");
    effectPresetCombo->addItem("Soft Focus");
    effectPresetCombo->addItem("Subtle Enhancement");
    auto *applyEffectPresetButton = new QPushButton("Apply Effect Preset", effectPresetRow);
    effectPresetLayout->addWidget(effectPresetCombo, 1);
    effectPresetLayout->addWidget(applyEffectPresetButton);
    inspectorLayout->addWidget(effectPresetRow);

    QSettings presetSettings;
    presetSettings.beginGroup("KadrisStudio/EffectPresets");
    for (const QString &presetName : presetSettings.childKeys()) {
        effectPresetCombo->addItem(presetName, presetSettings.value(presetName).toString());
    }
    presetSettings.endGroup();

    auto *presetManagementRow = new QWidget(inspector);
    auto *presetManagementLayout = new QHBoxLayout(presetManagementRow);
    presetManagementLayout->setContentsMargins(0, 0, 0, 0);
    auto *saveEffectPresetButton = new QPushButton("Save Current as Preset", presetManagementRow);
    auto *deleteEffectPresetButton = new QPushButton("Delete Saved Preset", presetManagementRow);
    presetManagementLayout->addWidget(saveEffectPresetButton);
    presetManagementLayout->addWidget(deleteEffectPresetButton);
    inspectorLayout->addWidget(presetManagementRow);
    connect(saveEffectPresetButton, &QPushButton::clicked, this,
        [this, effectPresetCombo]() {
            TimelineWidget::ClipInfo clip;
            if (!m_timeline->selectedClipInfo(&clip) || clip.track >= 3) {
                statusBar()->showMessage("Select a video clip before saving a preset", 3500);
                return;
            }
            bool accepted = false;
            const QString name = QInputDialog::getText(this, "Save Effect Preset",
                "Preset name:", QLineEdit::Normal, QString(), &accepted).trimmed();
            if (!accepted || name.isEmpty()) return;
            QSettings settings;
            settings.beginGroup("KadrisStudio/EffectPresets");
            const QString payload = QString::fromUtf8(QJsonDocument(QJsonObject{
                {"brightness", clip.brightness}, {"contrast", clip.contrast},
                {"saturation", clip.saturation}, {"shadows", clip.shadows},
                {"midtones", clip.midtones}, {"highlights", clip.highlights},
                {"redCurve", clip.redCurve}, {"greenCurve", clip.greenCurve},
                {"blueCurve", clip.blueCurve}, {"scale", clip.scale},
                {"positionX", clip.positionX}, {"positionY", clip.positionY},
                {"opacity", clip.opacity}, {"blendMode", clip.blendMode},
                {"blur", clip.blur}, {"sharpen", clip.sharpen},
                {"vignette", clip.vignette}
            }).toJson(QJsonDocument::Compact));
            settings.setValue(name, payload);
            settings.endGroup();
            const int existing = effectPresetCombo->findText(name);
            if (existing >= 4) effectPresetCombo->removeItem(existing);
            effectPresetCombo->addItem(name, payload);
            effectPresetCombo->setCurrentIndex(effectPresetCombo->count() - 1);
            statusBar()->showMessage(QString("Saved effect preset: %1").arg(name), 3500);
        });
    connect(deleteEffectPresetButton, &QPushButton::clicked, this,
        [this, effectPresetCombo]() {
            const int index = effectPresetCombo->currentIndex();
            if (index < 4) {
                statusBar()->showMessage("Choose one of your saved presets to delete", 3000);
                return;
            }
            const QString name = effectPresetCombo->itemText(index);
            QSettings settings;
            settings.beginGroup("KadrisStudio/EffectPresets");
            settings.remove(name);
            settings.endGroup();
            effectPresetCombo->removeItem(index);
            statusBar()->showMessage(QString("Deleted effect preset: %1").arg(name), 3000);
        });
    connect(applyEffectPresetButton, &QPushButton::clicked, this,
        [this, effectPresetCombo]() {
            TimelineWidget::ClipInfo clip;
            if (!m_timeline->selectedClipInfo(&clip) || clip.track >= 3) {
                statusBar()->showMessage("Select a video clip before applying an effect preset", 3500);
                return;
            }
            int blur = 0;
            int sharpen = 0;
            int vignette = 0;
            if (effectPresetCombo->currentIndex() >= 4) {
                const QJsonObject saved = QJsonDocument::fromJson(
                    effectPresetCombo->currentData().toString().toUtf8()).object();
                blur = saved.value("blur").toInt();
                sharpen = saved.value("sharpen").toInt();
                vignette = saved.value("vignette").toInt();

                m_timeline->setClipColorSettings(clip.id,
                    saved.value("brightness").toInt(clip.brightness),
                    saved.value("contrast").toInt(clip.contrast),
                    saved.value("saturation").toInt(clip.saturation),
                    saved.value("shadows").toInt(clip.shadows),
                    saved.value("midtones").toInt(clip.midtones),
                    saved.value("highlights").toInt(clip.highlights),
                    saved.value("redCurve").toInt(clip.redCurve),
                    saved.value("greenCurve").toInt(clip.greenCurve),
                    saved.value("blueCurve").toInt(clip.blueCurve));
                m_timeline->setClipTransformSettings(clip.id,
                    saved.value("scale").toInt(clip.scale),
                    saved.value("positionX").toInt(clip.positionX),
                    saved.value("positionY").toInt(clip.positionY));
                m_timeline->setClipOpacity(clip.id, saved.value("opacity").toInt(clip.opacity));
                m_timeline->setClipBlendMode(clip.id, saved.value("blendMode").toInt(clip.blendMode));

                const int colorValues[] = {
                    saved.value("brightness").toInt(clip.brightness),
                    saved.value("contrast").toInt(clip.contrast),
                    saved.value("saturation").toInt(clip.saturation),
                    saved.value("shadows").toInt(clip.shadows),
                    saved.value("midtones").toInt(clip.midtones),
                    saved.value("highlights").toInt(clip.highlights),
                    saved.value("redCurve").toInt(clip.redCurve),
                    saved.value("greenCurve").toInt(clip.greenCurve),
                    saved.value("blueCurve").toInt(clip.blueCurve)
                };
                for (int i = 0; i < 9; ++i) {
                    const QSignalBlocker blocker(m_clipColorSliders[i]);
                    m_clipColorSliders[i]->setValue(colorValues[i]);
                }
                const int transformValues[] = {
                    saved.value("scale").toInt(clip.scale),
                    saved.value("positionX").toInt(clip.positionX),
                    saved.value("positionY").toInt(clip.positionY)
                };
                for (int i = 0; i < 3; ++i) {
                    const QSignalBlocker blocker(m_clipTransformSliders[i]);
                    m_clipTransformSliders[i]->setValue(transformValues[i]);
                }
                {
                    const QSignalBlocker blocker(m_clipOpacitySlider);
                    m_clipOpacitySlider->setValue(saved.value("opacity").toInt(clip.opacity));
                }
                {
                    const QSignalBlocker blocker(m_clipBlendModeCombo);
                    m_clipBlendModeCombo->setCurrentIndex(
                        saved.value("blendMode").toInt(clip.blendMode));
                }
            } else {
                switch (effectPresetCombo->currentIndex()) {
                case 0: vignette = 58; break;
                case 1: sharpen = 48; vignette = 12; break;
                case 2: blur = 22; vignette = 18; break;
                default: sharpen = 14; vignette = 8; break;
                }
            }
            m_timeline->setClipImageEffects(clip.id, blur, sharpen, vignette);
            m_monitor->setTrackImageEffects(clip.track, blur, sharpen, vignette);
            refreshPausedTimelinePreview();
            const int values[] = {blur, sharpen, vignette};
            for (int i = 0; i < 3; ++i) {
                const QSignalBlocker blocker(m_imageEffectSliders[i]);
                m_imageEffectSliders[i]->setValue(values[i]);
            }
            if (m_appliedEffectsList) {
                const QSignalBlocker blocker(m_appliedEffectsList);
                for (int i = 0; i < m_appliedEffectsList->count(); ++i) {
                    QListWidgetItem *item = m_appliedEffectsList->item(i);
                    const QString name = item->data(Qt::UserRole).toString();
                    const int value = name == "Blur" ? blur
                        : name == "Sharpen" ? sharpen : vignette;
                    item->setCheckState(value > 0 ? Qt::Checked : Qt::Unchecked);
                }
            }
            statusBar()->showMessage(
                QString("Applied %1 to selected clip").arg(effectPresetCombo->currentText()), 3000);
        });

    connect(copyEffectsButton, &QPushButton::clicked, this,
        [this, pasteEffectsButton]() {
            TimelineWidget::ClipInfo clip;
            if (!m_timeline->selectedClipInfo(&clip) || clip.track >= 3) {
                statusBar()->showMessage("Select a video clip to copy its effects", 3500);
                return;
            }
            m_copiedEffectSettings = {
                {"brightness", clip.brightness}, {"contrast", clip.contrast},
                {"saturation", clip.saturation}, {"shadows", clip.shadows},
                {"midtones", clip.midtones}, {"highlights", clip.highlights},
                {"redCurve", clip.redCurve}, {"greenCurve", clip.greenCurve},
                {"blueCurve", clip.blueCurve}, {"scale", clip.scale},
                {"positionX", clip.positionX}, {"positionY", clip.positionY},
                {"opacity", clip.opacity}, {"blur", clip.blur},
                {"sharpen", clip.sharpen}, {"vignette", clip.vignette},
                {"blendMode", clip.blendMode}
            };
            pasteEffectsButton->setEnabled(true);
            statusBar()->showMessage("Clip effects copied — select another video clip and paste", 4000);
        });
    connect(pasteEffectsButton, &QPushButton::clicked, this, [this]() {
        TimelineWidget::ClipInfo clip;
        if (m_copiedEffectSettings.isEmpty()
            || !m_timeline->selectedClipInfo(&clip) || clip.track >= 3) {
            statusBar()->showMessage("Select a video clip before pasting effects", 3500);
            return;
        }
        const int id = clip.id;
        const auto value = [this](const char *key, int fallback) {
            return m_copiedEffectSettings.value(QLatin1String(key)).toInt(fallback);
        };
        m_timeline->setClipColorSettings(id,
            value("brightness", clip.brightness), value("contrast", clip.contrast),
            value("saturation", clip.saturation), value("shadows", clip.shadows),
            value("midtones", clip.midtones), value("highlights", clip.highlights),
            value("redCurve", clip.redCurve), value("greenCurve", clip.greenCurve),
            value("blueCurve", clip.blueCurve));
        m_timeline->setClipTransformSettings(id, value("scale", clip.scale),
            value("positionX", clip.positionX), value("positionY", clip.positionY));
        m_timeline->setClipOpacity(id, value("opacity", clip.opacity));
        m_timeline->setClipImageEffects(id, value("blur", clip.blur),
            value("sharpen", clip.sharpen), value("vignette", clip.vignette));
        m_timeline->setClipBlendMode(id, value("blendMode", clip.blendMode));
        if (m_timeline->selectedClipInfo(&clip)) {
            for (int i = 0; i < 9; ++i) {
                const QSignalBlocker blocker(m_clipColorSliders[i]);
                const int settings[] = {clip.brightness, clip.contrast, clip.saturation,
                    clip.shadows, clip.midtones, clip.highlights,
                    clip.redCurve, clip.greenCurve, clip.blueCurve};
                m_clipColorSliders[i]->setValue(settings[i]);
            }
            const int transform[] = {clip.scale, clip.positionX, clip.positionY};
            for (int i = 0; i < 3; ++i) {
                const QSignalBlocker blocker(m_clipTransformSliders[i]);
                m_clipTransformSliders[i]->setValue(transform[i]);
            }
            {
                const QSignalBlocker opacityBlocker(m_clipOpacitySlider);
                const QSignalBlocker blendBlocker(m_clipBlendModeCombo);
                m_clipOpacitySlider->setValue(clip.opacity);
                m_clipBlendModeCombo->setCurrentIndex(clip.blendMode);
            }
            const int effects[] = {clip.blur, clip.sharpen, clip.vignette};
            for (int i = 0; i < 3; ++i) {
                const QSignalBlocker blocker(m_imageEffectSliders[i]);
                m_imageEffectSliders[i]->setValue(effects[i]);
            }
            if (m_appliedEffectsList) {
                const QSignalBlocker blocker(m_appliedEffectsList);
                for (int i = 0; i < m_appliedEffectsList->count(); ++i) {
                    QListWidgetItem *item = m_appliedEffectsList->item(i);
                    const QString name = item->data(Qt::UserRole).toString();
                    const int effectValue = name == "Blur" ? clip.blur
                        : name == "Sharpen" ? clip.sharpen : clip.vignette;
                    item->setCheckState(effectValue > 0 ? Qt::Checked : Qt::Unchecked);
                }
            }
            m_monitor->setTrackTransform(clip.track, clip.scale, clip.positionX, clip.positionY);
            m_monitor->setTrackOpacity(clip.track, clip.opacity);
            m_monitor->setTrackBlendMode(clip.track, clip.blendMode);
            m_monitor->setTrackImageEffects(clip.track, clip.blur, clip.sharpen, clip.vignette);
            m_monitor->setTrackColorGrade(clip.track, clip.brightness, clip.contrast,
                clip.saturation, clip.shadows, clip.midtones, clip.highlights,
                clip.redCurve, clip.greenCurve, clip.blueCurve);
        }
        statusBar()->showMessage("Copied effects pasted to selected clip", 3500);
    });

    auto *resetColor = new QPushButton("Reset Color Correction");
    connect(resetColor, &QPushButton::clicked, this,
        [brightnessSlider, contrastSlider, saturationSlider, shadowWheel, midtoneWheel, highlightWheel, redCurve, greenCurve, blueCurve]() {
            brightnessSlider->setValue(0);
            contrastSlider->setValue(0);
            saturationSlider->setValue(100);
            shadowWheel->setValue(0);
            midtoneWheel->setValue(0);
            highlightWheel->setValue(0);
            redCurve->setValue(0);
            greenCurve->setValue(0);
            blueCurve->setValue(0);
        });
    inspectorLayout->addWidget(resetColor);

    auto *keyframeHeading = new QLabel("ANIMATION — BRIGHTNESS");
    keyframeHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(keyframeHeading);
    auto *keyframeCountLabel = new QLabel("Brightness keyframes: 0");
    keyframeCountLabel->setObjectName("mutedLabel");
    inspectorLayout->addWidget(keyframeCountLabel);
    auto *addKeyframeButton = new QPushButton("Add / Update Keyframe");
    auto *removeKeyframeButton = new QPushButton("Remove Nearest Keyframe");
    addKeyframeButton->setToolTip("Store the current brightness at the timeline playhead");
    removeKeyframeButton->setToolTip("Remove the nearest brightness keyframe to the playhead");
    connect(addKeyframeButton, &QPushButton::clicked, this,
        [this, keyframeCountLabel, brightnessSlider]() {
            if (m_selectedTimelineClipId < 0) {
                statusBar()->showMessage("Select a video clip before adding keyframes", 3500);
                return;
            }
            if (m_timeline->addBrightnessKeyframe(m_selectedTimelineClipId,
                    m_timeline->playheadMs(), brightnessSlider->value())) {
                keyframeCountLabel->setText(QString("Brightness keyframes: %1")
                    .arg(m_timeline->brightnessKeyframeCount(m_selectedTimelineClipId)));
                statusBar()->showMessage("Brightness keyframe added at the playhead", 3000);
                refreshPausedTimelinePreview();
            }
        });
    connect(removeKeyframeButton, &QPushButton::clicked, this,
        [this, keyframeCountLabel]() {
            if (m_selectedTimelineClipId < 0) return;
            if (m_timeline->removeBrightnessKeyframeAt(
                    m_selectedTimelineClipId, m_timeline->playheadMs())) {
                keyframeCountLabel->setText(QString("Brightness keyframes: %1")
                    .arg(m_timeline->brightnessKeyframeCount(m_selectedTimelineClipId)));
                statusBar()->showMessage("Nearest brightness keyframe removed", 3000);
                refreshPausedTimelinePreview();
            } else {
                statusBar()->showMessage("No brightness keyframe close to the playhead", 3000);
            }
        });
    inspectorLayout->addWidget(addKeyframeButton);
    inspectorLayout->addWidget(removeKeyframeButton);
    auto *contrastKeyframeHeading = new QLabel("ANIMATION — CONTRAST");
    contrastKeyframeHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(contrastKeyframeHeading);
    auto *contrastKeyframeCountLabel = new QLabel("Contrast keyframes: 0");
    contrastKeyframeCountLabel->setObjectName("mutedLabel");
    inspectorLayout->addWidget(contrastKeyframeCountLabel);
    auto *addContrastKeyframeButton = new QPushButton("Add / Update Contrast Keyframe");
    auto *removeContrastKeyframeButton = new QPushButton("Remove Nearest Contrast Keyframe");
    connect(addContrastKeyframeButton, &QPushButton::clicked, this,
        [this, contrastKeyframeCountLabel, contrastSlider]() {
            if (m_selectedTimelineClipId < 0) {
                statusBar()->showMessage("Select a video clip before adding keyframes", 3500);
                return;
            }
            if (m_timeline->addContrastKeyframe(m_selectedTimelineClipId,
                    m_timeline->playheadMs(), contrastSlider->value())) {
                contrastKeyframeCountLabel->setText(QString("Contrast keyframes: %1")
                    .arg(m_timeline->contrastKeyframeCount(m_selectedTimelineClipId)));
                statusBar()->showMessage("Contrast keyframe added at the playhead", 3000);
                refreshPausedTimelinePreview();
            }
        });
    connect(removeContrastKeyframeButton, &QPushButton::clicked, this,
        [this, contrastKeyframeCountLabel]() {
            if (m_selectedTimelineClipId < 0) return;
            if (m_timeline->removeContrastKeyframeAt(
                    m_selectedTimelineClipId, m_timeline->playheadMs())) {
                contrastKeyframeCountLabel->setText(QString("Contrast keyframes: %1")
                    .arg(m_timeline->contrastKeyframeCount(m_selectedTimelineClipId)));
                statusBar()->showMessage("Nearest contrast keyframe removed", 3000);
                refreshPausedTimelinePreview();
            } else {
                statusBar()->showMessage("No contrast keyframe close to the playhead", 3000);
            }
        });
    inspectorLayout->addWidget(addContrastKeyframeButton);
    inspectorLayout->addWidget(removeContrastKeyframeButton);

    auto *transformHeading = new QLabel("TRANSFORM");
    transformHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(transformHeading);
    auto *scaleSlider = new QSlider(Qt::Horizontal);
    auto *positionXSlider = new QSlider(Qt::Horizontal);
    auto *positionYSlider = new QSlider(Qt::Horizontal);
    m_clipTransformSliders = {{scaleSlider, positionXSlider, positionYSlider}};
    const QStringList transformNames = {"Scale (%)", "Position X", "Position Y"};
    const int transformMinimums[] = {10, -100, -100};
    const int transformMaximums[] = {300, 100, 100};
    const int transformDefaults[] = {100, 0, 0};
    for (int i = 0; i < 3; ++i) {
        auto *label = new QLabel(QString("%1: %2").arg(transformNames.at(i)).arg(transformDefaults[i]));
        label->setObjectName("mutedLabel");
        m_clipTransformSliders[static_cast<size_t>(i)]->setRange(
            transformMinimums[i], transformMaximums[i]);
        m_clipTransformSliders[static_cast<size_t>(i)]->setValue(transformDefaults[i]);
        connect(m_clipTransformSliders[static_cast<size_t>(i)], &QSlider::valueChanged,
            this, [this, label, i, transformNames](int value) {
                label->setText(QString("%1: %2").arg(transformNames.at(i)).arg(value));
                if (m_selectedTimelineClipId < 0) return;
                m_timeline->setClipTransformSettings(m_selectedTimelineClipId,
                    m_clipTransformSliders[0]->value(), m_clipTransformSliders[1]->value(),
                    m_clipTransformSliders[2]->value());
                TimelineWidget::ClipInfo clip;
                if (m_timeline->selectedClipInfo(&clip) && clip.track < 3)
                    m_monitor->setTrackTransform(clip.track, clip.scale, clip.positionX, clip.positionY);
            });
        inspectorLayout->addWidget(label);
        inspectorLayout->addWidget(m_clipTransformSliders[static_cast<size_t>(i)]);
    }
    auto *speedHeading = new QLabel("PLAYBACK SPEED");
    speedHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(speedHeading);
    auto *speedLabel = new QLabel("Speed: 100%");
    speedLabel->setObjectName("mutedLabel");
    m_clipPlaybackRateSpin = new QDoubleSpinBox;
    m_clipPlaybackRateSpin->setRange(0.25, 4.0);
    m_clipPlaybackRateSpin->setDecimals(2);
    m_clipPlaybackRateSpin->setSingleStep(0.05);
    m_clipPlaybackRateSpin->setValue(1.0);
    m_clipPlaybackRateSpin->setSuffix("×");
    m_clipPlaybackRateSpin->setEnabled(false);
    m_clipPlaybackRateSpin->setToolTip(
        "Set clip playback speed from 25% to 400%. The source range stays unchanged.");
    connect(m_clipPlaybackRateSpin,
        QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
        [this, speedLabel](double speed) {
            speedLabel->setText(QString("Speed: %1%").arg(qRound(speed * 100.0)));
            if (m_selectedTimelineClipId < 0) return;
            TimelineWidget::ClipInfo clip;
            if (!m_timeline->selectedClipInfo(&clip)) return;
            const qint64 sourceSpanMs = qRound64(clip.durationMs * clip.playbackRate);
            const qint64 requestedDuration = qRound64(sourceSpanMs / speed);
            FrameTimebase timebase(m_sequenceFpsNumerator, m_sequenceFpsDenominator);
            const qint64 snappedDuration = timebase.snapMilliseconds(requestedDuration);
            if (!m_timeline->rateStretchClip(m_selectedTimelineClipId, snappedDuration)) {
                const QSignalBlocker blocker(m_clipPlaybackRateSpin);
                m_clipPlaybackRateSpin->setValue(clip.playbackRate);
                return;
            }
            TimelineWidget::ClipInfo updated;
            if (m_timeline->selectedClipInfo(&updated)) {
                const QSignalBlocker blocker(m_clipPlaybackRateSpin);
                m_clipPlaybackRateSpin->setValue(updated.playbackRate);
            }
        });
    inspectorLayout->addWidget(speedLabel);
    inspectorLayout->addWidget(m_clipPlaybackRateSpin);

    auto *timingHeading = new QLabel("CLIP TIMING");
    timingHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(timingHeading);
    auto createTimingSpin = [this, inspectorLayout](const QString &labelText,
                                  QDoubleSpinBox **target, const QString &tip) {
        auto *label = new QLabel(labelText);
        label->setObjectName("mutedLabel");
        *target = new QDoubleSpinBox;
        (*target)->setRange(0.0, 86400.0);
        (*target)->setDecimals(3);
        (*target)->setSingleStep(0.001);
        (*target)->setSuffix(" s");
        (*target)->setEnabled(false);
        (*target)->setToolTip(tip);
        inspectorLayout->addWidget(label);
        inspectorLayout->addWidget(*target);
    };
    createTimingSpin("Timeline Position", &m_clipTimelineStartSpin,
        "Set the clip start position on the sequence timeline.");
    createTimingSpin("Source In", &m_clipSourceInSpin,
        "Set the source media in-point. The current source out-point is preserved.");
    createTimingSpin("Source Out", &m_clipSourceOutSpin,
        "Set the source media out-point. The current source in-point is preserved.");
    auto applyInspectorTiming = [this]() {
        if (m_selectedTimelineClipId < 0) return;
        TimelineWidget::ClipInfo clip;
        if (!m_timeline->selectedClipInfo(&clip)) return;
        const qint64 timelineStart = qRound64(m_clipTimelineStartSpin->value() * 1000.0);
        const qint64 sourceIn = qRound64(m_clipSourceInSpin->value() * 1000.0);
        const qint64 sourceOut = qRound64(m_clipSourceOutSpin->value() * 1000.0);
        const qint64 sourceSpan = sourceOut - sourceIn;
        if (sourceSpan <= 0) {
            statusBar()->showMessage("Source Out must be later than Source In", 4000);
        } else {
            const qint64 duration = qRound64(sourceSpan / clip.playbackRate);
            if (m_timeline->setClipTimingSettings(m_selectedTimelineClipId,
                    timelineStart, sourceIn, duration)) {
                TimelineWidget::ClipInfo updated;
                if (m_timeline->selectedClipInfo(&updated)) {
                    const QSignalBlocker b0(m_clipTimelineStartSpin);
                    const QSignalBlocker b1(m_clipSourceInSpin);
                    const QSignalBlocker b2(m_clipSourceOutSpin);
                    m_clipTimelineStartSpin->setValue(updated.timelineStartMs / 1000.0);
                    m_clipSourceInSpin->setValue(updated.sourceInMs / 1000.0);
                    m_clipSourceOutSpin->setValue((updated.sourceInMs
                        + qRound64(updated.durationMs * updated.playbackRate)) / 1000.0);
                }
                return;
            }
            statusBar()->showMessage(
                "Clip timing was not changed: check track lock and source media bounds", 5000);
        }
        const QSignalBlocker b0(m_clipTimelineStartSpin);
        const QSignalBlocker b1(m_clipSourceInSpin);
        const QSignalBlocker b2(m_clipSourceOutSpin);
        m_clipTimelineStartSpin->setValue(clip.timelineStartMs / 1000.0);
        m_clipSourceInSpin->setValue(clip.sourceInMs / 1000.0);
        m_clipSourceOutSpin->setValue((clip.sourceInMs
            + qRound64(clip.durationMs * clip.playbackRate)) / 1000.0);
    };
    connect(m_clipTimelineStartSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
        this, [applyInspectorTiming](double) { applyInspectorTiming(); });
    connect(m_clipSourceInSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
        this, [applyInspectorTiming](double) { applyInspectorTiming(); });
    connect(m_clipSourceOutSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
        this, [applyInspectorTiming](double) { applyInspectorTiming(); });

    auto *opacityHeading = new QLabel("OPACITY");
    opacityHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(opacityHeading);
    m_clipOpacitySlider = new QSlider(Qt::Horizontal);
    m_clipOpacitySlider->setRange(0, 100);
    m_clipOpacitySlider->setValue(100);
    auto *opacityLabel = new QLabel("Opacity: 100%");
    opacityLabel->setObjectName("mutedLabel");
    connect(m_clipOpacitySlider, &QSlider::valueChanged, this, [this, opacityLabel](int value) {
        opacityLabel->setText(QString("Opacity: %1%").arg(value));
        if (m_selectedTimelineClipId < 0) return;
        m_timeline->setClipOpacity(m_selectedTimelineClipId, value);
        TimelineWidget::ClipInfo clip;
        if (m_timeline->selectedClipInfo(&clip) && clip.track < 3)
            m_monitor->setTrackOpacity(clip.track, value);
    });
    inspectorLayout->addWidget(opacityLabel);
    inspectorLayout->addWidget(m_clipOpacitySlider);
    auto *blendModeHeading = new QLabel("BLEND MODE");
    blendModeHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(blendModeHeading);
    m_clipBlendModeCombo = new QComboBox();
    m_clipBlendModeCombo->addItems({"Normal", "Multiply", "Screen", "Overlay"});
    connect(m_clipBlendModeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int mode) {
        if (m_selectedTimelineClipId < 0) return;
        if (!m_timeline->setClipBlendMode(m_selectedTimelineClipId, mode)) return;
        TimelineWidget::ClipInfo clip;
        if (m_timeline->selectedClipInfo(&clip) && clip.track < 3)
            m_monitor->setTrackBlendMode(clip.track, mode);
    });
    inspectorLayout->addWidget(m_clipBlendModeCombo);
    auto *interpolationHeading = new QLabel("KEYFRAME INTERPOLATION");
    interpolationHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(interpolationHeading);
    m_keyframeInterpolationCombo = new QComboBox();
    m_keyframeInterpolationCombo->addItems({
        "Linear", "Ease In", "Ease Out", "Ease In-Out", "Bezier"
    });
    m_keyframeInterpolationCombo->setToolTip(
        "Choose how animated clip properties move between keyframes.");
    connect(m_keyframeInterpolationCombo,
        qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int mode) {
            if (m_selectedTimelineClipId < 0) return;
            m_timeline->setClipKeyframeInterpolation(
                m_selectedTimelineClipId,
                static_cast<TimelineWidget::KeyframeInterpolation>(qBound(0, mode, 4)));
        });
    inspectorLayout->addWidget(m_keyframeInterpolationCombo);
    auto *bezierControlsHeading = new QLabel("BEZIER CONTROL POINTS");
    bezierControlsHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(bezierControlsHeading);
    const QStringList bezierLabels = {"Control 1 X", "Control 1 Y", "Control 2 X", "Control 2 Y"};
    for (int i = 0; i < 4; ++i) {
        auto *controlRow = new QHBoxLayout();
        auto *controlLabel = new QLabel(bezierLabels.at(i));
        m_keyframeBezierControls[i] = new QDoubleSpinBox();
        m_keyframeBezierControls[i]->setRange(i % 2 == 0 ? 0.0 : -2.0,
                                               i % 2 == 0 ? 1.0 : 2.0);
        m_keyframeBezierControls[i]->setDecimals(2);
        m_keyframeBezierControls[i]->setSingleStep(0.05);
        m_keyframeBezierControls[i]->setValue(
            i == 0 || i == 2 ? 0.25 : (i == 1 ? 0.1 : 1.0));
        m_keyframeBezierControls[i]->setToolTip(
            "Adjust the cubic Bezier curve control point. X is normalized 0–1; Y allows overshoot.");
        controlRow->addWidget(controlLabel);
        controlRow->addWidget(m_keyframeBezierControls[i], 1);
        inspectorLayout->addLayout(controlRow);
        connect(m_keyframeBezierControls[i],
            qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) {
                if (m_selectedTimelineClipId < 0) return;
                m_timeline->setClipBezierControlPoints(m_selectedTimelineClipId,
                    m_keyframeBezierControls[0]->value(),
                    m_keyframeBezierControls[1]->value(),
                    m_keyframeBezierControls[2]->value(),
                    m_keyframeBezierControls[3]->value());
                refreshPausedTimelinePreview();
            });
    }
    auto *audioInterpolationHeading = new QLabel("VOLUME KEYFRAME INTERPOLATION");
    audioInterpolationHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(audioInterpolationHeading);
    m_audioKeyframeInterpolationCombo = new QComboBox();
    m_audioKeyframeInterpolationCombo->addItems({
        "Linear", "Ease In", "Ease Out", "Ease In-Out", "Bezier"
    });
    m_audioKeyframeInterpolationCombo->setEnabled(false);
    m_audioKeyframeInterpolationCombo->setToolTip(
        "Select a volume keyframe at the playhead, then choose its outgoing interpolation.");
    connect(m_audioKeyframeInterpolationCombo,
        qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int mode) {
            if (m_selectedTimelineClipId < 0) return;
            m_timeline->setAudioVolumeKeyframeInterpolation(
                m_selectedTimelineClipId, m_timeline->playheadMs(),
                static_cast<TimelineWidget::KeyframeInterpolation>(qBound(0, mode, 4)),
                m_audioKeyframeBezierControls[0]->value(),
                m_audioKeyframeBezierControls[1]->value(),
                m_audioKeyframeBezierControls[2]->value(),
                m_audioKeyframeBezierControls[3]->value());
            applyAudioMixerState();
        });
    inspectorLayout->addWidget(m_audioKeyframeInterpolationCombo);
    const QStringList audioBezierLabels = {
        "Audio Control 1 X", "Audio Control 1 Y", "Audio Control 2 X", "Audio Control 2 Y"
    };
    for (int i = 0; i < 4; ++i) {
        auto *controlRow = new QHBoxLayout();
        controlRow->addWidget(new QLabel(audioBezierLabels.at(i)));
        m_audioKeyframeBezierControls[i] = new QDoubleSpinBox();
        m_audioKeyframeBezierControls[i]->setRange(i % 2 == 0 ? 0.0 : -2.0,
                                                    i % 2 == 0 ? 1.0 : 2.0);
        m_audioKeyframeBezierControls[i]->setDecimals(2);
        m_audioKeyframeBezierControls[i]->setSingleStep(0.05);
        m_audioKeyframeBezierControls[i]->setValue(
            i == 0 || i == 2 ? 0.25 : (i == 1 ? 0.1 : 1.0));
        m_audioKeyframeBezierControls[i]->setEnabled(false);
        controlRow->addWidget(m_audioKeyframeBezierControls[i], 1);
        inspectorLayout->addLayout(controlRow);
        connect(m_audioKeyframeBezierControls[i],
            qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) {
                if (m_selectedTimelineClipId < 0
                    || !m_audioKeyframeInterpolationCombo->isEnabled()) return;
                m_timeline->setAudioVolumeKeyframeInterpolation(
                    m_selectedTimelineClipId, m_timeline->playheadMs(),
                    static_cast<TimelineWidget::KeyframeInterpolation>(
                        m_audioKeyframeInterpolationCombo->currentIndex()),
                    m_audioKeyframeBezierControls[0]->value(),
                    m_audioKeyframeBezierControls[1]->value(),
                    m_audioKeyframeBezierControls[2]->value(),
                    m_audioKeyframeBezierControls[3]->value());
                applyAudioMixerState();
            });
    }
    auto *audioClipHeading = new QLabel("CLIP AUDIO");
    audioClipHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(audioClipHeading);
    auto *audioVolumeLabel = new QLabel("Clip volume: 100%");
    audioVolumeLabel->setObjectName("mutedLabel");
    m_clipAudioVolumeSlider = new QSlider(Qt::Horizontal);
    m_clipAudioVolumeSlider->setRange(0, 100);
    m_clipAudioVolumeSlider->setValue(100);
    connect(m_clipAudioVolumeSlider, &QSlider::valueChanged, this, [this, audioVolumeLabel](int) {
        audioVolumeLabel->setText(QString("Clip volume: %1%").arg(m_clipAudioVolumeSlider->value()));
        if (m_selectedTimelineClipId < 0) return;
        m_timeline->setClipAudioSettings(m_selectedTimelineClipId, m_clipAudioVolumeSlider->value(),
            m_clipFadeInSlider->value(), m_clipFadeOutSlider->value());
        applyAudioMixerState();
    });
    inspectorLayout->addWidget(audioVolumeLabel);
    inspectorLayout->addWidget(m_clipAudioVolumeSlider);
    m_clipAudioMuteCheckBox = new QCheckBox("Mute this clip");
    connect(m_clipAudioMuteCheckBox, &QCheckBox::toggled, this, [this](bool muted) {
        if (m_selectedTimelineClipId >= 0) {
            m_timeline->setClipAudioMuted(m_selectedTimelineClipId, muted);
            applyAudioMixerState();
        }
    });
    inspectorLayout->addWidget(m_clipAudioMuteCheckBox);
    auto *fadeInLabel = new QLabel("Fade in: 0 ms");
    fadeInLabel->setObjectName("mutedLabel");
    m_clipFadeInSlider = new QSlider(Qt::Horizontal);
    m_clipFadeInSlider->setRange(0, 5000);
    m_clipFadeInSlider->setSingleStep(100);
    m_clipFadeInSlider->setPageStep(500);
    connect(m_clipFadeInSlider, &QSlider::valueChanged, this, [this, fadeInLabel](int value) {
        fadeInLabel->setText(QString("Fade in: %1 ms").arg(value));
        if (m_selectedTimelineClipId >= 0)
            m_timeline->setClipAudioSettings(m_selectedTimelineClipId, m_clipAudioVolumeSlider->value(), value, m_clipFadeOutSlider->value());
    });
    inspectorLayout->addWidget(fadeInLabel);
    inspectorLayout->addWidget(m_clipFadeInSlider);
    auto *fadeOutLabel = new QLabel("Fade out: 0 ms");
    fadeOutLabel->setObjectName("mutedLabel");
    m_clipFadeOutSlider = new QSlider(Qt::Horizontal);
    m_clipFadeOutSlider->setRange(0, 5000);
    m_clipFadeOutSlider->setSingleStep(100);
    m_clipFadeOutSlider->setPageStep(500);
    connect(m_clipFadeOutSlider, &QSlider::valueChanged, this, [this, fadeOutLabel](int value) {
        fadeOutLabel->setText(QString("Fade out: %1 ms").arg(value));
        if (m_selectedTimelineClipId >= 0)
            m_timeline->setClipAudioSettings(m_selectedTimelineClipId, m_clipAudioVolumeSlider->value(), m_clipFadeInSlider->value(), value);
    });
    inspectorLayout->addWidget(fadeOutLabel);
    inspectorLayout->addWidget(m_clipFadeOutSlider);
    m_audioKeyframeCountLabel = new QLabel("Volume keyframes: 0");
    m_audioKeyframeCountLabel->setObjectName("mutedLabel");
    inspectorLayout->addWidget(m_audioKeyframeCountLabel);
    auto *addAudioKeyframeButton = new QPushButton("Add / Update Volume Keyframe");
    auto *removeAudioKeyframeButton = new QPushButton("Remove Nearest Volume Keyframe");
    connect(addAudioKeyframeButton, &QPushButton::clicked, this, [this]() {
        if (m_selectedTimelineClipId < 0) return;
        if (m_timeline->addAudioVolumeKeyframe(m_selectedTimelineClipId, m_timeline->playheadMs(), m_clipAudioVolumeSlider->value())) {
            m_audioKeyframeCountLabel->setText(QString("Volume keyframes: %1").arg(m_timeline->audioVolumeKeyframeCount(m_selectedTimelineClipId)));
            applyAudioMixerState();
        }
    });
    connect(removeAudioKeyframeButton, &QPushButton::clicked, this, [this]() {
        if (m_selectedTimelineClipId < 0) return;
        if (m_timeline->removeAudioVolumeKeyframeAt(m_selectedTimelineClipId, m_timeline->playheadMs())) {
            m_audioKeyframeCountLabel->setText(QString("Volume keyframes: %1").arg(m_timeline->audioVolumeKeyframeCount(m_selectedTimelineClipId)));
            applyAudioMixerState();
        }
    });
    inspectorLayout->addWidget(addAudioKeyframeButton);
    inspectorLayout->addWidget(removeAudioKeyframeButton);

    // Keep clip-level audio editing in its own dock so the Audio workspace
    // exposes both detailed clip controls and the track mixer.
    auto *audioClipDock = new QDockWidget("Audio Clip Controls", this);
    audioClipDock->setObjectName("audioClipDock");
    audioClipDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea
                                   | Qt::BottomDockWidgetArea);
    audioClipDock->setMinimumWidth(220);
    auto *audioClipPanel = new QWidget(audioClipDock);
    auto *audioClipLayout = new QVBoxLayout(audioClipPanel);
    audioClipLayout->setContentsMargins(12, 12, 12, 12);
    audioClipLayout->setSpacing(10);
    const int audioClipStart = inspectorLayout->indexOf(audioClipHeading);
    const int audioClipEnd = inspectorLayout->indexOf(removeAudioKeyframeButton);
    if (audioClipStart >= 0 && audioClipEnd >= audioClipStart) {
        const int audioClipItemCount = audioClipEnd - audioClipStart + 1;
        for (int item = 0; item < audioClipItemCount; ++item) {
            QLayoutItem *layoutItem = inspectorLayout->takeAt(audioClipStart);
            if (!layoutItem) continue;
            if (QWidget *widget = layoutItem->widget()) {
                audioClipLayout->addWidget(widget);
                delete layoutItem;
            } else {
                audioClipLayout->addItem(layoutItem);
            }
        }
    }
    audioClipLayout->addStretch(1);
    audioClipDock->setWidget(audioClipPanel);
    addDockWidget(Qt::RightDockWidgetArea, audioClipDock);
    auto *opacityKeyframeHeading = new QLabel("ANIMATION — OPACITY");
    opacityKeyframeHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(opacityKeyframeHeading);
    auto *opacityKeyframeCountLabel = new QLabel("Opacity keyframes: 0");
    opacityKeyframeCountLabel->setObjectName("mutedLabel");
    inspectorLayout->addWidget(opacityKeyframeCountLabel);
    auto *addOpacityKeyframeButton = new QPushButton("Add / Update Opacity Keyframe");
    auto *removeOpacityKeyframeButton = new QPushButton("Remove Nearest Opacity Keyframe");
    connect(addOpacityKeyframeButton, &QPushButton::clicked, this, [this, opacityKeyframeCountLabel]() {
        if (m_selectedTimelineClipId < 0) return;
        if (m_timeline->addOpacityKeyframe(m_selectedTimelineClipId, m_timeline->playheadMs(),
                m_clipOpacitySlider->value())) {
            opacityKeyframeCountLabel->setText(QString("Opacity keyframes: %1")
                .arg(m_timeline->opacityKeyframeCount(m_selectedTimelineClipId)));
            refreshPausedTimelinePreview();
        }
    });
    connect(removeOpacityKeyframeButton, &QPushButton::clicked, this, [this, opacityKeyframeCountLabel]() {
        if (m_selectedTimelineClipId < 0) return;
        if (m_timeline->removeOpacityKeyframeAt(m_selectedTimelineClipId, m_timeline->playheadMs())) {
            opacityKeyframeCountLabel->setText(QString("Opacity keyframes: %1")
                .arg(m_timeline->opacityKeyframeCount(m_selectedTimelineClipId)));
            refreshPausedTimelinePreview();
        }
    });
    inspectorLayout->addWidget(addOpacityKeyframeButton);
    inspectorLayout->addWidget(removeOpacityKeyframeButton);
    auto *transformKeyframeHeading = new QLabel("ANIMATION — TRANSFORM");
    transformKeyframeHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(transformKeyframeHeading);
    auto *transformKeyframeCountLabel = new QLabel("Transform keyframes: 0");
    transformKeyframeCountLabel->setObjectName("mutedLabel");
    inspectorLayout->addWidget(transformKeyframeCountLabel);
    auto *addTransformKeyframeButton = new QPushButton("Add / Update Transform Keyframe");
    auto *removeTransformKeyframeButton = new QPushButton("Remove Nearest Transform Keyframe");
    connect(addTransformKeyframeButton, &QPushButton::clicked, this,
        [this, transformKeyframeCountLabel]() {
            if (m_selectedTimelineClipId < 0) {
                statusBar()->showMessage("Select a video clip before adding keyframes", 3500);
                return;
            }
            if (m_timeline->addTransformKeyframe(m_selectedTimelineClipId,
                    m_timeline->playheadMs(), m_clipTransformSliders[0]->value(),
                    m_clipTransformSliders[1]->value(), m_clipTransformSliders[2]->value())) {
                transformKeyframeCountLabel->setText(QString("Transform keyframes: %1")
                    .arg(m_timeline->transformKeyframeCount(m_selectedTimelineClipId)));
                statusBar()->showMessage("Transform keyframe added at the playhead", 3000);
                refreshPausedTimelinePreview();
            }
        });
    connect(removeTransformKeyframeButton, &QPushButton::clicked, this,
        [this, transformKeyframeCountLabel]() {
            if (m_selectedTimelineClipId < 0) return;
            if (m_timeline->removeTransformKeyframeAt(
                    m_selectedTimelineClipId, m_timeline->playheadMs())) {
                transformKeyframeCountLabel->setText(QString("Transform keyframes: %1")
                    .arg(m_timeline->transformKeyframeCount(m_selectedTimelineClipId)));
                statusBar()->showMessage("Transform keyframe removed", 3000);
                refreshPausedTimelinePreview();
            } else {
                statusBar()->showMessage("No transform keyframe close to the playhead", 3000);
            }
        });
    inspectorLayout->addWidget(addTransformKeyframeButton);
    inspectorLayout->addWidget(removeTransformKeyframeButton);
    auto *transformInterpolationHeading = new QLabel("TRANSFORM KEYFRAME EASING");
    transformInterpolationHeading->setObjectName("sectionTitle");
    inspectorLayout->addWidget(transformInterpolationHeading);
    m_transformInterpolationCombo = new QComboBox();
    m_transformInterpolationCombo->addItems({"Linear", "Ease In", "Ease Out", "Ease In-Out", "Bezier"});
    m_transformInterpolationCombo->setToolTip("Interpolation for the transform keyframe nearest the playhead.");
    inspectorLayout->addWidget(m_transformInterpolationCombo);
    const QStringList transformBezierLabels = {"Transform Control 1 X", "Transform Control 1 Y",
                                                 "Transform Control 2 X", "Transform Control 2 Y"};
    for (int i = 0; i < 4; ++i) {
        auto *row = new QHBoxLayout();
        row->addWidget(new QLabel(transformBezierLabels.at(i)));
        m_transformBezierControls[i] = new QDoubleSpinBox();
        m_transformBezierControls[i]->setRange(i % 2 == 0 ? 0.0 : -2.0,
                                                i % 2 == 0 ? 1.0 : 2.0);
        m_transformBezierControls[i]->setDecimals(2);
        m_transformBezierControls[i]->setSingleStep(0.05);
        m_transformBezierControls[i]->setValue(i == 0 || i == 2 ? 0.25 : (i == 1 ? 0.1 : 1.0));
        row->addWidget(m_transformBezierControls[i], 1);
        inspectorLayout->addLayout(row);
    }
    auto applyTransformEasing = [this]() {
        if (m_selectedTimelineClipId < 0 || !m_transformInterpolationCombo) return;
        const bool applied = m_timeline->setTransformKeyframeInterpolation(
            m_selectedTimelineClipId, m_timeline->playheadMs(),
            static_cast<TimelineWidget::KeyframeInterpolation>(
                qBound(0, m_transformInterpolationCombo->currentIndex(), 4)),
            m_transformBezierControls[0]->value(), m_transformBezierControls[1]->value(),
            m_transformBezierControls[2]->value(), m_transformBezierControls[3]->value());
        if (applied) refreshPausedTimelinePreview();
        else statusBar()->showMessage("Place the playhead on a transform keyframe before editing its easing", 3500);
    };
    connect(m_transformInterpolationCombo, qOverload<int>(&QComboBox::currentIndexChanged),
            this, [applyTransformEasing](int) { applyTransformEasing(); });
    for (QDoubleSpinBox *control : m_transformBezierControls) {
        connect(control, qOverload<double>(&QDoubleSpinBox::valueChanged),
                this, [applyTransformEasing](double) { applyTransformEasing(); });
    }
    inspectorLayout->addStretch(1);
    // Keep the full Inspector control stack accessible on shorter displays.
    // The scroll area scrolls vertically; it never creates a horizontal crop.
    inspector->setMinimumWidth(0);
    inspector->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    auto *inspectorScroll = new QScrollArea(inspectorDock);
    inspectorScroll->setObjectName("inspectorScrollArea");
    inspectorScroll->setWidgetResizable(true);
    inspectorScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    inspectorScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    inspectorScroll->setFrameShape(QFrame::NoFrame);
    inspectorScroll->setWidget(inspector);
    inspectorDock->setWidget(inspectorScroll);
    inspectorDock->setMinimumWidth(380);
    addDockWidget(Qt::RightDockWidgetArea, inspectorDock);

    auto *mixerDock = new QDockWidget("Audio Mixer", this);
    mixerDock->setObjectName("audioMixerDock");
    mixerDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea
                               | Qt::BottomDockWidgetArea);
    mixerDock->setMinimumHeight(230);
    auto *mixerPanel = new QWidget(mixerDock);
    auto *mixerLayout = new QHBoxLayout(mixerPanel);
    mixerLayout->setContentsMargins(8, 8, 8, 8);
    mixerLayout->setSpacing(10);

    for (int track = 0; track < 2; ++track) {
        auto *strip = new QGroupBox(QString("AUDIO %1").arg(track + 1), mixerPanel);
        strip->setMinimumWidth(100);
        auto *stripLayout = new QVBoxLayout(strip);
        stripLayout->setAlignment(Qt::AlignHCenter);

        auto *gainLabel = new QLabel("0.0 dB", strip);
        gainLabel->setObjectName("timecodeLabel");
        gainLabel->setAlignment(Qt::AlignCenter);

        auto *fader = new QSlider(Qt::Vertical, strip);
        fader->setObjectName("audioTrackFader");
        fader->setRange(0, 100);
        fader->setValue(100);
        fader->setTickPosition(QSlider::TicksBothSides);
        fader->setTickInterval(10);
        fader->setMinimumHeight(120);
        fader->setToolTip("Track level: -60 dB to 0 dB");
        m_audioTrackFaders[track] = fader;

        auto *switches = new QHBoxLayout();
        auto *muteButton = new QPushButton("M", strip);
        muteButton->setObjectName("mixerMuteButton");
        muteButton->setCheckable(true);
        muteButton->setToolTip("Mute this audio track");
        auto *soloButton = new QPushButton("S", strip);
        soloButton->setObjectName("mixerSoloButton");
        soloButton->setCheckable(true);
        soloButton->setToolTip("Solo this audio track");
        switches->addWidget(muteButton);
        switches->addWidget(soloButton);

        stripLayout->addWidget(gainLabel);
        stripLayout->addWidget(fader, 1, Qt::AlignHCenter);
        auto *peakLabel = new QLabel("-INF dBFS", strip);
        peakLabel->setAlignment(Qt::AlignCenter);
        peakLabel->setObjectName("timecodeLabel");
#if QT_VERSION < QT_VERSION_CHECK(6, 8, 0)
        peakLabel->setText("Qt 6.8+ required");
#endif
        auto *clipIndicator = new QPushButton("CLIP", strip);
        clipIndicator->setObjectName("mixerClipResetButton");
        clipIndicator->setToolTip("Clipping detected. Click to acknowledge and reset peak hold.");
        clipIndicator->setStyleSheet(
            "QPushButton { color: #ffffff; background: #c62828; font-weight: bold; "
            "border: 0; border-radius: 3px; padding: 1px 5px; }"
            "QPushButton:hover { background: #e53935; }");
        clipIndicator->setVisible(false);
        m_audioClipIndicators[track] = clipIndicator;
        connect(clipIndicator, &QPushButton::clicked, this, [this, track]() {
            KadrisAudio::resetPeakHold(m_audioPeakHold[track], m_audioClipLatched[track]);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
            // Clear buffered samples so the old peak cannot reappear after reset.
            for (int slot = track * 4; slot < track * 4 + 4; ++slot)
                m_audioSlotPeaks[slot] = 0.0f;
#endif
            if (m_audioClipIndicators[track])
                m_audioClipIndicators[track]->setVisible(false);
            if (m_audioPeakLabels[track])
                m_audioPeakLabels[track]->setText(QStringLiteral("PEAK -INF dBFS"));
            if (m_audioPeakMeters[track])
                m_audioPeakMeters[track]->setValue(0);
        });
        auto *peakMeter = new QProgressBar(strip);
        peakMeter->setRange(0, 1000);
        peakMeter->setValue(0);
        peakMeter->setTextVisible(false);
        peakMeter->setFixedHeight(10);
        peakMeter->setToolTip("Live output peak level in dBFS");
        peakMeter->setStyleSheet(
            "QProgressBar { background: #252525; border: 0; border-radius: 3px; }"
            "QProgressBar::chunk { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, "
            "stop:0 #25b86a, stop:0.72 #d5bd35, stop:1 #d94b4b); border-radius: 3px; }");
        m_audioPeakMeters[track] = peakMeter;
        m_audioPeakLabels[track] = peakLabel;
        stripLayout->addWidget(peakLabel);
        stripLayout->addWidget(clipIndicator);
        stripLayout->addWidget(peakMeter);
        stripLayout->addLayout(switches);
        mixerLayout->addWidget(strip);

        connect(fader, &QSlider::valueChanged, this,
            [this, track, gainLabel](int value) {
                m_audioTrackGains[track] = faderToLinearGain(value);
                gainLabel->setText(faderToLabel(value));
                applyAudioMixerState();
            });
        connect(muteButton, &QPushButton::toggled, this,
            [this, track](bool muted) {
                m_audioTrackMuted[track] = muted;
                applyAudioMixerState();
            });
        connect(soloButton, &QPushButton::toggled, this,
            [this, track](bool solo) {
                m_audioTrackSolo[track] = solo;
                applyAudioMixerState();
            });
    }

    auto *masterStrip = new QGroupBox("MASTER", mixerPanel);
    masterStrip->setMinimumWidth(110);
    auto *masterLayout = new QVBoxLayout(masterStrip);
    masterLayout->setAlignment(Qt::AlignHCenter);
    auto *masterGainLabel = new QLabel("0.0 dB", masterStrip);
    masterGainLabel->setObjectName("timecodeLabel");
    masterGainLabel->setAlignment(Qt::AlignCenter);
    m_masterVolumeSlider = new QSlider(Qt::Vertical, masterStrip);
    m_masterVolumeSlider->setObjectName("masterVolumeFader");
    m_masterVolumeSlider->setRange(0, 100);
    m_masterVolumeSlider->setValue(100);
    m_masterVolumeSlider->setTickPosition(QSlider::TicksBothSides);
    m_masterVolumeSlider->setTickInterval(10);
    m_masterVolumeSlider->setMinimumHeight(120);
    m_masterVolumeSlider->setToolTip("Master level: -60 dB to 0 dB");
    masterLayout->addWidget(masterGainLabel);
    masterLayout->addWidget(m_masterVolumeSlider, 1, Qt::AlignHCenter);
    auto *masterMuteButton = new QPushButton("M", masterStrip);
    masterMuteButton->setObjectName("mixerMuteButton");
    masterMuteButton->setCheckable(true);
    masterMuteButton->setToolTip("Mute the complete master output");
    masterLayout->addWidget(masterMuteButton);
    connect(masterMuteButton, &QPushButton::toggled, this, [this](bool muted) {
        m_masterMuted = muted;
        applyAudioMixerState();
        statusBar()->showMessage(muted ? "Master output muted" : "Master output unmuted", 2000);
    });
    auto *resetAllPeaksButton = new QPushButton("RESET PEAKS", masterStrip);
    resetAllPeaksButton->setToolTip("Clear Peak Hold and clipping warnings on all audio tracks");
    resetAllPeaksButton->setObjectName("mixerPeakResetAllButton");
    connect(resetAllPeaksButton, &QPushButton::clicked, this, [this]() {
        for (int track = 0; track < 2; ++track) {
            KadrisAudio::resetPeakHold(m_audioPeakHold[track], m_audioClipLatched[track]);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
            for (int slot = track * 4; slot < track * 4 + 4; ++slot)
                m_audioSlotPeaks[slot] = 0.0f;
#endif
            if (m_audioClipIndicators[track])
                m_audioClipIndicators[track]->setVisible(false);
            if (m_audioPeakLabels[track])
                m_audioPeakLabels[track]->setText(QStringLiteral("PEAK -INF dBFS"));
            if (m_audioPeakMeters[track])
                m_audioPeakMeters[track]->setValue(0);
        }
        statusBar()->showMessage("All audio peak meters reset", 2500);
    });
    masterLayout->addWidget(resetAllPeaksButton);
    mixerLayout->addWidget(masterStrip);

    connect(m_masterVolumeSlider, &QSlider::valueChanged, this,
        [this, masterGainLabel](int value) {
            m_masterGain = faderToLinearGain(value);
            masterGainLabel->setText(faderToLabel(value));
            applyAudioMixerState();
        });

    mixerDock->setWidget(mixerPanel);
    addDockWidget(Qt::RightDockWidgetArea, mixerDock);

    auto *timelineDock = new QDockWidget("Timeline", this);
    timelineDock->setObjectName("timelineDock");
    // Keep the editing surface available: the timeline must not be closable
    // accidentally and needs enough vertical room for its toolbar and tracks.
    timelineDock->setFeatures(QDockWidget::DockWidgetMovable
                              | QDockWidget::DockWidgetFloatable);
    timelineDock->setMinimumHeight(160);
    auto *timelinePanel = new QWidget(timelineDock);
    timelinePanel->setObjectName("timelinePanel");
    auto *timelineLayout = new QVBoxLayout(timelinePanel);
    timelineLayout->setContentsMargins(8, 6, 8, 8);
    timelineLayout->setSpacing(6);

    auto *timelineTools = new QHBoxLayout();
    auto *splitButton = new QPushButton("Split at playhead");
    splitButton->setObjectName("timelineSplitButton");
    auto *deleteButton = new QPushButton("Delete clip");
    deleteButton->setObjectName("timelineDeleteButton");
    auto *timelineHint = new QLabel("Drag to move  •  trim edges  •  click to seek");
    timelineHint->setObjectName("mutedLabel");
    timelineHint->setMinimumWidth(0);
    timelineHint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    timelineHint->setToolTip("Drag a clip to move it, drag either edge to trim, or click the ruler to position the playhead.");
    connect(splitButton, &QPushButton::clicked, this, [this]() {
        if (!m_timeline->splitSelectedClipAtPlayhead())
            statusBar()->showMessage("Place the playhead inside the selected clip to split it", 4000);
        else
            statusBar()->showMessage("Clip split at playhead", 3000);
    });
    connect(deleteButton, &QPushButton::clicked, this, [this]() {
        if (!m_timeline->deleteSelectedClip())
            statusBar()->showMessage("Select a timeline clip first", 3000);
        else
            statusBar()->showMessage("Timeline clip deleted", 3000);
    });
    auto *zoomOutButton = new QPushButton("−");
    zoomOutButton->setObjectName("timelineZoomButton");
    zoomOutButton->setToolTip("Zoom timeline out");
    auto *zoomResetButton = new QPushButton("100%");
    zoomResetButton->setObjectName("timelineZoomResetButton");
    zoomResetButton->setToolTip("Reset timeline zoom");
    auto *zoomInButton = new QPushButton("+");
    zoomInButton->setObjectName("timelineZoomButton");
    zoomInButton->setToolTip("Zoom timeline in");
    auto *toolGroup = new QActionGroup(this);
    const struct { TimelineWidget::Tool tool; const char *name; const char *key; const char *tip; } tools[] = {
        {TimelineWidget::Tool::Select, "Select", "V", "Move and trim clips"},
        {TimelineWidget::Tool::Razor, "Razor", "C", "Click a clip to cut it"},
        {TimelineWidget::Tool::Ripple, "Ripple", "B", "Drag a right edge; later clips move along"},
        {TimelineWidget::Tool::Rolling, "Roll", "N", "Drag the cut between two adjacent clips"},
        {TimelineWidget::Tool::RateStretch, "Stretch", "R", "Drag a right edge to change speed"},
        {TimelineWidget::Tool::Slip, "Slip", "Y", "Drag to shift the source inside a clip"},
        {TimelineWidget::Tool::Slide, "Slide", "U", "Drag a clip between its two neighbours"},
    };
    for (const auto &entry : tools) {
        auto *action = new QAction(QString::fromLatin1(entry.name), toolGroup);
        action->setCheckable(true);
        action->setChecked(entry.tool == TimelineWidget::Tool::Select);
        action->setShortcut(QKeySequence(QString::fromLatin1(entry.key)));
        action->setToolTip(QString("%1 (%2): %3").arg(entry.name, entry.key, entry.tip));
        const TimelineWidget::Tool tool = entry.tool;
        // m_timeline is created below; the lambda only runs after construction.
        connect(action, &QAction::triggered, this, [this, tool]() { m_timeline->setTool(tool); });
        addAction(action);
        auto *button = new QToolButton(timelinePanel);
        button->setObjectName("timelineToolButton");
        button->setDefaultAction(action);
        timelineTools->addWidget(button);
    }
    auto *titleAction = new QAction("Title", this);
    titleAction->setShortcut(QKeySequence("Ctrl+T"));
    titleAction->setToolTip("New title at the playhead (Ctrl+T)");
    connect(titleAction, &QAction::triggered, this, &MainWindow::createTitle);
    addAction(titleAction);
    auto *titleButton = new QToolButton(timelinePanel);
    titleButton->setObjectName("timelineTitleButton");
    titleButton->setDefaultAction(titleAction);
    timelineTools->addSpacing(12);
    timelineTools->addWidget(titleButton);
    auto *subtitleButton = new QPushButton("Subtitles");
    subtitleButton->setObjectName("timelineSubtitleButton");
    subtitleButton->setToolTip("Import an .srt file onto VIDEO 3");
    connect(subtitleButton, &QPushButton::clicked, this, &MainWindow::importSubtitles);
    timelineTools->addWidget(subtitleButton);
    timelineTools->addSpacing(12);
    timelineTools->addWidget(splitButton);
    timelineTools->addWidget(deleteButton);
    timelineTools->addSpacing(12);
    auto *zoomLabel = new QLabel("ZOOM", timelinePanel);
    zoomLabel->setObjectName("timelineZoomLabel");
    timelineTools->addWidget(zoomLabel);
    timelineTools->addWidget(zoomOutButton);
    timelineTools->addWidget(zoomResetButton);
    timelineTools->addWidget(zoomInButton);
    timelineTools->addSpacing(12);
    timelineTools->addWidget(timelineHint);
    timelineTools->addStretch();
    timelineLayout->addLayout(timelineTools);

    auto *scroll = new QScrollArea(timelinePanel);
    scroll->setWidgetResizable(true);
    scroll->setMinimumHeight(110);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_timeline = new TimelineWidget(scroll);
    scroll->setWidget(m_timeline);
    connect(zoomOutButton, &QPushButton::clicked, m_timeline, &TimelineWidget::zoomOut);
    connect(zoomResetButton, &QPushButton::clicked, m_timeline, &TimelineWidget::resetZoom);
    connect(zoomInButton, &QPushButton::clicked, m_timeline, &TimelineWidget::zoomIn);
    timelineLayout->addWidget(scroll, 1);
    timelineDock->setWidget(timelinePanel);
    addDockWidget(Qt::BottomDockWidgetArea, timelineDock);
    timelineDock->raise();

    auto *markerDock = new QDockWidget("Timeline Markers", this);
    markerDock->setObjectName("timelineMarkersDock");
    markerDock->setMinimumWidth(210);
    auto *markerList = new QListWidget(markerDock);
    markerList->setObjectName("timelineMarkerList");
    markerList->setToolTip("Double-click a marker to move the playhead to it; right-click to remove it");
    markerList->setContextMenuPolicy(Qt::CustomContextMenu);
    markerDock->setWidget(markerList);
    addDockWidget(Qt::RightDockWidgetArea, markerDock);
    // Keep the right-hand controls in one tabbed inspector stack, as in a
    // professional NLE: Inspector, Color, Effects, Clip Audio, Mixer and Markers.
    for (QDockWidget *panel : {colorDock, effectsDock, audioClipDock, mixerDock, markerDock})
        tabifyDockWidget(inspectorDock, panel);

    // The default editing workspace exposes the primary editing surfaces;
    // specialist tabs remain one click away in the Inspector stack.
    colorDock->hide();
    effectsDock->hide();
    audioClipDock->hide();
    mixerDock->hide();
    markerDock->hide();
    inspectorDock->show();
    inspectorDock->raise();

    const auto refreshMarkerList = [this, markerList]() {
        markerList->clear();
        const QJsonArray markers = m_timeline->markersToJson();
        for (const QJsonValue &value : markers) {
            const QJsonObject marker = value.toObject();
            const qint64 timeMs = static_cast<qint64>(marker.value("timeMs").toDouble());
            const qint64 totalSeconds = timeMs / 1000;
            const QString time = QString("%1:%2")
                .arg(totalSeconds / 60, 2, 10, QLatin1Char('0'))
                .arg(totalSeconds % 60, 2, 10, QLatin1Char('0'));
            auto *item = new QListWidgetItem(
                QString("%1   %2").arg(time, marker.value("label").toString()), markerList);
            item->setData(Qt::UserRole, timeMs);
            if (timeMs == m_timeline->playheadMs()) {
                item->setBackground(QColor("#49305f"));
                item->setForeground(QColor("#ffffff"));
            }
        }
    };
    connect(m_timeline, &TimelineWidget::markersChanged, this, refreshMarkerList);
    connect(m_timeline, &TimelineWidget::playheadChanged, this,
        [markerList](qint64 positionMs) {
            for (int i = 0; i < markerList->count(); ++i) {
                auto *item = markerList->item(i);
                const bool active = item->data(Qt::UserRole).toLongLong() == positionMs;
                item->setBackground(active ? QColor("#49305f") : QColor());
                item->setForeground(active ? QColor("#ffffff") : QColor());
            }
        });
    connect(markerList, &QListWidget::customContextMenuRequested, this,
        [this, markerList](const QPoint &position) {
            auto *item = markerList->itemAt(position);
            if (!item) return;
            QMenu menu(markerList);
            QAction *removeAction = menu.addAction("Remove Marker");
            if (menu.exec(markerList->mapToGlobal(position)) == removeAction) {
                const qint64 timeMs = item->data(Qt::UserRole).toLongLong();
                if (m_timeline->removeMarkerAtTime(timeMs))
                    statusBar()->showMessage("Timeline marker removed", 3000);
            }
        });
    connect(markerList, &QListWidget::itemDoubleClicked, this,
        [this](QListWidgetItem *item) {
            if (!item) return;
            m_timeline->setPlayheadMs(item->data(Qt::UserRole).toLongLong(), true);
        });
    refreshMarkerList();

    // Build a predictable three-column editing layout with the timeline below
    // the Program Monitor. Explicit splits prevent the top/left/bottom docks
    // from competing for the same space on 1024x768 displays.
    // Media and Program Monitor share the main editing region; Inspector
    // remains in the dedicated right dock area created above. Put Timeline
    // directly below the Program Monitor instead of splitting across areas.
    splitDockWidget(mediaDock, programMonitorDock, Qt::Horizontal);
    // Keep all three primary editing columns in one dock layout. Leaving the
    // Inspector in the separate right dock area creates a dead central strip
    // between the Program Monitor and Inspector on wide screens.
    splitDockWidget(programMonitorDock, inspectorDock, Qt::Horizontal);
    splitDockWidget(programMonitorDock, timelineDock, Qt::Vertical);

    // Allocate real working widths to the side panels; the monitor receives
    // the remaining width instead of allowing an empty central gap to grow.
    mediaDock->setMinimumWidth(245);
    inspectorDock->setMinimumWidth(380);
    resizeDocks({mediaDock, programMonitorDock, inspectorDock}, {285, 925, 390}, Qt::Horizontal);
    resizeDocks({programMonitorDock, timelineDock}, {330, 180}, Qt::Vertical);
    // Make every editor surface independently movable, floatable, closable and dockable.
    for (QDockWidget *dock : findChildren<QDockWidget *>()) {
        dock->setAllowedAreas(Qt::AllDockWidgetAreas);
        dock->setFeatures(QDockWidget::DockWidgetMovable
                          | QDockWidget::DockWidgetFloatable
                          | QDockWidget::DockWidgetClosable);
    }
    m_defaultWorkspaceState = saveState();
}

void MainWindow::selectMulticamAngle(int angle)
{
    const int selectedAngle = qBound(0, angle, 2);
    if (selectedAngle != m_multicamActiveAngle && m_sequencePlaying) {
        m_multicamPreviousAngle = m_multicamActiveAngle;
        m_multicamTransitionStartMs = m_sequencePositionMs;
    } else {
        m_multicamPreviousAngle = -1;
        m_multicamTransitionStartMs = -1;
    }

    m_multicamActiveAngle = selectedAngle;
    if (m_sequencePlaying) syncVideoTracks();
    else refreshPausedTimelinePreview();

    statusBar()->showMessage(
        QString("Multicam preview switched to Camera %1").arg(selectedAngle + 1), 2500);
}

void MainWindow::analyzeMulticamSynchronization()
{
    TimelineWidget::ClipInfo selected;
    if (!m_timeline || !m_timeline->selectedClipInfo(&selected)
        || !selected.nestedSequence || !selected.multicamSource) {
        QMessageBox::information(this, "Multicam synchronization",
            "Select a multicam source in the timeline first.");
        return;
    }

    const auto angles = TimelineWidget::analyzeMulticamSynchronization(
        selected.nestedClips);
    QStringList lines;
    int presentAngles = 0;
    for (int angle = 0; angle < angles.size(); ++angle) {
        const auto &info = angles.at(angle);
        if (!info.present) {
            lines.append(QString("Camera %1: no clips found").arg(angle + 1));
            continue;
        }
        ++presentAngles;
        lines.append(QString("Camera %1: first clip at %2 ms | offset +%3 ms | %4 clip(s)")
            .arg(angle + 1)
            .arg(info.firstStartMs)
            .arg(info.offsetMs)
            .arg(info.clipCount));
    }

    QString summary;
    if (presentAngles < 2) {
        summary = "Not enough camera angles are available to compare synchronization.";
    } else {
        qint64 largestOffset = 0;
        for (const auto &info : angles)
            if (info.present) largestOffset = qMax(largestOffset, info.offsetMs);
        summary = largestOffset == 0
            ? "All detected camera angles start at the same timeline position."
            : QString("The camera start positions differ by up to %1 ms. "
                      "This is a timing comparison, not automatic audio waveform sync.")
                  .arg(largestOffset);
    }
    QMessageBox::information(this, "Multicam synchronization",
        summary + "\n\n" + lines.join("\n"));
}

void MainWindow::synchronizeMulticamByAudio()
{
    TimelineWidget::ClipInfo selected;
    if (!m_timeline || !m_timeline->selectedClipInfo(&selected)
        || !selected.nestedSequence || !selected.multicamSource) {
        QMessageBox::information(this, "Synchronize multicam by audio",
            "Select a multicam source in the timeline first.");
        return;
    }

    const QString ffmpeg = KadrisTools::findFfmpegExecutable(QCoreApplication::applicationDirPath());
    if (ffmpeg.isEmpty()) {
        QMessageBox::warning(this, "Synchronize multicam by audio",
            "FFmpeg was not found. Place ffmpeg.exe beside the application, in ffmpeg\\bin or tools\\ffmpeg\\bin, or install it and add it to PATH.");
        return;
    }

    struct AudioReference {
        qint64 timelineStartMs = 0;
        QString path;
        qint64 sourceInMs = 0;
        qint64 durationMs = 0;
    };
    std::array<QVector<AudioReference>, 3> candidates;
    for (const QJsonValue &value : selected.nestedClips) {
        if (!value.isObject()) continue;
        const QJsonObject clip = value.toObject();
        const int track = clip.value("track").toInt(-1);
        const QString path = clip.value("path").toString();
        const qint64 start = qRound64(clip.value("timelineStartMs").toDouble(-1));
        const qint64 duration = qRound64(clip.value("durationMs").toDouble(0));
        if (track < 0 || track >= 3 || path.isEmpty()
            || !QFileInfo::exists(path) || duration < 1000)
            continue;
        candidates[track].append({
            start, path,
            qMax<qint64>(0, qRound64(clip.value("sourceInMs").toDouble(0))),
            duration
        });
    }

    int angleCount = 0;
    for (auto &angleCandidates : candidates) {
        std::stable_sort(angleCandidates.begin(), angleCandidates.end(),
            [](const AudioReference &a, const AudioReference &b) {
                return a.timelineStartMs < b.timelineStartMs;
            });
        if (!angleCandidates.isEmpty()) ++angleCount;
    }
    if (angleCount < 2) {
        QMessageBox::information(this, "Synchronize multicam by audio",
            "At least two camera angles with valid media clips are required.");
        return;
    }

    QProgressDialog progress("Searching camera clips for usable audio…",
        "Cancel", 0, angleCount, this);
    progress.setWindowTitle("Multicam Audio Synchronization");
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setValue(0);

    std::array<std::vector<float>, 3> samples;
    std::array<bool, 3> usableAudio = {false, false, false};
    std::array<qint64, 3> selectedAudioTimelineStarts = {0, 0, 0};
    constexpr int analysisSampleRate = 1000;
    int referenceTrack = -1;
    for (int track = 0; track < 3; ++track) {
        if (candidates[track].isEmpty()) continue;
        if (progress.wasCanceled()) return;

        QString lastDecodeError;
        for (const AudioReference &ref : candidates[track]) {
            if (progress.wasCanceled()) return;
            const qint64 decodeDuration = qMin<qint64>(12000, ref.durationMs);
            QProcess decoder;
            const QStringList args = {
                "-v", "error", "-ss",
                QString::number(static_cast<double>(ref.sourceInMs) / 1000.0, 'f', 3),
                "-i", ref.path, "-t",
                QString::number(static_cast<double>(decodeDuration) / 1000.0, 'f', 3),
                "-vn", "-ac", "1", "-ar", QString::number(analysisSampleRate),
                "-f", "f32le", "pipe:1"
            };
            decoder.start(ffmpeg, args);
            if (!decoder.waitForStarted(5000)) {
                decoder.kill();
                decoder.waitForFinished(1000);
                lastDecodeError = QString("FFmpeg could not start for %1").arg(QFileInfo(ref.path).fileName());
                continue;
            }

            // Keep the modal progress dialog responsive while FFmpeg decodes.
            // A cancel request terminates the current decoder immediately rather
            // than waiting for the full 30-second decode timeout.
            QElapsedTimer decodeTimer;
            decodeTimer.start();
            bool decodeTimedOut = false;
            while (decoder.state() != QProcess::NotRunning) {
                if (progress.wasCanceled()) {
                    decoder.kill();
                    decoder.waitForFinished(1000);
                    return;
                }
                if (decodeTimer.elapsed() >= 30000) {
                    decodeTimedOut = true;
                    decoder.kill();
                    decoder.waitForFinished(1000);
                    break;
                }
                decoder.waitForFinished(100);
                QApplication::processEvents();
            }
            if (decodeTimedOut) {
                lastDecodeError = QString("FFmpeg timed out while decoding %1")
                    .arg(QFileInfo(ref.path).fileName());
                continue;
            }

            const QByteArray pcm = decoder.readAllStandardOutput();
            if (decoder.exitStatus() != QProcess::NormalExit || decoder.exitCode() != 0
                || pcm.size() < 1000 * static_cast<int>(sizeof(float))
                || (pcm.size() % static_cast<int>(sizeof(float))) != 0) {
                lastDecodeError = QString::fromLocal8Bit(
                    decoder.readAllStandardError()).trimmed();
                continue;
            }

            const int count = pcm.size() / static_cast<int>(sizeof(float));
            samples[track].resize(static_cast<std::size_t>(count));
            std::memcpy(samples[track].data(), pcm.constData(),
                        static_cast<std::size_t>(pcm.size()));
            usableAudio[track] = true;
            selectedAudioTimelineStarts[track] = ref.timelineStartMs;
            if (referenceTrack < 0) referenceTrack = track;
            break;
        }

        if (!usableAudio[track]) {
            progress.close();
            QMessageBox::warning(this, "Synchronize multicam by audio",
                QString("No usable audio was found in any eligible clip on Camera %1.%2")
                    .arg(track + 1)
                    .arg(lastDecodeError.isEmpty() ? QString()
                        : "\n\nLast FFmpeg message: " + lastDecodeError));
            return;
        }
        progress.setValue(progress.value() + 1);
        QApplication::processEvents();
    }
    progress.close();

    if (referenceTrack < 0) return;
    const auto &reference = samples[referenceTrack];
    QVector<qint64> offsets(3, 0);
    QStringList report;
    report.append(QString("Reference: Camera %1").arg(referenceTrack + 1));
    for (int track = 0; track < 3; ++track) {
        if (track == referenceTrack || !usableAudio[track]) continue;
        const auto correlation = KadrisAudioSync::estimateOffset(
            reference, samples[track], analysisSampleRate, 5000, 0.30);
        if (!correlation.valid) {
            QMessageBox::warning(this, "Synchronize multicam by audio",
                QString("A reliable audio match could not be found for Camera %1. "
                        "No clips were moved. Try recordings with clearer shared audio.")
                    .arg(track + 1));
            return;
        }
        // Correlation compares decoded source segments, not their positions
        // in the nested timeline. Include selected clips' timeline starts so
        // later audio-bearing fallback clips are aligned correctly as well.
        // Positive correlation means the candidate event occurs later in decoded
        // audio, so compensate by moving that camera angle earlier.
        offsets[track] = KadrisAudioSync::timelineAdjustment(
            selectedAudioTimelineStarts[referenceTrack],
            selectedAudioTimelineStarts[track], correlation.offsetMs);
        report.append(QString("Camera %1: %2 ms adjustment (confidence %3%)")
            .arg(track + 1)
            .arg(offsets[track] > 0
                ? QString("+%1").arg(offsets[track]) : QString::number(offsets[track]))
            .arg(qRound(correlation.confidence * 100.0)));
    }

    const auto answer = QMessageBox::question(this, "Apply audio synchronization",
        "Audio correlation found these adjustments:\n\n" + report.join("\n")
        + "\n\nThe first clip with usable audio on each angle is analyzed. "
          "All clips on each camera angle will move together, preserving their spacing. "
          "Continue?",
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) return;
    if (m_timeline->alignSelectedMulticamByAudioOffsets(offsets)) {
        m_lastMulticamAudioSyncReport =
            QString("Last successful audio synchronization\n\n%1")
                .arg(report.join("\n"));
        m_lastMulticamAudioSyncAt = QDateTime::currentDateTime().toString(Qt::ISODateWithMs);
        statusBar()->showMessage("Multicam angles synchronized using audio correlation", 5000);
    } else {
        QMessageBox::information(this, "Synchronize multicam by audio",
            "No timeline changes were needed.");
    }
}

void MainWindow::showLastMulticamAudioSyncReport()
{
    if (m_lastMulticamAudioSyncReport.isEmpty()) {
        QMessageBox::information(this, "Multicam audio sync report",
            "No successful audio synchronization has been recorded in this session yet.");
        return;
    }
    QMessageBox::information(this, "Multicam audio sync report",
        m_lastMulticamAudioSyncReport
        + (m_lastMulticamAudioSyncAt.isEmpty() ? QString() : "\n\nRecorded: " + QDateTime::fromString(m_lastMulticamAudioSyncAt, Qt::ISODateWithMs).toLocalTime().toString("yyyy-MM-dd HH:mm"))
        + "\n\nThese values describe the last successful synchronization. "
          "They are not recalculated automatically after manual timeline edits.");
}

void MainWindow::alignMulticamAnglesByFirstClip()
{
    TimelineWidget::ClipInfo selected;
    if (!m_timeline || !m_timeline->selectedClipInfo(&selected)
        || !selected.nestedSequence || !selected.multicamSource) {
        QMessageBox::information(this, "Align multicam angles",
            "Select a multicam source in the timeline first.");
        return;
    }

    const auto analysis = TimelineWidget::analyzeMulticamSynchronization(
        selected.nestedClips);
    qint64 largestOffset = 0;
    int presentAngles = 0;
    for (const auto &angle : analysis) {
        if (!angle.present) continue;
        ++presentAngles;
        largestOffset = qMax(largestOffset, angle.offsetMs);
    }
    if (presentAngles < 2) {
        QMessageBox::information(this, "Align multicam angles",
            "At least two camera angles with clips are required.");
        return;
    }
    if (largestOffset == 0) {
        QMessageBox::information(this, "Align multicam angles",
            "The first clips of all detected camera angles are already aligned.");
        return;
    }

    const auto answer = QMessageBox::question(this, "Align multicam angles",
        QString("Move each camera angle so its first clip starts with the earliest "
                "camera angle?\n\nThe largest adjustment is %1 ms. "
                "This uses clip start positions only; it does not analyze audio "
                "waveforms or guarantee lip-sync.\n\nContinue?")
            .arg(largestOffset),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) return;

    if (m_timeline->alignSelectedMulticamByFirstClip())
        statusBar()->showMessage(
            "Multicam angles aligned by first clip start position", 4000);
}

void MainWindow::buildMenus()
{
    const QString uiLanguage = qApp->property("kadrisLanguage").toString();
    const auto uiText = [uiLanguage](const QString &source) {
        return KadrisLanguage::uiText(uiLanguage, source);
    };
    QMenu *settingsMenu = menuBar()->addMenu(uiText("&Settings"));
    QMenu *languageMenu = settingsMenu->addMenu(uiText("Language"));
    auto *languageGroup = new QActionGroup(this);
    languageGroup->setExclusive(true);

    QSettings languageSettings;
    const QString savedLanguage = languageSettings.value(
        "Preferences/Language", QStringLiteral("auto")).toString();
    const QString activeLanguage = KadrisLanguage::resolveLanguage(
        savedLanguage, KadrisLanguage::systemLanguage());

    const auto addLanguageAction = [this, languageMenu, languageGroup,
                                    activeLanguage](const QString &label,
                                                    const QString &value) {
        auto *action = languageMenu->addAction(label);
        action->setCheckable(true);
        action->setData(value);
        action->setChecked(value == activeLanguage
            && (value != QStringLiteral("auto")
                || KadrisLanguage::systemLanguage() == activeLanguage));
        languageGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, value]() {
            QSettings settings;
            settings.setValue("Preferences/Language", value);
            const QString resolved = KadrisLanguage::resolveLanguage(
                value, KadrisLanguage::systemLanguage());
            qApp->setProperty("kadrisLanguage", resolved);
            applyLanguageToWidgetTree(this, resolved);
            QTimer::singleShot(0, this, [this]() {
                menuBar()->clear();
                buildMenus();
            });
            statusBar()->showMessage(
                resolved == QStringLiteral("nl")
                    ? QStringLiteral("Taalvoorkeur opgeslagen. De taal is direct gewijzigd.")
                    : QStringLiteral("Language preference saved. The interface language changed immediately."),
                5000);
        });
    };
    addLanguageAction(uiText("Follow Windows language"), "auto");
    addLanguageAction(uiText("Nederlands"), "nl");
    addLanguageAction(uiText("English"), "en");

    QMenu *multicamMenu = menuBar()->addMenu(uiText("&Multicam"));
    for (int angle = 0; angle < 3; ++angle) {
        auto *angleAction = multicamMenu->addAction(
            uiText("Switch to Camera %1").arg(angle + 1));
        angleAction->setShortcut(QKeySequence(
            QString("Ctrl+Alt+%1").arg(angle + 1)));
        angleAction->setShortcutContext(Qt::ApplicationShortcut);
        angleAction->setStatusTip(
            uiText("Use camera angle %1 for active multicamera sources").arg(angle + 1));
        connect(angleAction, &QAction::triggered, this, [this, angle]() {
            selectMulticamAngle(angle);
        });
    }

    multicamMenu->addSeparator();
    auto *syncAnalysisAction = multicamMenu->addAction(uiText("Analyze Synchronization..."));
    syncAnalysisAction->setStatusTip(
        "Compare the start positions of clips in the selected multicam source");
    connect(syncAnalysisAction, &QAction::triggered,
            this, &MainWindow::analyzeMulticamSynchronization);
    auto *alignAnglesAction = multicamMenu->addAction(
        uiText("Align Angles by First Clip..."));
    alignAnglesAction->setStatusTip(
        "Shift camera angles so their earliest clips share the same start position");
    connect(alignAnglesAction, &QAction::triggered,
            this, &MainWindow::alignMulticamAnglesByFirstClip);
    auto *audioSyncAction = multicamMenu->addAction(uiText("Synchronize by Audio..."));
    audioSyncAction->setStatusTip(
        "Analyze audio from the first clip on each camera angle and align the waveforms");
    connect(audioSyncAction, &QAction::triggered,
            this, &MainWindow::synchronizeMulticamByAudio);
    auto *syncReportAction = multicamMenu->addAction(uiText("Last Audio Sync Report..."));
    syncReportAction->setStatusTip(
        "Show the adjustments and confidence values from the last successful audio sync");
    connect(syncReportAction, &QAction::triggered,
            this, &MainWindow::showLastMulticamAudioSyncReport);

    QMenu *file = menuBar()->addMenu(uiText("&File"));
    auto *newAction = file->addAction(uiText("&New Project"));
    newAction->setShortcut(QKeySequence::New);
    connect(newAction, &QAction::triggered, this, &MainWindow::newProject);
    auto *openAction = file->addAction(uiText("&Open Project..."));
    openAction->setShortcut(QKeySequence::Open);
    connect(openAction, &QAction::triggered, this, &MainWindow::openProject);
    auto *welcomeAction = file->addAction(uiText("Welcome Screen..."));
    connect(welcomeAction, &QAction::triggered, this, &MainWindow::showWelcomeScreen);
    file->addSeparator();
    auto *saveAction = file->addAction(uiText("&Save Project"));
    saveAction->setShortcut(QKeySequence::Save);
    connect(saveAction, &QAction::triggered, this, &MainWindow::saveProject);
    auto *saveAsAction = file->addAction(uiText("Save Project &As..."));
    saveAsAction->setShortcut(QKeySequence::SaveAs);
    connect(saveAsAction, &QAction::triggered, this, &MainWindow::saveProjectAs);
    auto *recoveryAction = file->addAction(uiText("Recovery Center..."));
    connect(recoveryAction, &QAction::triggered, this, &MainWindow::openRecoveryCenter);
    file->addSeparator();
    auto *exportAction = file->addAction(uiText("Export Video..."));
    exportAction->setShortcut(QKeySequence("Ctrl+Shift+E"));
    exportAction->setStatusTip("Render the current timeline to an MP4 video");
    connect(exportAction, &QAction::triggered, this, &MainWindow::exportVideo);
    auto *exportQueueAction = file->addAction(uiText("Export Queue..."));
    exportQueueAction->setStatusTip(uiText("Manage queued export destinations and recover pending jobs"));
    connect(exportQueueAction, &QAction::triggered, this, &MainWindow::openExportQueue);
    auto *cancelQueueAction = file->addAction(uiText("Cancel Active Queue Export"));
    cancelQueueAction->setStatusTip(uiText("Stop the currently rendering queued export"));
    connect(cancelQueueAction, &QAction::triggered, this, [this, uiText]() {
        if (m_exportQueueRunner && m_exportQueueRunner->isRunning())
            m_exportQueueRunner->cancel();
        else
            statusBar()->showMessage(uiText("No queued export is currently running"), 4000);
    });
    file->addSeparator();
    auto *exitAction = file->addAction(uiText("E&xit"));
    exitAction->setShortcut(QKeySequence::Quit);
    connect(exitAction, &QAction::triggered, this, [this]() { close(); });

    QMenu *edit = menuBar()->addMenu(uiText("&Edit"));
    auto *undoAction = edit->addAction(uiText("Undo"));
    undoAction->setShortcut(QKeySequence::Undo);
    undoAction->setShortcutContext(Qt::ApplicationShortcut);
    undoAction->setStatusTip("Undo the last timeline or Inspector change");
    connect(undoAction, &QAction::triggered, this, &MainWindow::undoTimelineEdit);
    auto *redoAction = edit->addAction(uiText("Redo"));
    redoAction->setShortcuts({QKeySequence("Ctrl+Shift+Z"), QKeySequence("Ctrl+Y")});
    redoAction->setShortcutContext(Qt::ApplicationShortcut);
    redoAction->setStatusTip("Redo the last undone timeline or Inspector change");
    connect(redoAction, &QAction::triggered, this, &MainWindow::redoTimelineEdit);
    edit->addSeparator();
    auto *snappingAction = edit->addAction(uiText("Timeline Snapping"));
    snappingAction->setCheckable(true);
    snappingAction->setChecked(m_timeline->isSnappingEnabled());
    snappingAction->setShortcut(QKeySequence("S"));
    snappingAction->setShortcutContext(Qt::ApplicationShortcut);
    snappingAction->setStatusTip("Toggle magnetic snapping to clip edges and sequence markers");
    connect(snappingAction, &QAction::toggled, m_timeline,
            &TimelineWidget::setSnappingEnabled);

    // Dedicated Clip menu: keep common clip-level operations separate from
    // sequence-wide commands, as expected in a professional NLE workflow.
    QMenu *clip = menuBar()->addMenu(uiText("&Clip"));
    auto *splitClipAction = clip->addAction(uiText("Split Selected Clip at Playhead"));
    splitClipAction->setStatusTip("Split the selected clip at the current playhead position");
    connect(splitClipAction, &QAction::triggered, this, [this]() {
        if (!m_timeline->splitSelectedClipAtPlayhead())
            statusBar()->showMessage("Move the playhead inside a selected clip on an unlocked track", 4000);
        else
            statusBar()->showMessage("Selected clip split at the playhead", 3000);
    });
    auto *deleteClipAction = clip->addAction(uiText("Delete Selected Clip"));
    deleteClipAction->setStatusTip("Remove the selected clip without moving other clips");
    connect(deleteClipAction, &QAction::triggered, this, [this]() {
        if (!m_timeline->deleteSelectedClip())
            statusBar()->showMessage("Select a clip on an unlocked track to delete", 3500);
        else
            statusBar()->showMessage("Selected clip deleted", 3000);
    });
    clip->addSeparator();
    auto *nudgeLeftAction = clip->addAction(uiText("Nudge Clip Left by One Frame"));
    nudgeLeftAction->setShortcut(QKeySequence("Alt+Left"));
    nudgeLeftAction->setShortcutContext(Qt::ApplicationShortcut);
    nudgeLeftAction->setStatusTip("Move the selected clip one frame earlier without changing its duration");
    connect(nudgeLeftAction, &QAction::triggered, this, [this]() {
        if (!m_timeline->nudgeSelectedClip(-1))
            statusBar()->showMessage("Select a clip on an unlocked track to move", 3000);
        else
            statusBar()->showMessage("Clip moved left by one frame", 2500);
    });
    auto *nudgeRightAction = clip->addAction(uiText("Nudge Clip Right by One Frame"));
    nudgeRightAction->setShortcut(QKeySequence("Alt+Right"));
    nudgeRightAction->setShortcutContext(Qt::ApplicationShortcut);
    nudgeRightAction->setStatusTip("Move the selected clip one frame later without changing its duration");
    connect(nudgeRightAction, &QAction::triggered, this, [this]() {
        if (!m_timeline->nudgeSelectedClip(1))
            statusBar()->showMessage("Select a clip on an unlocked track to move", 3000);
        else
            statusBar()->showMessage("Clip moved right by one frame", 2500);
    });
    clip->addSeparator();
    auto *slipAction = clip->addAction(uiText("Slip Selected Clip..."));
    slipAction->setStatusTip("Change the source in-point while keeping the clip in the same timeline position");
    connect(slipAction, &QAction::triggered, this, [this]() {
        TimelineWidget::ClipInfo selected;
        if (!m_timeline->selectedClipInfo(&selected)) {
            statusBar()->showMessage("Select a clip to slip", 3000);
            return;
        }
        bool accepted = false;
        const int frames = QInputDialog::getInt(this, "Slip Clip",
            "Adjust source position by frames (negative = earlier):", 1,
            -10000, 10000, 1, &accepted);
        if (!accepted || frames == 0) return;
        const qint64 deltaMs = qRound64(
            static_cast<double>(frames) * 1000.0 * m_timeline->frameRateDenominator()
            / m_timeline->frameRateNumerator());
        if (!m_timeline->slipClip(selected.id, deltaMs))
            statusBar()->showMessage("Slip could not be applied; check the clip's available source media", 4500);
        else
            statusBar()->showMessage("Clip source position adjusted; timeline position unchanged", 3500);
    });
    auto *slideAction = clip->addAction(uiText("Slide Selected Clip..."));
    slideAction->setStatusTip("Move a clip between its adjacent clips while preserving the surrounding edit points");
    connect(slideAction, &QAction::triggered, this, [this]() {
        TimelineWidget::ClipInfo selected;
        if (!m_timeline->selectedClipInfo(&selected)) {
            statusBar()->showMessage("Select a clip to slide", 3000);
            return;
        }
        bool accepted = false;
        const int frames = QInputDialog::getInt(this, "Slide Clip",
            "Move clip by frames (negative = earlier):", 1,
            -10000, 10000, 1, &accepted);
        if (!accepted || frames == 0) return;
        const qint64 deltaMs = qRound64(
            static_cast<double>(frames) * 1000.0 * m_timeline->frameRateDenominator()
            / m_timeline->frameRateNumerator());
        if (!m_timeline->slideClip(selected.id, deltaMs))
            statusBar()->showMessage("Slide requires an unlocked clip with adjacent clips and sufficient media handles", 5000);
        else
            statusBar()->showMessage("Clip slid; adjacent edit points were preserved", 3500);
    });


    auto *rateStretchAction = clip->addAction(uiText("Rate Stretch Selected Clip..."));
    rateStretchAction->setStatusTip("Change clip duration by adjusting playback speed while preserving its source range");
    connect(rateStretchAction, &QAction::triggered, this, [this]() {
        TimelineWidget::ClipInfo selected;
        if (!m_timeline->selectedClipInfo(&selected)) {
            statusBar()->showMessage("Select a clip to rate-stretch", 3000);
            return;
        }
        const double frameMs = 1000.0 * m_timeline->frameRateDenominator()
            / m_timeline->frameRateNumerator();
        const int currentFrames = qMax(1, qRound(static_cast<double>(selected.durationMs) / frameMs));
        bool accepted = false;
        const int newFrames = QInputDialog::getInt(this, "Rate Stretch Clip",
            QString("New clip duration in frames (current: %1). Playback speed is adjusted; source range stays the same:")
                .arg(currentFrames),
            currentFrames, 1, 1000000, 1, &accepted);
        if (!accepted || newFrames == currentFrames) return;
        const qint64 newDurationMs = qRound64(static_cast<double>(newFrames) * frameMs);
        if (!m_timeline->rateStretchClip(selected.id, newDurationMs)) {
            statusBar()->showMessage(
                "Rate stretch unavailable: check track lock, source handles, and supported 25% to 400% speed range",
                5000);
        } else {
            statusBar()->showMessage(
                QString("Clip duration changed to %1 frames; playback speed adjusted").arg(newFrames),
                3500);
        }
    });


    auto *rollEditAction = clip->addAction(uiText("Roll Edit Selected Cut..."));
    rollEditAction->setStatusTip("Move the edit point between two adjacent clips without changing the total sequence duration");
    connect(rollEditAction, &QAction::triggered, this, [this]() {
        TimelineWidget::ClipInfo selected;
        if (!m_timeline->selectedClipInfo(&selected)) {
            statusBar()->showMessage("Select the outgoing clip before the cut you want to roll", 3500);
            return;
        }
        bool accepted = false;
        const int frames = QInputDialog::getInt(this, "Roll Edit",
            "Move the shared edit point by frames (positive = later):", 1,
            -10000, 10000, 1, &accepted);
        if (!accepted || frames == 0) return;
        const qint64 deltaMs = qRound64(
            static_cast<double>(frames) * 1000.0 * m_timeline->frameRateDenominator()
            / m_timeline->frameRateNumerator());
        if (!m_timeline->rollEditClip(selected.id, deltaMs))
            statusBar()->showMessage("Roll edit unavailable: select an adjacent clip pair on the same unlocked track with enough source handles", 5000);
        else
            statusBar()->showMessage("Shared edit point rolled; sequence duration preserved", 3500);
    });



    auto *trimInAction = clip->addAction(uiText("Trim In Point..."));
    trimInAction->setStatusTip("Move the selected clip's in point while keeping its out point fixed");
    connect(trimInAction, &QAction::triggered, this, [this]() {
        TimelineWidget::ClipInfo selected;
        if (!m_timeline->selectedClipInfo(&selected)) {
            statusBar()->showMessage("Select a clip to trim its in point", 3000);
            return;
        }
        const double frameMs = 1000.0 * m_timeline->frameRateDenominator()
            / m_timeline->frameRateNumerator();
        bool accepted = false;
        const int frames = QInputDialog::getInt(this, "Trim In Point",
            "Move the in point by frames (positive = later, negative = earlier):",
            1, -100000, 100000, 1, &accepted);
        if (!accepted || frames == 0) return;
        if (!m_timeline->trimClipIn(selected.id, qRound64(frames * frameMs)))
            statusBar()->showMessage("Trim In unavailable: check source handles, minimum clip length, and track lock", 4500);
        else statusBar()->showMessage("Clip in point updated; out point preserved", 3000);
    });
    auto *trimOutAction = clip->addAction(uiText("Trim Out Point..."));
    trimOutAction->setStatusTip("Move the selected clip's out point while keeping its in point fixed");
    connect(trimOutAction, &QAction::triggered, this, [this]() {
        TimelineWidget::ClipInfo selected;
        if (!m_timeline->selectedClipInfo(&selected)) {
            statusBar()->showMessage("Select a clip to trim its out point", 3000);
            return;
        }
        const double frameMs = 1000.0 * m_timeline->frameRateDenominator()
            / m_timeline->frameRateNumerator();
        bool accepted = false;
        const int frames = QInputDialog::getInt(this, "Trim Out Point",
            "Move the out point by frames (positive = later, negative = earlier):",
            1, -100000, 100000, 1, &accepted);
        if (!accepted || frames == 0) return;
        if (!m_timeline->trimClipOut(selected.id, qRound64(frames * frameMs)))
            statusBar()->showMessage("Trim Out unavailable: check source handles, minimum clip length, and track lock", 4500);
        else statusBar()->showMessage("Clip out point updated; in point preserved", 3000);
    });

    auto *rippleTrimAction = clip->addAction(uiText("Ripple Trim Selected Clip..."));
    rippleTrimAction->setStatusTip("Change the selected clip duration and move following clips on the edited and sync-locked tracks");
    connect(rippleTrimAction, &QAction::triggered, this, [this]() {
        TimelineWidget::ClipInfo selected;
        if (!m_timeline->selectedClipInfo(&selected)) {
            statusBar()->showMessage("Select a clip to ripple trim", 3000);
            return;
        }
        const double frameMs = 1000.0 * m_timeline->frameRateDenominator()
            / m_timeline->frameRateNumerator();
        const int currentFrames = qMax(1, qRound(static_cast<double>(selected.durationMs) / frameMs));
        bool accepted = false;
        const int deltaFrames = QInputDialog::getInt(this, "Ripple Trim",
            QString("Change clip duration by frames (positive = extend, negative = shorten; current: %1):")
                .arg(currentFrames), 1, -100000, 100000, 1, &accepted);
        if (!accepted || deltaFrames == 0) return;
        const qint64 deltaMs = qRound64(static_cast<double>(deltaFrames) * frameMs);
        if (!m_timeline->rippleTrimClip(selected.id, deltaMs))
            statusBar()->showMessage("Ripple trim unavailable: check source media, track locks, and sync-locked tracks", 5000);
        else
            statusBar()->showMessage("Ripple trim applied; following clips moved to preserve the edit", 3500);
    });


    QMenu *view = menuBar()->addMenu(uiText("&View"));
    auto *zoomInAction = view->addAction(uiText("Zoom Timeline In"));
    zoomInAction->setShortcut(QKeySequence("Ctrl++"));
    connect(zoomInAction, &QAction::triggered, m_timeline, &TimelineWidget::zoomIn);
    auto *zoomOutAction = view->addAction(uiText("Zoom Timeline Out"));
    zoomOutAction->setShortcut(QKeySequence("Ctrl+-"));
    connect(zoomOutAction, &QAction::triggered, m_timeline, &TimelineWidget::zoomOut);
    auto *zoomResetAction = view->addAction(uiText("Reset Timeline Zoom"));
    zoomResetAction->setShortcut(QKeySequence("Ctrl+0"));
    connect(zoomResetAction, &QAction::triggered, m_timeline, &TimelineWidget::resetZoom);

    auto *focusTimelineAction = view->addAction(uiText("Focus Timeline"));
    focusTimelineAction->setCheckable(true);
    focusTimelineAction->setShortcut(QKeySequence("Ctrl+Shift+T"));
    focusTimelineAction->setShortcutContext(Qt::ApplicationShortcut);
    auto focusLayoutState = std::make_shared<QByteArray>();
    connect(focusTimelineAction, &QAction::toggled, this,
        [this, focusTimelineAction, focusLayoutState](bool focused) {
            if (focused) {
                *focusLayoutState = saveState(1);
                for (const char *name : {"mediaDock", "inspectorDock", "colorDock", "effectsDock",
                                         "audioClipDock", "audioMixerDock", "timelineMarkersDock"}) {
                    if (auto *dock = findChild<QDockWidget *>(QString::fromLatin1(name)))
                        dock->hide();
                }
                if (auto *timeline = findChild<QDockWidget *>("timelineDock")) {
                    timeline->show();
                    timeline->raise();
                }
                statusBar()->showMessage(
                    "Timeline focus — press Ctrl+Shift+T to restore your workspace", 4000);
                return;
            }
            if (!focusLayoutState->isEmpty() && !restoreState(*focusLayoutState, 1)) {
                statusBar()->showMessage(
                    "Previous workspace could not be restored; use View > Workspaces > Reset Panels",
                    5000);
            } else {
                statusBar()->showMessage("Previous workspace restored", 3000);
            }
            focusLayoutState->clear();
        });

    view->addSeparator();
    QMenu *workspace = view->addMenu(uiText("Workspaces"));
    auto *editingWorkspace = workspace->addAction(uiText("Editing"));
    editingWorkspace->setShortcut(QKeySequence("Ctrl+Alt+1"));
    editingWorkspace->setShortcutContext(Qt::ApplicationShortcut);
    auto *effectsWorkspace = workspace->addAction(uiText("Effects"));
    effectsWorkspace->setShortcut(QKeySequence("Ctrl+Alt+2"));
    effectsWorkspace->setShortcutContext(Qt::ApplicationShortcut);
    auto *colorWorkspace = workspace->addAction(uiText("Color"));
    colorWorkspace->setShortcut(QKeySequence("Ctrl+Alt+3"));
    colorWorkspace->setShortcutContext(Qt::ApplicationShortcut);
    auto *audioWorkspace = workspace->addAction(uiText("Audio"));
    audioWorkspace->setShortcut(QKeySequence("Ctrl+Alt+4"));
    audioWorkspace->setShortcutContext(Qt::ApplicationShortcut);
    auto *workspaceGroup = new QActionGroup(this);
    workspaceGroup->setExclusive(true);
    for (QAction *action : {editingWorkspace, effectsWorkspace, colorWorkspace, audioWorkspace}) {
        action->setCheckable(true);
        workspaceGroup->addAction(action);
    }
    editingWorkspace->setChecked(true);
    auto *exportWorkspace = workspace->addAction(uiText("Export"));
    exportWorkspace->setCheckable(true);
    workspaceGroup->addAction(exportWorkspace);
    exportWorkspace->setShortcut(QKeySequence("Ctrl+Alt+5"));
    exportWorkspace->setShortcutContext(Qt::ApplicationShortcut);
    exportWorkspace->setStatusTip(uiText("Open the video export settings"));
    auto *resetWorkspace = workspace->addAction(uiText("Reset Panels"));
    workspace->addSeparator();
    auto *saveCustomWorkspace = workspace->addAction(uiText("Save Current Workspace..."));
    auto *savedWorkspaceMenu = workspace->addMenu(uiText("Saved Workspaces"));

    connect(saveCustomWorkspace, &QAction::triggered, this, [this]() {
        bool accepted = false;
        const QString name = QInputDialog::getText(
            this, "Save Workspace", "Workspace name:", QLineEdit::Normal,
            QString(), &accepted).trimmed();
        if (!accepted || name.isEmpty()) return;
        QSettings settings;
        QVariantMap layouts = settings.value("Workspace/CustomLayouts").toMap();
        if (layouts.contains(name)
            && QMessageBox::question(this, "Replace Workspace",
                QString("A workspace named '%1' already exists. Replace it?").arg(name),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
        layouts.insert(name, saveState(1));
        settings.setValue("Workspace/CustomLayouts", layouts);
        settings.sync();
        if (settings.status() == QSettings::NoError)
            statusBar()->showMessage(QString("Workspace '%1' saved").arg(name), 3500);
        else
            statusBar()->showMessage("Workspace could not be saved", 5000);
    });

    auto *exportSavedWorkspace = workspace->addAction(uiText("Export Saved Workspace..."));
    connect(exportSavedWorkspace, &QAction::triggered, this, [this]() {
        QSettings settings;
        const QVariantMap layouts = settings.value("Workspace/CustomLayouts").toMap();
        if (layouts.isEmpty()) {
            statusBar()->showMessage("There are no saved workspaces to export", 3500);
            return;
        }
        bool accepted = false;
        const QString name = QInputDialog::getItem(
            this, "Export Workspace", "Choose a workspace to export:",
            layouts.keys(), 0, false, &accepted);
        if (!accepted || name.isEmpty()) return;
        const QByteArray state = layouts.value(name).toByteArray();
        if (state.isEmpty()) {
            QMessageBox::warning(this, "Export Workspace",
                "The selected workspace has no layout data.");
            return;
        }
        const QString path = QFileDialog::getSaveFileName(
            this, "Export Workspace", name + ".kws",
            "KadrisStudio Workspace (*.kws)");
        if (path.isEmpty()) return;
        QJsonObject document;
        document.insert("format", "kadrisstudio-workspace");
        document.insert("version", 1);
        document.insert("name", name);
        document.insert("layout", QString::fromLatin1(state.toBase64()));
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly)
            || file.write(QJsonDocument(document).toJson(QJsonDocument::Indented)) < 0
            || !file.commit()) {
            QMessageBox::warning(this, "Export Workspace",
                "The workspace file could not be written.");
            return;
        }
        statusBar()->showMessage(QString("Workspace '%1' exported").arg(name), 3500);
    });

    auto *importSavedWorkspace = workspace->addAction(uiText("Import Workspace..."));
    connect(importSavedWorkspace, &QAction::triggered, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this, "Import Workspace", QString(),
            "KadrisStudio Workspace (*.kws);;JSON Files (*.json)");
        if (path.isEmpty()) return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            QMessageBox::warning(this, "Import Workspace",
                "The selected workspace file could not be opened.");
            return;
        }
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            QMessageBox::warning(this, "Import Workspace",
                "This is not a valid KadrisStudio workspace file.");
            return;
        }
        const QJsonObject object = document.object();
        if (object.value("format").toString() != "kadrisstudio-workspace"
            || object.value("version").toInt() != 1
            || !object.value("name").isString()
            || !object.value("layout").isString()) {
            QMessageBox::warning(this, "Import Workspace",
                "The workspace format or version is not supported.");
            return;
        }
        const QString name = object.value("name").toString().trimmed();
        const QByteArray encoded = object.value("layout").toString().toLatin1();
        const QByteArray state = QByteArray::fromBase64(encoded);
        if (name.isEmpty() || encoded.isEmpty() || state.isEmpty()
            || state.toBase64() != encoded) {
            QMessageBox::warning(this, "Import Workspace",
                "The workspace file contains invalid or incomplete layout data.");
            return;
        }
        QSettings settings;
        QVariantMap layouts = settings.value("Workspace/CustomLayouts").toMap();
        if (layouts.contains(name)
            && QMessageBox::question(this, "Replace Workspace",
                QString("A workspace named '%1' already exists. Replace it?").arg(name),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
        layouts.insert(name, state);
        settings.setValue("Workspace/CustomLayouts", layouts);
        settings.sync();
        if (settings.status() != QSettings::NoError) {
            QMessageBox::warning(this, "Import Workspace",
                "The workspace was read but could not be saved to your settings.");
            return;
        }
        statusBar()->showMessage(QString("Workspace '%1' imported").arg(name), 3500);
    });

    auto *renameSavedWorkspace = workspace->addAction(uiText("Rename Saved Workspace..."));
    connect(renameSavedWorkspace, &QAction::triggered, this, [this]() {
        QSettings settings;
        QVariantMap layouts = settings.value("Workspace/CustomLayouts").toMap();
        if (layouts.isEmpty()) {
            statusBar()->showMessage("There are no saved workspaces to rename", 3500);
            return;
        }
        const QStringList names = layouts.keys();
        bool accepted = false;
        const QString oldName = QInputDialog::getItem(
            this, "Rename Workspace", "Choose a saved workspace:", names,
            0, false, &accepted);
        if (!accepted || oldName.isEmpty()) return;
        const QString newName = QInputDialog::getText(
            this, "Rename Workspace", "New workspace name:",
            QLineEdit::Normal, oldName, &accepted).trimmed();
        if (!accepted || newName.isEmpty() || newName == oldName) return;
        if (layouts.contains(newName)) {
            QMessageBox::warning(this, "Rename Workspace",
                QString("A workspace named '%1' already exists.").arg(newName));
            return;
        }
        const QVariant savedLayout = layouts.value(oldName);
        layouts.remove(oldName);
        layouts.insert(newName, savedLayout);
        settings.setValue("Workspace/CustomLayouts", layouts);
        settings.sync();
        statusBar()->showMessage(settings.status() == QSettings::NoError
            ? QString("Workspace renamed to '%1'").arg(newName)
            : "Workspace could not be renamed", 4000);
    });

    auto *deleteSavedWorkspace = workspace->addAction(uiText("Delete Saved Workspace..."));
    connect(deleteSavedWorkspace, &QAction::triggered, this, [this]() {
        QSettings settings;
        QVariantMap layouts = settings.value("Workspace/CustomLayouts").toMap();
        if (layouts.isEmpty()) {
            statusBar()->showMessage("There are no saved workspaces to delete", 3500);
            return;
        }
        QStringList names = layouts.keys();
        bool accepted = false;
        const QString name = QInputDialog::getItem(
            this, "Delete Workspace", "Choose a saved workspace:", names,
            0, false, &accepted);
        if (!accepted || name.isEmpty()) return;
        if (QMessageBox::question(this, "Delete Workspace",
                QString("Permanently delete the workspace '%1'?").arg(name),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
        layouts.remove(name);
        settings.setValue("Workspace/CustomLayouts", layouts);
        settings.sync();
        statusBar()->showMessage(settings.status() == QSettings::NoError
            ? QString("Workspace '%1' deleted").arg(name)
            : "Workspace could not be deleted", 4000);
    });

    connect(savedWorkspaceMenu, &QMenu::aboutToShow, this, [this, savedWorkspaceMenu, uiText]() {
        savedWorkspaceMenu->clear();
        QSettings settings;
        const QVariantMap layouts = settings.value("Workspace/CustomLayouts").toMap();
        if (layouts.isEmpty()) {
            auto *empty = savedWorkspaceMenu->addAction(uiText("No saved workspaces"));
            empty->setEnabled(false);
            return;
        }
        for (auto it = layouts.cbegin(); it != layouts.cend(); ++it) {
            const QString name = it.key();
            const QByteArray state = it.value().toByteArray();
            auto *action = savedWorkspaceMenu->addAction(name);
            connect(action, &QAction::triggered, this, [this, name, state]() {
                if (!restoreState(state, 1)) {
                    statusBar()->showMessage(
                        QString("Workspace '%1' could not be restored").arg(name), 5000);
                    return;
                }
                statusBar()->showMessage(QString("Workspace '%1' restored").arg(name), 3000);
            });
        }
    });

    auto showDock = [this](const char *name, bool visible) {
        if (auto *dock = findChild<QDockWidget *>(QString::fromLatin1(name)))
            dock->setVisible(visible);
    };
    connect(editingWorkspace, &QAction::triggered, this, [this, showDock]() {
        // Restore the exact dock topology captured after the default editor
        // layout was assembled. Re-splitting individual docks here can create
        // a second horizontal row and squeeze the Program Monitor.
        if (!restoreState(m_defaultWorkspaceState, 1)) {
            statusBar()->showMessage(
                "Default editing workspace could not be restored", 5000);
            return;
        }
        showDock("mediaDock", true);
        showDock("programMonitorDock", true);
        showDock("inspectorDock", true);
        showDock("audioMixerDock", false);
        showDock("timelineDock", true);
        showDock("timelineMarkersDock", false);
        showDock("colorDock", false);
        showDock("effectsDock", false);
        showDock("audioClipDock", false);
        if (auto *inspector = findChild<QDockWidget *>("inspectorDock"))
            inspector->raise();
        statusBar()->showMessage("Editing workspace restored", 2500);
    });
    connect(effectsWorkspace, &QAction::triggered, this, [this, showDock]() {
        // Keep the project bin available while browsing and applying effects.
        showDock("mediaDock", true);
        showDock("inspectorDock", false);
        showDock("colorDock", false);
        showDock("effectsDock", true);
        showDock("audioClipDock", false);
        showDock("audioMixerDock", false);
        showDock("timelineDock", true);
        showDock("timelineMarkersDock", false);
        if (auto *effects = findChild<QDockWidget *>("effectsDock"))
            effects->raise();
        if (m_selectedTimelineClipId < 0)
            statusBar()->showMessage("Effects workspace - select a video clip to edit Blur, Sharpen, Vignette, Opacity and Blend Mode", 5500);
        else
            statusBar()->showMessage("Effects workspace - adjustments apply to the selected video clip", 3500);
    });
    connect(colorWorkspace, &QAction::triggered, this, [this, showDock]() {
        showDock("mediaDock", true);
        showDock("inspectorDock", false);
        showDock("colorDock", true);
        showDock("effectsDock", false);
        showDock("audioClipDock", false);
        showDock("audioMixerDock", false);
        showDock("timelineDock", true);
        showDock("timelineMarkersDock", true);
        if (auto *media = findChild<QDockWidget *>("mediaDock"))
            media->raise();
        if (auto *color = findChild<QDockWidget *>("colorDock"))
            color->raise();
        statusBar()->showMessage("Color workspace", 2500);
    });
    connect(audioWorkspace, &QAction::triggered, this, [this, showDock]() {
        showDock("mediaDock", true);
        showDock("inspectorDock", false);
        showDock("colorDock", false);
        showDock("effectsDock", false);
        showDock("audioClipDock", true);
        showDock("audioMixerDock", true);
        showDock("timelineDock", true);
        showDock("timelineMarkersDock", false);
        if (auto *mixer = findChild<QDockWidget *>("audioMixerDock"))
            mixer->raise();
        statusBar()->showMessage("Audio workspace", 2500);
    });
    connect(exportWorkspace, &QAction::triggered, exportAction, &QAction::trigger);
    connect(resetWorkspace, &QAction::triggered, this, [this]() {
        if (m_defaultWorkspaceState.isEmpty() || !restoreState(m_defaultWorkspaceState)) {
            statusBar()->showMessage("The default panel layout could not be restored", 5000);
            return;
        }
        statusBar()->showMessage("Default panel layout restored", 3000);
    });

    QMenu *windowMenu = menuBar()->addMenu(uiText("&Window"));
    auto *resetWorkspaceAction = windowMenu->addAction(uiText("Reset Workspace Layout"));
    resetWorkspaceAction->setShortcut(QKeySequence("Ctrl+Alt+0"));
    resetWorkspaceAction->setStatusTip(uiText("Restore the default Media, Monitor, Inspector and Timeline panel layout"));
    connect(resetWorkspaceAction, &QAction::triggered, this, [this]() {
        if (m_defaultWorkspaceState.isEmpty() || !restoreState(m_defaultWorkspaceState)) {
            statusBar()->showMessage("The default workspace layout could not be restored", 5000);
            return;
        }
        statusBar()->showMessage("Workspace layout restored", 3000);
    });
    windowMenu->addSeparator();
    for (const char *name : {"programMonitorDock", "mediaDock", "inspectorDock", "colorDock", "effectsDock", "audioClipDock", "audioMixerDock",
                             "timelineDock", "timelineMarkersDock"}) {
        if (auto *dock = findChild<QDockWidget *>(QString::fromLatin1(name)))
            windowMenu->addAction(dock->toggleViewAction());
    }

    QMenu *sequence = menuBar()->addMenu(uiText("&Sequence"));
    auto *settingsAction = sequence->addAction(uiText("Sequence Settings..."));
    connect(settingsAction, &QAction::triggered, this, &MainWindow::setSequenceFrameRate);
    sequence->addSeparator();
    auto *playPauseTimelineAction = new QAction(uiText("Play/Pause Timeline"), this);
    playPauseTimelineAction->setShortcut(QKeySequence(Qt::Key_Space));
    // Keep Space scoped to the timeline canvas so typing in text fields remains unaffected.
    playPauseTimelineAction->setShortcutContext(Qt::ApplicationShortcut);
    playPauseTimelineAction->setStatusTip(uiText("Play or pause timeline playback when the timeline has focus"));
    m_timeline->addAction(playPauseTimelineAction);
    sequence->addAction(playPauseTimelineAction);
    connect(playPauseTimelineAction, &QAction::triggered, this, [this]() {
        QWidget *focus = QApplication::focusWidget();
        if (focus && (focus == m_timeline || m_timeline->isAncestorOf(focus)))
            toggleSequencePlayback();
    });

    auto *previousFrameAction = sequence->addAction(uiText("Previous Frame"));
    previousFrameAction->setShortcut(QKeySequence("Left"));
    connect(previousFrameAction, &QAction::triggered, this,
            [this]() { stepSequenceFrame(-1); });
    auto *nextFrameAction = sequence->addAction(uiText("Next Frame"));
    nextFrameAction->setShortcut(QKeySequence("Right"));
    connect(nextFrameAction, &QAction::triggered, this,
            [this]() { stepSequenceFrame(1); });

    auto *reverseStepAction = sequence->addAction(uiText("J - Previous Frame"));
    reverseStepAction->setShortcut(QKeySequence("J"));
    reverseStepAction->setShortcutContext(Qt::ApplicationShortcut);
    connect(reverseStepAction, &QAction::triggered, this, [this]() {
        if (m_sequencePlaying)
            toggleSequencePlayback();
        stepSequenceFrame(-1);
    });
    auto *pauseAction = sequence->addAction(uiText("K - Pause Timeline"));
    pauseAction->setShortcut(QKeySequence("K"));
    pauseAction->setShortcutContext(Qt::ApplicationShortcut);
    connect(pauseAction, &QAction::triggered, this, [this]() {
        if (m_sequencePlaying)
            toggleSequencePlayback();
    });
    auto *playAction = sequence->addAction(uiText("L - Play Timeline"));
    playAction->setShortcut(QKeySequence("L"));
    playAction->setShortcutContext(Qt::ApplicationShortcut);
    connect(playAction, &QAction::triggered, this, [this]() {
        if (!m_sequencePlaying)
            toggleSequencePlayback();
    });
    auto *crossDissolveAction = sequence->addAction(uiText("Apply Cross Dissolve to Selected Clips"));
    crossDissolveAction->setShortcut(QKeySequence("Ctrl+Alt+D"));
    crossDissolveAction->setStatusTip(
        "Apply a real-time opacity dissolve to two overlapping clips on separate video tracks");
    connect(crossDissolveAction, &QAction::triggered, this, [this]() {
        if (!m_timeline->applyCrossDissolveToSelectedClips())
            statusBar()->showMessage(
                "Select two overlapping video clips; the incoming clip must be on the higher track",
                5000);
        else
            statusBar()->showMessage("Cross Dissolve applied to the selected clip overlap", 3500);
    });

    auto *splitAllAction = sequence->addAction(uiText("Add Edit to All Tracks"));
    splitAllAction->setShortcut(QKeySequence("Ctrl+Shift+K"));
    connect(splitAllAction, &QAction::triggered, this, [this]() {
        const int count = m_timeline->splitAllClipsAtPlayhead();
        if (count == 0)
            statusBar()->showMessage(
                "No eligible clips at the playhead on unlocked tracks", 3500);
        else
            statusBar()->showMessage(
                QString("Added an edit to %1 clip(s) across unlocked tracks").arg(count),
                3500);
    });
    auto *rippleDeleteAction = sequence->addAction(uiText("Ripple Delete Selected Clip"));
    rippleDeleteAction->setShortcut(QKeySequence("Shift+Delete"));
    connect(rippleDeleteAction, &QAction::triggered, this, [this]() {
        if (!m_timeline->rippleDeleteSelectedClip())
            statusBar()->showMessage("Select a clip on an unlocked track to ripple delete", 3500);
        else
            statusBar()->showMessage("Clip removed and following unlocked clips rippled left", 3500);
    });

    auto *multicamAction = sequence->addAction(uiText("Create Multicam Source..."));
    multicamAction->setShortcut(QKeySequence("Ctrl+Alt+M"));
    multicamAction->setStatusTip(
        "Group two or more selected video angles into a synchronized nested source");
    connect(multicamAction, &QAction::triggered, this, [this]() {
        bool accepted = false;
        const QString name = QInputDialog::getText(
            this, "Create Multicam Source", "Camera group name:",
            QLineEdit::Normal, "Interview", &accepted);
        if (!accepted) return;
        if (!m_timeline->createMulticamSource(name)) {
            statusBar()->showMessage(
                "Select at least two video clips on unlocked video tracks (V1–V3)", 4500);
        } else {
            statusBar()->showMessage(
                "Multicam source created. Camera angles and their sync offsets are preserved in the nested sequence.", 5000);
        }
    });

    auto *nestAction = sequence->addAction(uiText("Nest Selected Clips..."));
    nestAction->setShortcut(QKeySequence("Ctrl+Shift+N"));
    connect(nestAction, &QAction::triggered, this, [this]() {
        bool accepted = false;
        const QString name = QInputDialog::getText(
            this, "Nest Clips", "Nested sequence name:", QLineEdit::Normal,
            "Nested Sequence", &accepted);
        if (!accepted) return;
        if (!m_timeline->nestSelectedClips(name))
            statusBar()->showMessage("Select at least two clips on unlocked tracks to nest", 4000);
        else
            statusBar()->showMessage("Nested sequence created. Its contents are preserved in the project.", 5000);
    });
    auto *renameNestedAction = sequence->addAction(uiText("Rename Selected Nested Sequence..."));
    renameNestedAction->setShortcut(QKeySequence("Ctrl+Alt+R"));
    connect(renameNestedAction, &QAction::triggered, this, [this]() {
        TimelineWidget::ClipInfo selected;
        if (!m_timeline->selectedClipInfo(&selected) || !selected.nestedSequence) {
            statusBar()->showMessage("Select a nested sequence to rename", 3500);
            return;
        }
        bool accepted = false;
        const QString name = QInputDialog::getText(
            this, "Rename Nested Sequence", "Sequence name:",
            QLineEdit::Normal, selected.nestedName, &accepted);
        if (!accepted) return;
        if (!m_timeline->renameSelectedNestedSequence(name))
            statusBar()->showMessage("Enter a name and make sure the nested sequence track is unlocked", 4000);
        else
            statusBar()->showMessage("Nested sequence renamed", 3000);
    });
    auto *openNestedAction = sequence->addAction(uiText("Open Selected Nested Sequence"));
    openNestedAction->setShortcut(QKeySequence("Ctrl+Return"));
    connect(openNestedAction, &QAction::triggered, this, [this]() {
        if (!openSelectedNestedSequence())
            statusBar()->showMessage("Select a nested sequence to open", 3500);
    });
    auto *backToParentAction = sequence->addAction(uiText("Back to Parent Sequence"));
    backToParentAction->setShortcut(QKeySequence("Shift+Enter"));
    connect(backToParentAction, &QAction::triggered, this, [this]() {
        if (!returnToParentSequence())
            statusBar()->showMessage("You are already in the root sequence", 3000);
    });

    auto *backToRootAction = sequence->addAction(uiText("Return to Root Sequence"));
    backToRootAction->setShortcut(QKeySequence("Ctrl+Shift+Home"));
    backToRootAction->setStatusTip(
        "Return to the root timeline while keeping edits made in every nested sequence");
    connect(backToRootAction, &QAction::triggered, this, [this]() {
        if (m_nestedEditStack.isEmpty()) {
            statusBar()->showMessage("You are already in the root sequence", 3000);
            return;
        }
        while (!m_nestedEditStack.isEmpty()) {
            if (!returnToParentSequence()) {
                statusBar()->showMessage(
                    "Could not return to the root sequence; nested edits remain open", 5000);
                return;
            }
        }
        statusBar()->showMessage("Returned to root sequence", 3500);
    });

    auto *unnestAction = sequence->addAction(uiText("Unnest Selected Sequence"));
    unnestAction->setShortcut(QKeySequence("Ctrl+Shift+U"));
    connect(unnestAction, &QAction::triggered, this, [this]() {
        if (!m_timeline->unnestSelectedClip())
            statusBar()->showMessage("Select a nested sequence on an unlocked track to unnest", 4000);
        else
            statusBar()->showMessage("Nested sequence unpacked", 3500);
    });

    auto *copyAttributesAction = sequence->addAction(uiText("Copy Clip Attributes"));
    copyAttributesAction->setShortcut(QKeySequence("Ctrl+Alt+C"));
    copyAttributesAction->setShortcutContext(Qt::WindowShortcut);
    copyAttributesAction->setStatusTip(
        "Copy color, effects, transform, opacity, and audio settings from the selected clip");
    connect(copyAttributesAction, &QAction::triggered, this, [this]() {
        if (!m_timeline->copySelectedClipAttributes())
            statusBar()->showMessage("Select a clip before copying its attributes", 3500);
        else
            statusBar()->showMessage("Clip attributes copied", 2500);
    });

    auto *pasteAttributesAction = sequence->addAction(uiText("Paste Clip Attributes"));
    pasteAttributesAction->setShortcut(QKeySequence("Ctrl+Alt+V"));
    pasteAttributesAction->setShortcutContext(Qt::WindowShortcut);
    pasteAttributesAction->setStatusTip(
        "Paste copied clip settings to all selected clips without changing their media or timing");
    connect(pasteAttributesAction, &QAction::triggered, this, [this]() {
        if (!m_timeline->pasteClipAttributesToSelectedClips())
            statusBar()->showMessage(
                "Copy attributes first, then select unlocked destination clips", 4000);
        else
            statusBar()->showMessage("Clip attributes pasted to the selected clip(s)", 3000);
    });

    auto *duplicateClipAction = sequence->addAction(uiText("Duplicate Selected Clip"));
    duplicateClipAction->setShortcut(QKeySequence("Ctrl+D"));
    connect(duplicateClipAction, &QAction::triggered, this, [this]() {
        if (!m_timeline->duplicateSelectedClip())
            statusBar()->showMessage("Select an unlocked timeline clip to duplicate", 3500);
        else
            statusBar()->showMessage("Clip duplicated after the original", 3000);
    });

    auto *addMarkerAction = sequence->addAction(uiText("Add Timeline Marker"));
    addMarkerAction->setShortcut(QKeySequence("M"));
    connect(addMarkerAction, &QAction::triggered, m_timeline, &TimelineWidget::addMarker);
    auto *removeMarkerAction = sequence->addAction(uiText("Remove Nearest Marker"));
    removeMarkerAction->setShortcut(QKeySequence("Shift+M"));
    connect(removeMarkerAction, &QAction::triggered, m_timeline, &TimelineWidget::removeNearestMarker);

    auto *previousMarkerAction = sequence->addAction(uiText("Previous Marker"));
    previousMarkerAction->setShortcut(QKeySequence("Ctrl+Alt+Left"));
    connect(previousMarkerAction, &QAction::triggered,
            m_timeline, &TimelineWidget::goToPreviousMarker);
    auto *nextMarkerAction = sequence->addAction(uiText("Next Marker"));
    nextMarkerAction->setShortcut(QKeySequence("Ctrl+Alt+Right"));
    connect(nextMarkerAction, &QAction::triggered,
            m_timeline, &TimelineWidget::goToNextMarker);

    QMenu *media = menuBar()->addMenu(uiText("&Media"));
    auto *importAction = media->addAction(uiText("&Import Media..."));
    importAction->setShortcut(QKeySequence("Ctrl+I"));
    connect(importAction, &QAction::triggered, this, &MainWindow::importMedia);
    auto *relinkAction = media->addAction(uiText("&Relink Selected Media..."));
    relinkAction->setShortcut(QKeySequence("Ctrl+Shift+R"));
    connect(relinkAction, &QAction::triggered, this, &MainWindow::relinkSelectedMedia);
    auto *relinkMissingAction = media->addAction(uiText("Relink All Missing Media..."));
    connect(relinkMissingAction, &QAction::triggered, this, &MainWindow::relinkMissingMedia);
    auto *mediaStatusAction = media->addAction(uiText("Media Health Report..."));
    connect(mediaStatusAction, &QAction::triggered, this, [this, uiText]() {
        QStringList available;
        QStringList missing;
        QStringList offline;
        qint64 totalAvailableBytes = 0;
        for (const QString &path : m_mediaPaths) {
            const QFileInfo info(path);
            const QString entry = info.fileName() + QStringLiteral(" — ") + path;
            if (!info.exists()) {
                missing.append(entry);
            } else if (!info.isFile()) {
                offline.append(entry + QStringLiteral(" (not a regular file)"));
            } else {
                totalAvailableBytes += info.size();
                available.append(entry + QStringLiteral(" (%1 bytes)").arg(info.size()));
            }
        }
        QStringList details;
        details.append(uiText("Available media files"));
        details.append(available.isEmpty() ? uiText("None") : available.join(QStringLiteral("\n")));
        details.append(QString());
        details.append(uiText("Missing media files"));
        details.append(missing.isEmpty() ? uiText("None") : missing.join(QStringLiteral("\n")));
        details.append(QString());
        details.append(uiText("Unavailable media entries"));
        details.append(offline.isEmpty() ? uiText("None") : offline.join(QStringLiteral("\n")));
        details.append(QString());
        details.append(uiText("Relinked during this session"));
        details.append(m_recentlyRelinkedMedia.isEmpty()
            ? uiText("None") : m_recentlyRelinkedMedia.join(QStringLiteral("\n")));
        const QString summary = uiText("Media health: %1 available, %2 missing, %3 unavailable, %4 relinked this session, %5 bytes total.")
            .arg(available.size()).arg(missing.size()).arg(offline.size())
            .arg(m_recentlyRelinkedMedia.size()).arg(totalAvailableBytes);
        const QString reportText = summary + QStringLiteral("\n\n")
            + details.join(QStringLiteral("\n"));
        // Show the complete inventory in a scrollable report dialog.
        QDialog report(this);
        report.setWindowTitle(uiText("Media Health Report"));
        report.resize(760, 520);
        auto *layout = new QVBoxLayout(&report);
        auto *summaryLabel = new QLabel(summary, &report);
        summaryLabel->setWordWrap(true);
        layout->addWidget(summaryLabel);
        auto *detailsView = new QPlainTextEdit(&report);
        detailsView->setReadOnly(true);
        detailsView->setPlainText(details.join(QStringLiteral("\n")));
        layout->addWidget(detailsView, 1);
        auto *buttonLayout = new QHBoxLayout;
        auto *copyButton = new QPushButton(uiText("Copy Report"), &report);
        connect(copyButton, &QPushButton::clicked, &report, [this, reportText, uiText]() {
            QApplication::clipboard()->setText(reportText);
            statusBar()->showMessage(uiText("Media health report copied to clipboard"), 4000);
        });
        buttonLayout->addWidget(copyButton);
        auto *saveButton = new QPushButton(uiText("Save Report..."), &report);
        connect(saveButton, &QPushButton::clicked, &report, [this, reportText, uiText]() {
            const QString path = QFileDialog::getSaveFileName(this,
                uiText("Save Media Health Report"),
                QStringLiteral("KadrisStudio-Media-Health-Report.txt"),
                uiText("Report files (*.txt *.csv);;Text files (*.txt);;CSV files (*.csv)"));
            if (path.isEmpty()) return;
            QString outputText = reportText;
            if (QFileInfo(path).suffix().compare(QStringLiteral("csv"), Qt::CaseInsensitive) == 0) {
                const auto csvField = [](const QString &value) {
                    QString escaped = value;
                    escaped.replace(QStringLiteral("\""), QStringLiteral("\"\""));
                    return QStringLiteral("\"") + escaped + QStringLiteral("\"");
                };
                QStringList rows;
                rows.append(QStringList{uiText("Status"), uiText("File name"), uiText("Path"), uiText("Size (bytes)"), uiText("Last modified")}.join(QLatin1Char(',')));
                for (const QString &mediaPath : m_mediaPaths) {
                    const QFileInfo info(mediaPath);
                    const QString status = !info.exists() ? uiText("Missing")
                        : (!info.isFile() ? uiText("Unavailable") : uiText("Available"));
                    const bool isFile = info.exists() && info.isFile();
                    rows.append(QStringList{
                        csvField(status), csvField(info.fileName()), csvField(mediaPath),
                        isFile ? QString::number(info.size()) : QString(),
                        csvField(isFile ? info.lastModified().toString(Qt::ISODate) : QString())
                    }.join(QLatin1Char(',')));
                }
                outputText = QString::fromUtf8("\xEF\xBB\xBF") + rows.join(QStringLiteral("\r\n"));
            }
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly)
                || file.write(outputText.toUtf8()) < 0 || !file.commit()) {
                QMessageBox::warning(this, uiText("Save Media Health Report"),
                    uiText("The media health report could not be saved."));
                return;
            }
            statusBar()->showMessage(uiText("Media health report saved"), 4000);
        });
        buttonLayout->addWidget(saveButton);
        buttonLayout->addStretch();
        auto *closeButton = new QPushButton(uiText("Close"), &report);
        connect(closeButton, &QPushButton::clicked, &report, &QDialog::accept);
        buttonLayout->addWidget(closeButton);
        layout->addLayout(buttonLayout);
        report.exec();
    });
    media->addSeparator();
    auto *collectMediaAction = media->addAction(uiText("&Collect Project Media..."));
    collectMediaAction->setToolTip("Copy all referenced media into a Media folder beside the project");
    connect(collectMediaAction, &QAction::triggered, this, &MainWindow::collectProjectMedia);

    auto *toolbar = addToolBar("Main");
    toolbar->setObjectName("mainToolbar");
    toolbar->setMovable(false);
    toolbar->addAction(importAction);
    toolbar->addAction(saveAction);
    toolbar->addSeparator();
    toolbar->addAction(exportAction);

    auto *workspaceToolbar = addToolBar("Workspace");
    workspaceToolbar->setObjectName("workspaceToolbar");
    workspaceToolbar->setMovable(false);
    workspaceToolbar->addWidget(new QLabel("WORKSPACE"));
    workspaceToolbar->addAction(editingWorkspace);
    workspaceToolbar->addAction(effectsWorkspace);
    workspaceToolbar->addAction(colorWorkspace);
    workspaceToolbar->addAction(audioWorkspace);
    workspaceToolbar->addAction(exportWorkspace);
    // Keep workspace selection compact and visually consistent.
    workspaceToolbar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    workspaceToolbar->setIconSize(QSize(16, 16));

}

void MainWindow::newProject()
{
    stopSequencePlayback(true);
    if (m_projectDirty
        && QMessageBox::question(this, uiText("New Project"),
            uiText("Discard the current project's unsaved changes?"))
            != QMessageBox::Yes) return;

    // A confirmed New Project discards recovery snapshots for the session
    // being left; otherwise reopening that project could offer stale edits.
    if (!m_projectPath.isEmpty())
        QFile::remove(m_projectPath + ".autosave");
    QFile::remove(untitledRecoveryPath());
    m_projectPath.clear();
    m_lastMulticamAudioSyncReport.clear();
    m_lastMulticamAudioSyncAt.clear();
    m_nestedEditStack.clear();
    updateSequenceBreadcrumb();
    m_sequenceFpsNumerator = 25;
    m_sequenceFpsDenominator = 1;
    m_timeline->setFrameRate(25, 1);
    m_mediaPaths.clear();
    m_mediaList->clear();
    m_timeline->clearClips();
    resetTimelineHistory();
    m_projectDirty = false;
    m_player->stop();
    m_player->setSource(QUrl());
    m_sourceLabel->setText(uiText("No source loaded"));
    m_inspectorLabel->setText(uiText("New empty project. Import media to begin."));
    updateWindowTitle();
    statusBar()->showMessage(uiText("New project created"), 4000);
}

void MainWindow::openProject()
{
    const QString path = QFileDialog::getOpenFileName(
        this, uiText("Open Kadris Project"), {}, "Kadris Projects (*.kadris);;JSON Files (*.json)");
    if (path.isEmpty()) return;
    const QString recoveryPath = path + ".autosave";
    const bool recoveryAvailable =
        KadrisProject::isNewerValidProjectRecovery(path, recoveryPath);
    if (recoveryAvailable) {
        const auto choice = QMessageBox::question(this, uiText("Recover Project"),
            uiText("A newer autosave was found for this project. Recover it?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        if (choice == QMessageBox::Yes) {
            if (readProject(recoveryPath)) {
                m_projectPath = path;
                // The recovered snapshot is newer than the saved project on disk.
                // Keep it dirty until the user explicitly saves the recovered work.
                m_projectDirty = true;
                updateWindowTitle();
                statusBar()->showMessage(
                    "Recovered the latest autosave — save the project to keep these changes", 7000);
                return;
            }
            QMessageBox::warning(this, uiText("Recover Project"),
                uiText("The autosave could not be opened. The original project will be opened instead."));
        }
    }
    if (!readProject(path))
        QMessageBox::warning(this, uiText("Open Project"), uiText("This file is not a valid Kadris project."));
}

void MainWindow::openRecentProject(const QString &path)
{
    if (!QFileInfo::exists(path)) {
        QSettings settings;
        QStringList recent = settings.value("RecentProjects").toStringList();
        recent.removeAll(path);
        settings.setValue("RecentProjects", recent);
        QMessageBox::information(this, uiText("Recent Project"),
            uiText("This project could not be found. It has been removed from the recent list."));
        showWelcomeScreen();
        return;
    }

    const QString recoveryPath = path + ".autosave";
    const bool recoveryAvailable =
        KadrisProject::isNewerValidProjectRecovery(path, recoveryPath);
    if (recoveryAvailable) {
        const auto choice = QMessageBox::question(this, "Recover Project",
            "A newer autosave was found for this project. Recover it?",
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        if (choice == QMessageBox::Yes) {
            if (readProject(recoveryPath)) {
                m_projectPath = path;
                m_projectDirty = true;
                rememberRecentProject(path);
                updateWindowTitle();
                statusBar()->showMessage(
                    "Recovered the latest autosave — save the project to keep these changes", 7000);
                return;
            }
            QMessageBox::warning(this, "Recover Project",
                "The autosave could not be opened. The original project will be opened instead.");
        }
    }
    if (!readProject(path))
        QMessageBox::warning(this, "Open Recent Project",
            "This file is not a valid Kadris project.");
}

void MainWindow::saveProject()
{
    if (m_projectPath.isEmpty()) { saveProjectAs(); return; }
    if (!writeProject(m_projectPath)) {
        QMessageBox::warning(this, uiText("Save Project"), uiText("The project could not be saved."));
        return;
    }
    QFile::remove(m_projectPath + ".autosave");
    QFile::remove(untitledRecoveryPath());
    m_projectDirty = false;
}

void MainWindow::saveProjectAs()
{
    QString path = QFileDialog::getSaveFileName(
        this, "Save Kadris Project", "Untitled.kadris", "Kadris Projects (*.kadris)");
    if (path.isEmpty()) return;
    if (!path.endsWith(".kadris", Qt::CaseInsensitive)) path += ".kadris";

    // Capture the previous location before writeProject switches m_projectPath.
    // A Save As must clear stale recovery snapshots for both the old and new path.
    const QString previousPath = m_projectPath;
    if (!writeProject(path)) {
        QMessageBox::warning(this, "Save Project", "The project could not be saved.");
        return;
    }
    if (!previousPath.isEmpty())
        QFile::remove(previousPath + ".autosave");
    QFile::remove(path + ".autosave");
    QFile::remove(untitledRecoveryPath());
    m_projectDirty = false;
    rememberRecentProject(path);
}

QString MainWindow::untitledRecoveryPath() const
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
        .filePath("untitled-session.autosave");
}

void MainWindow::recoverUntitledProject()
{
    const QString recoveryPath = untitledRecoveryPath();
    if (!QFileInfo::exists(recoveryPath)) return;
    if (!KadrisProject::isValidProjectDocumentFile(recoveryPath)) {
        statusBar()->showMessage(
            uiText("The unsaved-session recovery file is invalid; the file was preserved."), 7000);
        return;
    }

    const auto choice = QMessageBox::question(this, uiText("Recover Unsaved Session"),
        uiText("KadrisStudio found an autosaved session that was never saved as a project. Recover it?"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (choice == QMessageBox::No) {
        QFile::remove(recoveryPath);
        return;
    }

    if (readProject(recoveryPath)) {
        // This session has never been saved as a project. Keep it dirty so closing
        // the application prompts the user to save it with a filename.
        m_projectPath.clear();
        m_projectDirty = true;
        updateWindowTitle();
        statusBar()->showMessage(
            uiText("Recovered unsaved session — use Save As to keep this project"), 7000);
    } else {
        // Preserve a snapshot when loading fails. It may still contain useful
        // recovery data for diagnosis or a future parser fix; never delete the
        // user's only unsaved copy as a side effect of a failed restore.
        QMessageBox::warning(this, uiText("Recover Unsaved Session"),
            uiText("The recovery file could not be opened. It has been preserved so it can be inspected or recovered later."));
        statusBar()->showMessage(
            uiText("Unsaved-session recovery failed — the recovery file was preserved"), 7000);
    }
}


void MainWindow::openRecoveryCenter()
{
    QStringList recoveryPaths;
    QStringList descriptions;
    QStringList kinds;
    QStringList originals;
    const QString untitledPath = untitledRecoveryPath();
    if (QFileInfo::exists(untitledPath)
        && KadrisProject::isValidProjectDocumentFile(untitledPath)) {
        recoveryPaths.append(untitledPath);
        descriptions.append("Unsaved session");
        kinds.append("untitled");
        originals.append(QString());
    }
    const QString projectAutosavePath = m_projectPath + ".autosave";
    if (KadrisProject::isNewerValidProjectRecovery(m_projectPath, projectAutosavePath)) {
        recoveryPaths.append(projectAutosavePath);
        descriptions.append(QFileInfo(m_projectPath).fileName());
        kinds.append("project");
        originals.append(m_projectPath);
    }

    if (!m_projectPath.isEmpty()) {
        const QFileInfo projectInfo(m_projectPath);
        QDir projectDirectory(projectInfo.absolutePath());
        const QString pattern = projectInfo.completeBaseName() + ".backup-*.kadris";
        const QFileInfoList backups = projectDirectory.entryInfoList(
            QStringList{pattern}, QDir::Files, QDir::Time);
        for (const QFileInfo &backup : backups) {
            if (!KadrisProject::isValidProjectDocumentFile(backup.absoluteFilePath()))
                continue;
            recoveryPaths.append(backup.absoluteFilePath());
            descriptions.append("Backup — " + projectInfo.fileName());
            kinds.append("backup");
            originals.append(m_projectPath);
        }
    }

    QDialog dialog(this);
    dialog.setWindowTitle("KadrisStudio Recovery Center");
    dialog.setMinimumSize(620, 360);
    auto *layout = new QVBoxLayout(&dialog);
    auto *intro = new QLabel("Browse available crash-recovery snapshots. Restore a snapshot or discard one you no longer need.", &dialog);
    intro->setWordWrap(true);
    layout->addWidget(intro);
    auto *list = new QListWidget(&dialog);
    layout->addWidget(list, 1);
    for (int i = 0; i < recoveryPaths.size(); ++i) {
        const QFileInfo info(recoveryPaths.at(i));
        auto *item = new QListWidgetItem(
            QString("%1    |    %2").arg(descriptions.at(i),
                info.lastModified().toString("yyyy-MM-dd hh:mm")), list);
        item->setData(Qt::UserRole, i);
        item->setToolTip(recoveryPaths.at(i));
    }
    if (recoveryPaths.isEmpty()) {
        auto *empty = new QListWidgetItem("No recovery snapshots are currently available.", list);
        empty->setFlags(Qt::NoItemFlags);
    } else {
        list->setCurrentRow(0);
    }

    auto *buttons = new QHBoxLayout();
    auto *restoreButton = new QPushButton("Restore Selected", &dialog);
    auto *discardButton = new QPushButton("Discard Selected", &dialog);
    auto *closeButton = new QPushButton("Close", &dialog);
    restoreButton->setEnabled(!recoveryPaths.isEmpty());
    discardButton->setEnabled(!recoveryPaths.isEmpty());
    buttons->addWidget(restoreButton);
    buttons->addWidget(discardButton);
    buttons->addStretch();
    buttons->addWidget(closeButton);
    layout->addLayout(buttons);
    connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(discardButton, &QPushButton::clicked, &dialog, [&]() {
        auto *item = list->currentItem();
        if (!item || item->data(Qt::UserRole).toInt() < 0
            || item->data(Qt::UserRole).toInt() >= recoveryPaths.size()) return;
        const int index = item->data(Qt::UserRole).toInt();
        if (QMessageBox::question(&dialog, "Discard Recovery",
                "Permanently discard this recovery snapshot?",
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
        if (!QFile::remove(recoveryPaths.at(index))) {
            QMessageBox::warning(&dialog, "Discard Recovery", "The recovery file could not be removed.");
            return;
        }
        delete list->takeItem(list->row(item));
        recoveryPaths.removeAt(index);
        descriptions.removeAt(index);
        kinds.removeAt(index);
        originals.removeAt(index);
        for (int row = 0; row < list->count(); ++row)
            list->item(row)->setData(Qt::UserRole, row);
        const bool available = !recoveryPaths.isEmpty();
        restoreButton->setEnabled(available);
        discardButton->setEnabled(available);
        if (!available) {
            list->clear();
            auto *empty = new QListWidgetItem("No recovery snapshots are currently available.", list);
            empty->setFlags(Qt::NoItemFlags);
        }
    });
    connect(restoreButton, &QPushButton::clicked, &dialog, [&]() {
        auto *item = list->currentItem();
        if (!item || item->data(Qt::UserRole).toInt() < 0
            || item->data(Qt::UserRole).toInt() >= recoveryPaths.size()) return;
        if (m_projectDirty && QMessageBox::question(&dialog, "Replace Current Session",
                "The current project has unsaved changes. Replace it with this recovery snapshot?",
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
        const int index = item->data(Qt::UserRole).toInt();
        if (!readProject(recoveryPaths.at(index))) {
            QMessageBox::warning(&dialog, "Restore Recovery", "This recovery snapshot is invalid or could not be opened.");
            return;
        }
        m_projectPath = kinds.at(index) == "project" || kinds.at(index) == "backup"
            ? originals.at(index) : QString();
        // Restoring any snapshot changes the in-memory project relative to its
        // normal saved destination. Keep it dirty so the user must explicitly
        // save the recovered state instead of silently treating it as committed.
        m_projectDirty = true;
        updateWindowTitle();
        statusBar()->showMessage(kinds.at(index) == "project"
            ? "Project recovery restored from autosave — save to keep these changes"
            : kinds.at(index) == "backup"
                ? "Project restored from a dated backup — save to keep these changes"
                : "Unsaved session recovery restored — use Save As to keep this project", 7000);
        dialog.accept();
    });
    applyLanguageToWidgetTree(&dialog, qApp->property("kadrisLanguage").toString());
    dialog.exec();
}


void MainWindow::collectProjectMedia()
{
    if (m_projectPath.isEmpty()) {
        const auto choice = QMessageBox::question(this, uiText("Collect Project Media"),
            uiText("Save this project before collecting its media?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        if (choice != QMessageBox::Yes) return;
        saveProjectAs();
        if (m_projectPath.isEmpty()) return;
    }

    const QString projectFolder = QFileInfo(m_projectPath).absolutePath();
    const QString mediaFolder = QDir(projectFolder).filePath("Media");
    if (QMessageBox::question(this, "Collect Project Media",
            uiText("Copy every available media file used by this project into:\n%1\n\nThe project references will then be updated and the project saved.")
                .arg(QDir::toNativeSeparators(mediaFolder)),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) != QMessageBox::Yes)
        return;

    QStringList referencedPaths = m_mediaPaths;
    const QJsonArray clips = m_timeline->toJson();
    referencedPaths.append(
        ProjectMediaCollection::collectReferencedMediaPaths(clips));

    QHash<QString, QString> pathMap;
    QStringList missingFiles;
    QString error;
    if (!ProjectMediaCollection::copyReferencedMedia(
            referencedPaths, mediaFolder, &pathMap, &missingFiles, &error)) {
        QString details = error;
        if (!missingFiles.isEmpty()) {
            details += "\n\n" + uiText("Missing files") + ":";
            for (const QString &missing : missingFiles)
                details += "\n• " + missing;
        }
        QMessageBox::warning(this, uiText("Collect Project Media"), details);
        return;
    }

    const QStringList previousMediaPaths = m_mediaPaths;
    m_mediaPaths.clear();
    m_mediaList->clear();
    for (const QString &oldPath : previousMediaPaths) {
        const QString canonical = QFileInfo(oldPath).canonicalFilePath();
        const QString newPath = pathMap.value(QDir::cleanPath(canonical));
        const QString replacement = newPath.isEmpty() ? oldPath : newPath;
        addMediaPath(replacement);
    }
    for (const QString &oldPath : referencedPaths) {
        const QString canonical = QFileInfo(oldPath).canonicalFilePath();
        const QString newPath = pathMap.value(QDir::cleanPath(canonical));
        if (!newPath.isEmpty())
            m_timeline->replaceMediaPath(oldPath, newPath);
    }

    m_projectDirty = true;
    saveProject();
    if (m_projectDirty) {
        statusBar()->showMessage(
            uiText("Media was copied, but the project could not be saved. Save the project to keep the new references."),
            8000);
        return;
    }
    statusBar()->showMessage(
        uiText("Collected %1 unique media file(s) into the project Media folder")
            .arg(pathMap.size()), 6000);
}

void MainWindow::autosaveProject()
{
    if (!m_projectDirty) return;

    const QString originalPath = m_projectPath;
    QString recoveryPath;
    if (originalPath.isEmpty()) {
        const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        if (!QDir().mkpath(appData)) {
            statusBar()->showMessage(uiText("Autosave failed — could not create the recovery folder"), 6000);
            return;
        }
        recoveryPath = untitledRecoveryPath();
    } else {
        recoveryPath = originalPath + ".autosave";
    }

    if (!writeProject(recoveryPath)) {
        m_projectPath = originalPath;
        updateWindowTitle();
        statusBar()->showMessage(uiText("Autosave failed — the original project is unchanged"), 6000);
        return;
    }

    // writeProject temporarily switches the active path to the recovery file.
    // Restore the real project location and keep the dirty flag: an autosave is
    // not a user save and must never make the window appear fully saved.
    m_projectPath = originalPath;
    updateWindowTitle();
    statusBar()->showMessage(uiText("Crash-recovery autosave created — project still has unsaved changes"), 3500);
}

bool MainWindow::createProjectBackup(const QString &path)
{
    const QFileInfo projectInfo(path);
    if (!projectInfo.exists() || !projectInfo.isFile()
        || projectInfo.suffix().compare("kadris", Qt::CaseInsensitive) != 0)
        return true;

    const QString backupPattern = projectInfo.completeBaseName() + ".backup-*.kadris";
    const QString timestamp = QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz");
    const QDir backupDirectory(projectInfo.absolutePath());
    QString backupPath = backupDirectory.filePath(
        KadrisProject::backupFileName(projectInfo.completeBaseName(), timestamp));
    for (int collisionIndex = 1; QFileInfo::exists(backupPath); ++collisionIndex) {
        backupPath = backupDirectory.filePath(
            KadrisProject::backupFileName(projectInfo.completeBaseName(),
                                          timestamp, collisionIndex));
    }
    QString backupError;
    if (!KadrisProject::copyFileAtomically(path, backupPath, &backupError)) {
        statusBar()->showMessage(
            uiText("Could not create a backup of the existing project — save cancelled")
                + (backupError.isEmpty() ? QString() : ": " + backupError), 8000);
        return false;
    }

    // Keep backups beside the project so relative media paths remain valid when restored.
    QDir backups(projectInfo.absolutePath());
    const QFileInfoList files = backups.entryInfoList(
        QStringList{backupPattern}, QDir::Files, QDir::Name);
    QStringList backupPaths;
    for (const QFileInfo &file : files) {
        // Invalid backups stay on disk for manual inspection and do not count
        // against the retention limit for valid, restorable project backups.
        if (KadrisProject::isValidProjectDocumentFile(file.absoluteFilePath()))
            backupPaths.append(file.absoluteFilePath());
    }
    for (const QString &oldestPath : KadrisProject::backupPathsToPrune(backupPaths, 10)) {
        if (!QFile::remove(oldestPath)) {
            statusBar()->showMessage(uiText("Project backup created, but an old backup could not be pruned"), 6000);
            break;
        }
    }
    return true;
}

bool MainWindow::writeProject(const QString &path)
{
    if (!createProjectBackup(path)) return false;
    QJsonArray media;
    QJsonArray mediaMetadata;
    for (const QString &item : m_mediaPaths) {
        const QString storedPath = ProjectMediaPaths::toStoredPath(path, item);
        media.append(storedPath);
        for (int folderIndex = 0; folderIndex < m_mediaList->topLevelItemCount(); ++folderIndex) {
            QTreeWidgetItem *folder = m_mediaList->topLevelItem(folderIndex);
            for (int child = 0; child < folder->childCount(); ++child) {
                QTreeWidgetItem *mediaItem = folder->child(child);
                if (mediaItem->data(0, Qt::UserRole).toString() != item) continue;
                QJsonObject metadata;
                metadata.insert("path", storedPath);
                metadata.insert("favorite", mediaItem->data(0, Qt::UserRole + 2).toBool());
                metadata.insert("colorLabel", mediaItem->data(0, Qt::UserRole + 4).toString());
                mediaMetadata.append(metadata);
                break;
            }
        }
    }

    QJsonArray timelineClips = m_timeline->toJson();
    QJsonArray timelineMarkers = m_timeline->markersToJson();
    QJsonArray timelineTrackStates = m_timeline->trackStatesToJson();
    if (!m_nestedEditStack.isEmpty()) {
        QVector<QPair<QJsonObject, int>> editStack;
        editStack.reserve(m_nestedEditStack.size());
        for (const NestedEditContext &context : m_nestedEditStack)
            editStack.append(qMakePair(context.parentState, context.clipId));

        QString nestedSaveError;
        if (!KadrisProject::rebuildRootTimelineFromNestedEdits(
                editStack, timelineClips, timelineTrackStates,
                &timelineClips, &timelineMarkers, &timelineTrackStates,
                &nestedSaveError)) {
            statusBar()->showMessage(
                "Could not save nested sequence: " + nestedSaveError, 7000);
            return false;
        }
    }
    auto storeNestedMediaPaths = [&](auto &&self, QJsonArray &clips) -> void {
        for (int i = 0; i < clips.size(); ++i) {
            QJsonObject clip = clips.at(i).toObject();
            const QString sourcePath = clip.value("path").toString();
            if (!sourcePath.isEmpty() && QFileInfo(sourcePath).isAbsolute())
                clip.insert("path", ProjectMediaPaths::toStoredPath(path, sourcePath));
            QJsonArray children = clip.value("nestedClips").toArray();
            if (!children.isEmpty()) {
                self(self, children);
                clip.insert("nestedClips", children);
            }
            clips.replace(i, clip);
        }
    };
    storeNestedMediaPaths(storeNestedMediaPaths, timelineClips);

    QJsonObject root;
    root.insert("format", "kadris-project");    root.insert("formatVersion", 6);
    root.insert("sequenceFrameRateNumerator", m_sequenceFpsNumerator);
    root.insert("sequenceFrameRateDenominator", m_sequenceFpsDenominator);
    root.insert("projectName", QFileInfo(path).completeBaseName());
    root.insert("mediaFiles", media);
    root.insert("mediaMetadata", mediaMetadata);
    root.insert("timelineClips", timelineClips);
    root.insert("timelineMarkers", timelineMarkers);
    root.insert("timelineTrackStates", timelineTrackStates);
    root.insert("lastMulticamAudioSyncReport", m_lastMulticamAudioSyncReport);
    root.insert("lastMulticamAudioSyncAt", m_lastMulticamAudioSyncAt);

    QString saveError;
    if (!KadrisProject::writeDocumentAtomically(path, root, &saveError)) {
        statusBar()->showMessage("Could not save project: " + saveError, 8000);
        return false;
    }
    m_projectPath = path;
    updateWindowTitle();
    statusBar()->showMessage("Project saved", 4000);
    return true;
}

bool MainWindow::readProject(const QString &path)
{
    stopSequencePlayback(true);
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return false;
    QJsonObject root;
    if (!KadrisProject::parseDocument(file.readAll(), &root)) return false;

    m_lastMulticamAudioSyncReport = root.value("lastMulticamAudioSyncReport").toString();
    m_lastMulticamAudioSyncAt = root.value("lastMulticamAudioSyncAt").toString();
    m_nestedEditStack.clear();
    m_mediaPaths.clear();
    m_mediaList->clear();
    for (const QJsonValue &value : root.value("mediaFiles").toArray()) {
        const QString storedPath = value.toString();
        addMediaPath(ProjectMediaPaths::resolveStoredPath(path, storedPath));
    }
    const QJsonArray mediaMetadata = root.value("mediaMetadata").toArray();
    for (const QJsonValue &value : mediaMetadata) {
        const QJsonObject metadata = value.toObject();
        const QString mediaPath = ProjectMediaPaths::resolveStoredPath(
            path, metadata.value("path").toString());
        for (int folderIndex = 0; folderIndex < m_mediaList->topLevelItemCount(); ++folderIndex) {
            QTreeWidgetItem *folder = m_mediaList->topLevelItem(folderIndex);
            for (int child = 0; child < folder->childCount(); ++child) {
                QTreeWidgetItem *mediaItem = folder->child(child);
                if (mediaItem->data(0, Qt::UserRole).toString() != mediaPath) continue;
                const bool favorite = metadata.value("favorite").toBool();
                mediaItem->setData(0, Qt::UserRole + 2, favorite);
                if (favorite) mediaItem->setText(0, "★ " + mediaItem->text(0));
                const QString label = metadata.value("colorLabel").toString();
                mediaItem->setData(0, Qt::UserRole + 4, label);
                const QMap<QString, QColor> colors = {
                    {"Red", QColor("#d9534f")}, {"Orange", QColor("#e69a36")},
                    {"Yellow", QColor("#d8c64a")}, {"Green", QColor("#45a36b")},
                    {"Blue", QColor("#428bd1")}, {"Purple", QColor("#8b65c9")}
                };
                const QColor color = colors.value(label);
                if (color.isValid())
                    for (int column = 0; column < mediaItem->columnCount(); ++column)
                        mediaItem->setBackground(column, QBrush(color));
                break;
            }
        }
    }

    QJsonArray timelineClips = root.value("timelineClips").toArray();
    auto resolveNestedMediaPaths = [&](auto &&self, QJsonArray &clips) -> void {
        for (int i = 0; i < clips.size(); ++i) {
            QJsonObject clip = clips.at(i).toObject();
            const QString storedPath = clip.value("path").toString();
            if (!storedPath.isEmpty() && !QFileInfo(storedPath).isAbsolute())
                clip.insert("path", ProjectMediaPaths::resolveStoredPath(path, storedPath));
            QJsonArray children = clip.value("nestedClips").toArray();
            if (!children.isEmpty()) {
                self(self, children);
                clip.insert("nestedClips", children);
            }
            clips.replace(i, clip);
        }
    };
    resolveNestedMediaPaths(resolveNestedMediaPaths, timelineClips);

    // Keep every timeline source visible in the media bin, even when older
    // project files omitted it from mediaFiles. Missing entries remain visible
    // so the user can relink them instead of silently losing the reference.
    const QStringList timelineMediaPaths =
        ProjectMediaCollection::collectReferencedMediaPaths(timelineClips);
    for (const QString &mediaPath : timelineMediaPaths) {
        if (!m_mediaPaths.contains(mediaPath))
            addMediaPath(mediaPath);
    }

    int fpsNumerator = root.value("sequenceFrameRateNumerator").toInt(25);
    int fpsDenominator = root.value("sequenceFrameRateDenominator").toInt(1);
    const bool supportedRate = (fpsDenominator == 1
            && (fpsNumerator == 24 || fpsNumerator == 25 || fpsNumerator == 30
                || fpsNumerator == 50 || fpsNumerator == 60))
        || (fpsDenominator == 1001
            && (fpsNumerator == 30000 || fpsNumerator == 60000));
    if (!supportedRate) { fpsNumerator = 25; fpsDenominator = 1; }
    m_sequenceFpsNumerator = fpsNumerator;
    m_sequenceFpsDenominator = fpsDenominator;
    m_timeline->setFrameRate(fpsNumerator, fpsDenominator);
    m_timeline->fromJson(timelineClips);
    m_timeline->markersFromJson(root.value("timelineMarkers").toArray());
    m_timeline->trackStatesFromJson(root.value("timelineTrackStates").toArray());
    resetTimelineHistory();
    m_projectPath = path;
    m_projectDirty = false;
    m_player->stop();
    m_player->setSource(QUrl());
    m_sourceLabel->setText("No source loaded");
    updateWindowTitle();
    rememberRecentProject(path);
    statusBar()->showMessage("Project opened", 4000);
    return true;
}


QJsonObject MainWindow::captureTimelineState() const
{
    QJsonObject state;
    if (!m_timeline) return state;
    state.insert("clips", m_timeline->toJson());
    state.insert("markers", m_timeline->markersToJson());
    state.insert("tracks", m_timeline->trackStatesToJson());
    return state;
}

void MainWindow::restoreTimelineState(const QJsonObject &state)
{
    if (!m_timeline) return;
    m_restoringTimeline = true;
    m_timeline->fromJson(state.value("clips").toArray());
    m_timeline->markersFromJson(state.value("markers").toArray());
    m_timeline->trackStatesFromJson(state.value("tracks").toArray());
    m_restoringTimeline = false;
    m_lastTimelineState = captureTimelineState();
}

void MainWindow::updateSequenceBreadcrumb()
{
    QStringList levels;
    levels.append(QStringLiteral("ROOT"));
    for (const NestedEditContext &level : m_nestedEditStack) {
        const QString name = level.name.trimmed().isEmpty()
            ? QStringLiteral("Nested sequence") : level.name.trimmed();
        levels.append(name);
    }
    if (m_sequenceBreadcrumbLabel)
        m_sequenceBreadcrumbLabel->setText(levels.join(QStringLiteral("  ›  ")));
    const bool nested = !m_nestedEditStack.isEmpty();
    if (m_backToParentButton)
        m_backToParentButton->setEnabled(nested);
    if (m_backToRootButton)
        m_backToRootButton->setEnabled(nested);
}

bool MainWindow::openSelectedNestedSequence()
{
    if (!KadrisProject::canOpenNestedSequenceAtDepth(m_nestedEditStack.size())) {
        statusBar()->showMessage(
            QString("Maximum nested sequence depth (%1) reached")
                .arg(KadrisProject::MaximumNestedSequenceDepth), 5000);
        return false;
    }
    TimelineWidget::ClipInfo clip;
    if (!m_timeline->selectedClipInfo(&clip) || !clip.nestedSequence)
        return false;
    stopSequencePlayback(true);
    NestedEditContext context;
    context.parentState = captureTimelineState();
    context.clipId = clip.id;
    context.name = clip.nestedName;
    m_nestedEditStack.append(context);
    updateSequenceBreadcrumb();
    m_timeline->fromJson(clip.nestedClips);
    m_timeline->trackStatesFromJson(clip.nestedTrackStates);
    resetTimelineHistory();
    m_projectDirty = true;
    QStringList breadcrumbs;
    for (const NestedEditContext &level : m_nestedEditStack)
        breadcrumbs.append(level.name.isEmpty() ? QStringLiteral("Nested sequence") : level.name);
    m_inspectorLabel->setText(QString("Sequence path: %1\nEdit clips here; Shift+Enter returns one level.")
        .arg(breadcrumbs.join("  /  ")));
    statusBar()->showMessage(QString("Opened nested sequence: %1 (depth %2)")
        .arg(clip.nestedName).arg(m_nestedEditStack.size()), 4500);
    refreshPausedTimelinePreview();
    return true;
}

bool MainWindow::returnToParentSequence()
{
    if (m_nestedEditStack.isEmpty()) return false;
    stopSequencePlayback(true);
    const QJsonArray childClips = m_timeline->toJson();
    const QJsonArray childTrackStates = m_timeline->trackStatesToJson();
    const NestedEditContext context = m_nestedEditStack.constLast();
    QJsonObject parentState = context.parentState;
    QJsonArray parentClips = parentState.value("clips").toArray();
    bool updated = false;
    for (int i = 0; i < parentClips.size(); ++i) {
        QJsonObject parentClip = parentClips.at(i).toObject();
        if (parentClip.value("id").toInt() != context.clipId) continue;
        parentClip.insert("nestedClips", childClips);
        parentClip.insert("nestedTrackStates", childTrackStates);
        qint64 nestedEnd = 0;
        for (const QJsonValue &childValue : childClips) {
            const QJsonObject child = childValue.toObject();
            nestedEnd = qMax(nestedEnd,
                static_cast<qint64>(child.value("timelineStartMs").toDouble())
                + static_cast<qint64>(child.value("durationMs").toDouble()));
        }
        const qint64 nestedDuration = qMax<qint64>(1000, nestedEnd);
        parentClip.insert("durationMs", static_cast<double>(nestedDuration));
        parentClip.insert("sourceDurationMs", static_cast<double>(nestedDuration));
        parentClips.replace(i, parentClip);
        updated = true;
        break;
    }
    if (!updated) return false;
    parentState.insert("clips", parentClips);
    m_nestedEditStack.removeLast();
    updateSequenceBreadcrumb();
    restoreTimelineState(parentState);
    m_timeline->selectClipById(context.clipId);
    resetTimelineHistory();
    m_projectDirty = true;
    if (m_nestedEditStack.isEmpty()) {
        m_inspectorLabel->setText("Root sequence restored. Nested changes are preserved.");
        statusBar()->showMessage("Returned to root sequence", 4500);
    } else {
        QStringList breadcrumbs;
        for (const NestedEditContext &level : m_nestedEditStack)
            breadcrumbs.append(level.name.isEmpty() ? QStringLiteral("Nested sequence") : level.name);
        m_inspectorLabel->setText(QString("Sequence path: %1\nShift+Enter returns one level.")
            .arg(breadcrumbs.join("  /  ")));
        statusBar()->showMessage(QString("Returned one level — nesting depth %1").arg(m_nestedEditStack.size()), 4500);
    }
    refreshPausedTimelinePreview();
    return true;
}

void MainWindow::resetTimelineHistory()
{
    m_undoHistory.clear();
    m_redoHistory.clear();
    m_lastTimelineState = captureTimelineState();
}

void MainWindow::undoTimelineEdit()
{
    if (m_undoHistory.isEmpty()) {
        statusBar()->showMessage("Nothing to undo", 2500);
        return;
    }

    stopSequencePlayback(false);
    m_redoHistory.append(captureTimelineState());
    const QJsonObject previousState = m_undoHistory.takeLast();
    restoreTimelineState(previousState);
    m_projectDirty = true;
    refreshPausedTimelinePreview();
    statusBar()->showMessage("Undo complete", 2500);
}

void MainWindow::redoTimelineEdit()
{
    if (m_redoHistory.isEmpty()) {
        statusBar()->showMessage("Nothing to redo", 2500);
        return;
    }

    stopSequencePlayback(false);
    m_undoHistory.append(captureTimelineState());
    if (m_undoHistory.size() > 100) m_undoHistory.removeFirst();
    const QJsonObject nextState = m_redoHistory.takeLast();
    restoreTimelineState(nextState);
    m_projectDirty = true;
    refreshPausedTimelinePreview();
    statusBar()->showMessage("Redo complete", 2500);
}

void MainWindow::importMedia()
{
    const QStringList selectedPaths = QFileDialog::getOpenFileNames(
        this, uiText("Import Media"), {},
        "Media Files (*.mp4 *.mov *.mkv *.avi *.webm *.m4v *.mp3 *.wav *.aac *.flac *.ogg *.m4a *.aiff *.aif *.wma *.opus *.png *.jpg *.jpeg *.tif *.tiff *.bmp *.webp);;All Files (*.*)");
    if (selectedPaths.isEmpty()) return;

    const QStringList paths = ProjectMediaPaths::uniqueExistingRegularFiles(selectedPaths);
    const int previousCount = m_mediaPaths.size();
    for (const QString &path : paths) addMediaPath(path);
    const int importedCount = m_mediaPaths.size() - previousCount;
    const int skippedCount = selectedPaths.size() - importedCount;
    if (skippedCount > 0) {
        statusBar()->showMessage(
            uiText("Imported %1 media item(s); skipped %2 duplicate or unavailable file(s)")
                .arg(importedCount).arg(skippedCount), 6000);
    } else {
        statusBar()->showMessage(
            uiText("Imported %1 media item(s)").arg(importedCount), 5000);
    }
}

void MainWindow::relinkSelectedMedia()
{
    QTreeWidgetItem *item = m_mediaList->currentItem();
    if (!item) {
        statusBar()->showMessage(uiText("Select a media item to relink first"), 3500);
        return;
    }

    const QString oldPath = item->data(0, Qt::UserRole).toString();
    const QString selectedPath = QFileDialog::getOpenFileName(
        this, uiText("Relink Media"), QFileInfo(oldPath).absolutePath(),
        "Media Files (*.mp4 *.mov *.mkv *.avi *.webm *.m4v *.mp3 *.wav *.aac *.flac *.ogg *.m4a *.aiff *.aif *.wma *.opus *.png *.jpg *.jpeg *.tif *.tiff *.bmp *.webp);;All Files (*.*)");
    if (selectedPath.isEmpty()) return;
    if (!ProjectMediaPaths::isExistingRegularFile(selectedPath)) {
        QMessageBox::warning(this, uiText("Relink Media"),
            uiText("The selected path is missing or is not a regular file."));
        return;
    }

    if (m_sequencePlaying) stopSequencePlayback(false);
    const int updatedClips = m_timeline->replaceMediaPath(oldPath, selectedPath);
    for (int i = 0; i < m_mediaPaths.size(); ++i) {
        if (m_mediaPaths.at(i) == oldPath) m_mediaPaths[i] = selectedPath;
    }

    const QFileInfo info(selectedPath);
    item->setText(0, info.fileName());
    item->setText(1, info.suffix().toUpper());
    item->setData(0, Qt::UserRole, selectedPath);
    item->setToolTip(0, selectedPath);
    m_recentlyRelinkedMedia.append(QFileInfo(oldPath).fileName()
        + QStringLiteral(" → ") + selectedPath);

    statusBar()->showMessage(
        uiText("Media relinked. Updated %1 timeline clip(s). Save the project to keep this change.")
            .arg(updatedClips), 7000);
}


void MainWindow::relinkMissingMedia()
{
    QStringList missingPaths;
    for (const QString &path : m_mediaPaths) {
        // A directory at the old media path is not a usable media file.
        if (!ProjectMediaPaths::isExistingRegularFile(path))
            missingPaths.append(path);
    }
    if (missingPaths.isEmpty()) {
        statusBar()->showMessage(uiText("No missing media files were found"), 4000);
        return;
    }

    const QString folder = QFileDialog::getExistingDirectory(
        this, uiText("Find Missing Media"), m_projectPath.isEmpty()
            ? QString() : QFileInfo(m_projectPath).absolutePath());
    if (folder.isEmpty()) return;

    QHash<QString, QStringList> candidates;
    QProgressDialog scanProgress(uiText("Scanning folder for media files..."),
        uiText("Cancel"), 0, 0, this);
    scanProgress.setWindowTitle(uiText("Find Missing Media"));
    scanProgress.setWindowModality(Qt::WindowModal);
    scanProgress.setMinimumDuration(0);
    scanProgress.setAutoClose(false);
    scanProgress.setAutoReset(false);
    QDirIterator iterator(folder, QDir::Files, QDirIterator::Subdirectories);
    int scannedFiles = 0;
    while (iterator.hasNext()) {
        if (scanProgress.wasCanceled()) {
            statusBar()->showMessage(uiText("Media search cancelled; no files were changed"), 5000);
            return;
        }
        const QString candidate = iterator.next();
        candidates[QFileInfo(candidate).fileName().toCaseFolded()].append(candidate);
        // Count files, not unique names: folders with many duplicate filenames
        // must still process UI events so the user can cancel the scan.
        if (++scannedFiles % 100 == 0) {
            scanProgress.setLabelText(
                uiText("Scanning folder for media files...") + QString(" (%1)").arg(scannedFiles));
            QApplication::processEvents();
        }
    }
    scanProgress.close();

    int relinked = 0;
    int ambiguous = 0;
    for (const QString &oldPath : missingPaths) {
        const QString key = QFileInfo(oldPath).fileName().toCaseFolded();
        const QStringList matches = candidates.value(key);
        if (matches.size() != 1) {
            if (matches.size() > 1) ++ambiguous;
            continue;
        }

        const QString newPath = matches.constFirst();
        if (m_sequencePlaying) stopSequencePlayback(false);
        m_timeline->replaceMediaPath(oldPath, newPath);
        for (int i = 0; i < m_mediaPaths.size(); ++i) {
            if (m_mediaPaths.at(i) == oldPath) m_mediaPaths[i] = newPath;
        }
        for (int row = 0; row < m_mediaList->topLevelItemCount(); ++row) {
            QTreeWidgetItem *folderItem = m_mediaList->topLevelItem(row);
            for (int child = 0; child < folderItem->childCount(); ++child) {
                QTreeWidgetItem *mediaItem = folderItem->child(child);
                if (mediaItem->data(0, Qt::UserRole).toString() != oldPath) continue;
                const QFileInfo info(newPath);
                mediaItem->setText(0, info.fileName());
                mediaItem->setText(1, info.suffix().toUpper());
                mediaItem->setData(0, Qt::UserRole, newPath);
                mediaItem->setToolTip(0, newPath);
            }
        }
        m_recentlyRelinkedMedia.append(QFileInfo(oldPath).fileName()
            + QStringLiteral(" → ") + newPath);
        ++relinked;
    }

    if (relinked > 0) m_projectDirty = true;
    statusBar()->showMessage(
        uiText("Automatically relinked %1 missing media file(s); %2 ambiguous match(es) skipped. Save the project to keep changes.")
            .arg(relinked).arg(ambiguous), 8000);
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (!event || !event->mimeData() || !event->mimeData()->hasUrls()) {
        if (event) event->ignore();
        return;
    }

    const QStringList supportedExtensions{
        "mp4", "mov", "mkv", "avi", "webm", "m4v", "mp3", "wav",
        "aac", "flac", "ogg", "png", "jpg", "jpeg", "tif", "tiff", "bmp"
    };
    for (const QUrl &url : event->mimeData()->urls()) {
        if (!url.isLocalFile()) continue;
        const QFileInfo info(url.toLocalFile());
        if (info.isFile() && supportedExtensions.contains(info.suffix().toLower())) {
            event->acceptProposedAction();
            return;
        }
    }
    event->ignore();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    if (!event || !event->mimeData() || !event->mimeData()->hasUrls()) {
        if (event) event->ignore();
        return;
    }

    int imported = 0;
    for (const QUrl &url : event->mimeData()->urls()) {
        if (!url.isLocalFile()) continue;
        const QString path = url.toLocalFile();
        const QFileInfo info(path);
        if (!info.isFile()) continue;
        const QString suffix = info.suffix().toLower();
        if (suffix != "mp4" && suffix != "mov" && suffix != "mkv"
            && suffix != "avi" && suffix != "webm" && suffix != "m4v"
            && suffix != "mp3" && suffix != "wav" && suffix != "aac"
            && suffix != "flac" && suffix != "ogg" && suffix != "png"
            && suffix != "jpg" && suffix != "jpeg" && suffix != "tif"
            && suffix != "tiff" && suffix != "bmp")
            continue;
        const int before = m_mediaPaths.size();
        addMediaPath(path);
        if (m_mediaPaths.size() > before) ++imported;
    }

    if (imported > 0) {
        statusBar()->showMessage(
            uiText("Imported %1 media item(s) by drag and drop").arg(imported), 5000);
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}

void MainWindow::addMediaPath(const QString &path)
{
    if (path.isEmpty()) return;
    for (const QString &existingPath : m_mediaPaths) {
        if (ProjectMediaPaths::refersToSamePath(existingPath, path))
            return;
    }
    m_mediaPaths.append(path);
    m_projectDirty = true;
    const QFileInfo info(path);
    const QString folderPath = info.absolutePath();
    QTreeWidgetItem *folderItem = nullptr;
    for (int row = 0; row < m_mediaList->topLevelItemCount(); ++row) {
        QTreeWidgetItem *candidate = m_mediaList->topLevelItem(row);
        if (candidate->data(0, Qt::UserRole + 1).toString() == folderPath) {
            folderItem = candidate;
            break;
        }
    }
    if (!folderItem) {
        folderItem = new QTreeWidgetItem(m_mediaList, {
            info.dir().dirName().isEmpty() ? folderPath : info.dir().dirName(), "Folder", ""
        });
        folderItem->setData(0, Qt::UserRole + 1, folderPath);
        folderItem->setToolTip(0, folderPath);
        folderItem->setExpanded(true);
    }
    auto *item = new QTreeWidgetItem(folderItem, {
        info.fileName(), info.suffix().toUpper(),
        info.exists() ? info.lastModified().toString("yyyy-MM-dd HH:mm") : QStringLiteral("Missing")
    });
    item->setData(0, Qt::UserRole, path);
    item->setData(0, Qt::UserRole + 3, info.fileName());
    item->setToolTip(0, path);
    const QPixmap thumb = ThumbnailCache::instance().thumbnail(path);
    if (!thumb.isNull()) item->setIcon(0, QIcon(thumb));
    if (!info.exists()) {
        item->setText(0, info.fileName() + " (missing)");
        item->setToolTip(0, "Original file is currently missing");
    }
}

void MainWindow::addSelectedMediaToTimeline()
{
    QList<QTreeWidgetItem *> selectedItems;
    for (QTreeWidgetItem *item : m_mediaList->selectedItems()) {
        if (item && item->parent()
            && !item->data(0, Qt::UserRole).toString().isEmpty())
            selectedItems.append(item);
    }

    if (selectedItems.isEmpty()) {
        QTreeWidgetItem *current = m_mediaList->currentItem();
        if (current && current->parent()
            && !current->data(0, Qt::UserRole).toString().isEmpty())
            selectedItems.append(current);
    }

    if (selectedItems.isEmpty()) {
        statusBar()->showMessage("Select one or more media files inside a folder first", 3500);
        return;
    }

    if (m_sequencePlaying) stopSequencePlayback(false);
    int added = 0;
    int missing = 0;
    for (QTreeWidgetItem *item : selectedItems) {
        const QString path = item->data(0, Qt::UserRole).toString();
        if (!QFileInfo::exists(path)) {
            ++missing;
            continue;
        }
        addSourceToTimeline(path);
        ++added;
    }

    if (added > 0) m_projectDirty = true;
    if (missing > 0) {
        statusBar()->showMessage(
            QString("Added %1 media item(s) to the timeline; skipped %2 missing file(s)")
                .arg(added).arg(missing), 6000);
    } else {
        statusBar()->showMessage(
            QString("Added %1 media item(s) to the timeline").arg(added), 4000);
    }
}

void MainWindow::addSourceToTimeline(const QString &path)
{
    // Marks only apply to the file they were set on, while it is still loaded.
    const qint64 duration = m_player->duration();
    if (m_sourceRange.isMarked() && path == m_sourceRangePath
        && m_player->source() == QUrl::fromLocalFile(path)) {
        const qint64 length = m_sourceRange.lengthMs(duration);
        if (length > 0) {
            m_timeline->addClip(path, -1, -1, m_sourceRange.startMs(), length, duration);
            return;
        }
    }
    m_timeline->addClip(path);
}

void MainWindow::updateSourceRangeLabel()
{
    const auto text = [this](qint64 ms) { return ms < 0 ? QString("--:--") : formatTime(ms); };
    m_sourceRangeLabel->setText(QString("IN %1   OUT %2")
        .arg(text(m_sourceRange.inMs), text(m_sourceRange.outMs)));
}

void MainWindow::createTitle()
{
    QDialog dialog(this);
    dialog.setWindowTitle("New Title");
    auto *form = new QFormLayout(&dialog);
    auto *text = new QPlainTextEdit(&dialog);
    text->setPlaceholderText("Title text");
    auto *size = new QSpinBox(&dialog);
    size->setRange(24, 300);
    size->setValue(96);
    auto *color = new QComboBox(&dialog);
    color->addItem("White", QColor(Qt::white));
    color->addItem("Yellow", QColor("#ffd84d"));
    color->addItem("Purple", QColor("#a77be8"));
    color->addItem("Black", QColor(Qt::black));
    auto *position = new QComboBox(&dialog);
    position->addItems({"Top", "Center", "Lower third"});
    position->setCurrentIndex(1);
    auto *seconds = new QSpinBox(&dialog);
    seconds->setRange(1, 600);
    seconds->setValue(5);
    seconds->setSuffix(" s");
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow("Text", text);
    form->addRow("Size", size);
    form->addRow("Color", color);
    form->addRow("Position", position);
    form->addRow("Duration", seconds);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted || text->toPlainText().trimmed().isEmpty()) return;

    if (m_sequencePlaying) stopSequencePlayback(false);
    // Titles go above the footage: the first of VIDEO 2 and 3 that is free here.
    const qint64 start = m_timeline->playheadMs();
    const qint64 duration = seconds->value() * 1000;
    int track = -1;
    for (int candidate = 1; candidate <= 2 && track < 0; ++candidate) {
        if (m_timeline->isTrackLocked(candidate)) continue;
        bool free = true;
        const QJsonArray clips = m_timeline->toJson();
        for (const QJsonValue &value : clips) {
            const QJsonObject clip = value.toObject();
            const qint64 clipStart = qRound64(clip.value("timelineStartMs").toDouble());
            const qint64 clipEnd = clipStart + qRound64(clip.value("durationMs").toDouble());
            if (clip.value("track").toInt() == candidate
                && clipStart < start + duration && start < clipEnd)
                free = false;
        }
        if (free) track = candidate;
    }
    if (track < 0) {
        statusBar()->showMessage("Free up VIDEO 2 or VIDEO 3 at the playhead first", 5000);
        return;
    }

    // Keep title pictures next to a saved project, otherwise in the app data folder.
    const QString base = m_projectPath.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        : QFileInfo(m_projectPath).absolutePath();
    const QString path = QDir(base).filePath(QString("Titles/title-%1.png")
        .arg(QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz")));
    const KadrisTitles::Title title{text->toPlainText().trimmed(), size->value(),
        color->currentData().value<QColor>(),
        static_cast<KadrisTitles::Position>(position->currentIndex())};
    if (!QDir().mkpath(QFileInfo(path).absolutePath())
        || !KadrisTitles::render(title).save(path)) {
        QMessageBox::warning(this, "New Title", "The title could not be saved to:\n" + path);
        return;
    }
    addMediaPath(path);
    m_timeline->addClip(path, track, start, 0, duration);
    m_projectDirty = true;
}

bool MainWindow::showSubtitleFrame(int slot, const QString &path, qint64 sourceMs)
{
    if (!path.endsWith("-subs.mov")) return false;
    auto cues = m_subtitleCues.find(path);
    if (cues == m_subtitleCues.end()) {
        QFile file(path.chopped(4) + ".srt");
        if (!file.open(QIODevice::ReadOnly)
            || file.size() <= 0 || file.size() > KadrisSubtitles::MaxSrtFileBytes)
            return false;
        cues = m_subtitleCues.insert(path,
            KadrisSubtitles::parseSrt(QString::fromUtf8(file.readAll())));
    }
    const int index = KadrisSubtitles::cueIndexAt(cues.value(), sourceMs);
    if (index < 0) {
        m_monitor->clearFrame(slot);
        return true;
    }
    const QString &text = cues.value().at(index).text;
    auto image = m_subtitleImages.find(text);
    if (image == m_subtitleImages.end()) {
        if (m_subtitleImages.size() > 32) m_subtitleImages.clear();
        image = m_subtitleImages.insert(text, KadrisSubtitles::renderCue(text));
    }
    m_monitor->setFrame(slot, image.value());
    return true;
}

void MainWindow::importSubtitles()
{
    const QString source = QFileDialog::getOpenFileName(this, "Import Subtitles", QString(),
        "SubRip subtitles (*.srt)");
    if (source.isEmpty()) return;
    QFile file(source);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, "Import Subtitles", "The file cannot be read:\n" + source);
        return;
    }
    if (file.size() <= 0 || file.size() > KadrisSubtitles::MaxSrtFileBytes) {
        QMessageBox::warning(this, "Import Subtitles",
            "The SRT file is empty or exceeds the 20 MB import limit.");
        return;
    }
    const QByteArray content = file.readAll();
    const auto cues = KadrisSubtitles::parseSrt(QString::fromUtf8(content));
    if (cues.isEmpty()) {
        QMessageBox::warning(this, "Import Subtitles", "No subtitles were found in this file.");
        return;
    }
    // SRT times are sequence times, so the clip starts at zero on VIDEO 3.
    bool occupied = m_timeline->isTrackLocked(2);
    const QJsonArray clips = m_timeline->toJson();
    for (const QJsonValue &value : clips)
        occupied = occupied || value.toObject().value("track").toInt() == 2;
    if (occupied) {
        QMessageBox::information(this, "Import Subtitles",
            "Subtitles need an empty, unlocked VIDEO 3 track.");
        return;
    }
    const QString ffmpeg = KadrisTools::findFfmpegExecutable(QCoreApplication::applicationDirPath());
    if (ffmpeg.isEmpty()) {
        QMessageBox::warning(this, "Import Subtitles", "FFmpeg is required to import subtitles.");
        return;
    }

    const QString base = m_projectPath.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        : QFileInfo(m_projectPath).absolutePath();
    const QString stem = QDir(base).filePath(QString("Titles/%1-%2-subs")
        .arg(QFileInfo(source).completeBaseName(),
             QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss")));
    QTemporaryDir work;
    QFile copy(stem + ".srt");
    if (!work.isValid() || !QDir().mkpath(QFileInfo(stem).absolutePath())
        || !copy.open(QIODevice::WriteOnly) || copy.write(content) != content.size()) {
        QMessageBox::warning(this, "Import Subtitles", "The subtitles could not be saved.");
        return;
    }
    copy.close();

    if (m_sequencePlaying) stopSequencePlayback(false);
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const QString list = KadrisSubtitles::writeConcatList(cues, work.path());
    const qint64 duration = cues.last().endMs;
    QProcess process;
    bool encoded = false;
    if (!list.isEmpty()) {
        QEventLoop loop;
        connect(&process, &QProcess::finished, &loop, &QEventLoop::quit);
        process.start(ffmpeg, KadrisSubtitles::encodeArguments(list,
            m_sequenceFpsNumerator, m_sequenceFpsDenominator, duration, stem + ".mov"));
        if (process.waitForStarted()) {
            if (process.state() != QProcess::NotRunning)
                loop.exec(QEventLoop::ExcludeUserInputEvents);
            encoded = process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
        }
    }
    QApplication::restoreOverrideCursor();
    if (!encoded) {
        QFile::remove(stem + ".mov");
        QMessageBox::warning(this, "Import Subtitles",
            "The subtitles could not be rendered.\n" + QString::fromUtf8(process.readAllStandardError()).right(600));
        return;
    }
    addMediaPath(stem + ".mov");
    m_timeline->addClip(stem + ".mov", 2, 0, 0, duration, duration);
    m_projectDirty = true;
}

void MainWindow::loadPreview(const QString &path)
{
    if (path != m_sourceRangePath) {
        m_sourceRange = SourceRange{};
        m_sourceRangePath = path;
        updateSourceRangeLabel();
    }
    stopSequencePlayback(false);
    m_monitor->clearAllFrames();
    m_monitor->setCaption(QFileInfo(path).fileName());
    if (!QFileInfo::exists(path)) {
        QMessageBox::warning(this, "Media Missing", "The selected source file cannot be found:\n" + path);
        return;
    }
    m_player->stop();
    m_player->setSource(QUrl::fromLocalFile(path));
    m_sourceLabel->setText(QFileInfo(path).fileName());
    m_inspectorLabel->setText(QString("Name: %1\nLocation: %2\nFormat: %3\n\n"
                                     "This is source playback. Multi-clip sequence playback "
                                     "is planned for a later milestone.")
        .arg(QFileInfo(path).fileName(), QFileInfo(path).absolutePath(),
             QFileInfo(path).suffix().toUpper()));
    statusBar()->showMessage("Source loaded. Press Play to preview.", 4000);
}

void MainWindow::playPause()
{
    if (m_player->source().isEmpty()) {
        statusBar()->showMessage("Load a media source before playback", 3000);
        return;
    }
    if (m_player->playbackState() == QMediaPlayer::PlayingState) m_player->pause();
    else m_player->play();
}

void MainWindow::stopPlayback()
{
    m_player->stop();
    m_player->setPosition(0);
}

void MainWindow::toggleSequencePlayback()
{
    if (m_sequencePlaying) {
        m_sequencePlaying = false;
        m_sequenceTimer->stop();
        m_sequenceClock.invalidate();
        for (int slot = 0; slot < 9; ++slot)
            m_videoTrackPlayers[slot]->pause();
        for (int track = 0; track < 8; ++track)
            m_audioTrackPlayers[track]->pause();
        m_sequenceButton->setText("Play Timeline");
        statusBar()->showMessage("Timeline playback paused", 3000);
        return;
    }

    if (m_timeline->sequenceDurationMs() <= 0) {
        statusBar()->showMessage("Add at least one clip to the timeline first", 4000);
        return;
    }

    if (m_sequencePositionMs >= m_timeline->sequenceDurationMs()) {
        m_sequencePositionMs = 0;
        m_timeline->setPlayheadMs(0);
    }

    m_player->stop();
    m_monitor->clearAllFrames();
    m_monitor->setCaption("Timeline playback");

    // Rebuild every active source from the current playhead. This also makes
    // pause -> seek -> resume start at the correct source positions.
    for (int slot = 0; slot < 9; ++slot) {
        m_videoTrackPlayers[slot]->stop();
        m_videoTrackPlayers[slot]->setSource(QUrl());
        m_activeVideoClipIds[slot] = -1;
        m_waitingForVideoTrack[slot] = false;
        m_failedVideoTrack[slot] = false;
    }
    for (int track = 0; track < 8; ++track) {
        m_audioTrackPlayers[track]->stop();
        m_audioTrackPlayers[track]->setSource(QUrl());
        m_activeAudioClipIds[track] = -1;
        m_waitingForAudioTrack[track] = false;
        m_failedAudioTrack[track] = false;
    }

    m_sequencePlaying = true;
    m_playButton->setEnabled(false);
    m_sequenceButton->setText("Pause Timeline");
    m_sequenceClockOriginMs = m_sequencePositionMs;
    m_sequenceClock.start();
    m_sequenceTimer->start();
    syncVideoTracks();
    syncAudioTracks();

    statusBar()->showMessage(
        "Timeline playback: video layers and synchronized AUDIO 1 / AUDIO 2 playback.",
        5500);
}

void MainWindow::stopSequencePlayback(bool resetToStart)
{
    m_sequencePlaying = false;
    m_multicamPreviousAngle = -1;
    m_multicamTransitionStartMs = -1;
    if (m_sequenceTimer) m_sequenceTimer->stop();
    m_sequenceClock.invalidate();

    for (int slot = 0; slot < 9; ++slot) {
        m_videoTrackPlayers[slot]->stop();
        m_videoTrackPlayers[slot]->setSource(QUrl());
        m_activeVideoClipIds[slot] = -1;
        m_waitingForVideoTrack[slot] = false;
        m_failedVideoTrack[slot] = false;
    }
    for (int track = 0; track < 8; ++track) {
        m_audioTrackPlayers[track]->stop();
        m_audioTrackPlayers[track]->setSource(QUrl());
        m_activeAudioClipIds[track] = -1;
        m_waitingForAudioTrack[track] = false;
        m_failedAudioTrack[track] = false;
    }

    if (m_monitor) {
        m_monitor->clearAllFrames();
        m_monitor->setCaption("Source and timeline preview");
    }
    if (m_sequenceButton) m_sequenceButton->setText("Play Timeline");
    if (m_playButton) m_playButton->setEnabled(true);

    if (resetToStart) {
        m_sequencePositionMs = 0;
        if (m_timeline) m_timeline->setPlayheadMs(0);
    }
    updateSequenceTimeLabel();
    refreshPausedTimelinePreview();
}

void MainWindow::tickSequencePlayback()
{
    if (!m_sequencePlaying || !m_sequenceClock.isValid()) return;

    const qint64 elapsed = m_sequenceClock.elapsed();
    if (elapsed < 0) return;

    // Drive the sequence from one monotonic clock origin, then quantize to
    // the 25 fps sequence timebase. This avoids cumulative timer-rounding drift.
    const FrameTimebase timebase(m_sequenceFpsNumerator, m_sequenceFpsDenominator);
    m_sequencePositionMs = timebase.frameToMilliseconds(
        timebase.millisecondsToFrame(m_sequenceClockOriginMs + elapsed));
    const qint64 sequenceEnd = m_timeline->sequenceDurationMs();
    if (m_sequencePositionMs >= sequenceEnd) {
        m_sequencePositionMs = sequenceEnd;
        m_timeline->setPlayheadMs(m_sequencePositionMs);
        updateSequenceTimeLabel();
        stopSequencePlayback(false);
        statusBar()->showMessage("Timeline playback finished", 4000);
        return;
    }

    m_updatingPlayheadFromPlayback = true;
    m_timeline->setPlayheadMs(m_sequencePositionMs);
    m_updatingPlayheadFromPlayback = false;
    updateSequenceTimeLabel();
    syncVideoTracks();
    syncAudioTracks();
}

void MainWindow::refreshPausedTimelinePreview()
{
    if (m_sequencePlaying || !m_timeline || !m_monitor) return;
    m_player->stop();
    m_monitor->setCaption("Timeline preview");

    for (int parentTrack = 0; parentTrack < 3; ++parentTrack) {
        const QVector<TimelineWidget::ClipInfo> clips =
            m_timeline->isTrackMuted(parentTrack) ? QVector<TimelineWidget::ClipInfo>()
                : m_timeline->clipsAtTimeOnTrack(m_sequencePositionMs, parentTrack);
        const bool multicamActive = std::any_of(clips.cbegin(), clips.cend(),
            [](const TimelineWidget::ClipInfo &clip) { return clip.multicamSource; });
        if (multicamActive) {
            m_monitor->setMulticamView(true, parentTrack, m_multicamActiveAngle);
            const qint64 elapsed = m_multicamTransitionStartMs < 0 ? -1
                : qMax<qint64>(0, m_sequencePositionMs - m_multicamTransitionStartMs);
            constexpr qint64 transitionDurationMs = 180;
            const qreal progress = elapsed < 0 ? 1.0
                : qBound<qreal>(0.0, static_cast<qreal>(elapsed) / transitionDurationMs, 1.0);
            m_monitor->setMulticamTransition(
                progress < 1.0 ? m_multicamPreviousAngle : -1, progress);
        } else if (parentTrack == 0) {
            m_monitor->setMulticamView(false, 0, m_multicamActiveAngle);
            m_monitor->setMulticamTransition(-1, 1.0);
        }
        for (int childLayer = 0; childLayer < 3; ++childLayer) {
            const int slot = parentTrack * 3 + childLayer;
            auto *player = m_videoTrackPlayers[slot];
            TimelineWidget::ClipInfo clip;
            bool found = false;
            for (const auto &candidate : clips) {
                const int candidateLayer = candidate.nestedTrack < 0 ? 0 : candidate.nestedTrack;
                if (candidateLayer == childLayer) {
                    clip = candidate; found = true;
                }
            }
            if (!found) {
                if (m_activeVideoClipIds[slot] != -1 || player->source().isValid()) {
                    player->stop(); player->setSource(QUrl());
                }
                m_activeVideoClipIds[slot] = -1;
                m_waitingForVideoTrack[slot] = false;
                m_failedVideoTrack[slot] = false;
                m_monitor->clearFrame(slot);
                continue;
            }

            // In a multicam source, embedded camera audio follows the active angle.
            // Keep every angle's video decoder alive for the monitor, but only unmute
            // the selected camera's audio stream.
            const qint64 multicamFadeElapsed = m_multicamTransitionStartMs < 0 ? -1
                : qMax<qint64>(0, m_sequencePositionMs - m_multicamTransitionStartMs);
            constexpr qint64 kMulticamAudioCrossfadeMs = 180;
            if (multicamFadeElapsed >= kMulticamAudioCrossfadeMs) {
                m_multicamPreviousAngle = -1;
                m_multicamTransitionStartMs = -1;
            }
            const double multicamAngleGain = TimelineWidget::multicamAudioCrossfadeGain(
                clip.multicamSource, clip.nestedTrack, m_multicamActiveAngle,
                m_multicamPreviousAngle, multicamFadeElapsed,
                kMulticamAudioCrossfadeMs, clip.audioMuted);
            const bool selectedMulticamAudio = multicamAngleGain > 0.0
                && !m_timeline->isTrackMuted(parentTrack) && !m_masterMuted;
            m_videoTrackAudioOutputs[slot]->setVolume(
                faderToLinearGain(clip.nestedContent ? clip.audioVolume
                    : m_timeline->evaluatedAudioVolume(clip.id, m_sequencePositionMs))
                * m_masterGain * static_cast<float>(multicamAngleGain));
            m_videoTrackAudioOutputs[slot]->setMuted(!selectedMulticamAudio);

            const int brightness = clip.nestedContent ? clip.brightness
                : m_timeline->evaluatedBrightness(clip.id, m_sequencePositionMs);
            const int contrast = clip.nestedContent ? clip.contrast
                : m_timeline->evaluatedContrast(clip.id, m_sequencePositionMs);
            const int saturation = clip.nestedContent ? clip.saturation
                : m_timeline->evaluatedSaturation(clip.id, m_sequencePositionMs);
            int scale = clip.scale, x = clip.positionX, y = clip.positionY;
            if (!clip.nestedContent)
                m_timeline->evaluatedTransform(clip.id, m_sequencePositionMs, &scale, &x, &y);
            m_monitor->setTrackTransform(slot, scale, x, y);
            const qint64 clipElapsedMs = qMax<qint64>(0,
                m_sequencePositionMs - clip.timelineStartMs);
            double transitionOpacity = 1.0;
            if (clip.videoTransitionInMs > 0) {
                transitionOpacity = KadrisAudio::videoCrossDissolveOpacity(
                    m_sequencePositionMs, clip.timelineStartMs,
                    clip.timelineStartMs + clip.videoTransitionInMs, true);
            } // Keep the outgoing layer opaque; the incoming layer fades over it.
            const double fadeGain = KadrisAudio::videoFadeOpacity(
                clipElapsedMs, clip.durationMs, clip.fadeInMs, clip.fadeOutMs);
            const int animatedOpacity = clip.nestedContent ? clip.opacity
                : m_timeline->evaluatedOpacity(clip.id, m_sequencePositionMs);
            m_monitor->setTrackOpacity(slot,
                qRound(animatedOpacity * fadeGain * transitionOpacity));
            m_monitor->setTrackBlendMode(slot, clip.blendMode);
            m_monitor->setTrackColorGrade(slot, brightness, contrast, saturation,
                clip.shadows, clip.midtones, clip.highlights, clip.redCurve,
                clip.greenCurve, clip.blueCurve);
            m_monitor->setTrackImageEffects(slot, clip.blur, clip.sharpen, clip.vignette);

            // Subtitle clips are drawn from their cue list, without a decoder.
            if (showSubtitleFrame(slot, clip.path, kadrisSourcePositionMilliseconds(
                    clip.sourceInMs, m_sequencePositionMs,
                    clip.timelineStartMs, clip.playbackRate))) {
                if (player->source().isValid()) player->setSource(QUrl());
                m_activeVideoClipIds[slot] = clip.id;
                m_waitingForVideoTrack[slot] = false;
                continue;
            }

            if (m_activeVideoClipIds[slot] == clip.id
                && !m_waitingForVideoTrack[slot] && !m_failedVideoTrack[slot]) {
                player->setPlaybackRate(clip.playbackRate);
                const qint64 source = kadrisSourcePositionMilliseconds(
                    clip.sourceInMs, m_sequencePositionMs,
                    clip.timelineStartMs, clip.playbackRate);
                player->setPosition(source);
                player->pause();
                continue;
            }
            player->stop();
            m_monitor->clearFrame(slot);
            m_activeVideoClipIds[slot] = clip.id;
            m_waitingForVideoTrack[slot] = false;
            m_failedVideoTrack[slot] = false;
            if (!QFileInfo::exists(clip.path)) {
                m_failedVideoTrack[slot] = true;
                m_videoTrackAudioOutputs[slot]->setMuted(true);
                statusBar()->showMessage(QString("Missing media on VIDEO %1: %2")
                    .arg(parentTrack + 1).arg(QFileInfo(clip.path).fileName()), 6000);
                continue;
            }
            if (KadrisMedia::isStillImage(clip.path)) {
                player->setSource(QUrl());
                m_monitor->setFrame(slot, QImage(clip.path));
                continue;
            }
            m_waitingForVideoTrack[slot] = true;
            player->setSource(QUrl::fromLocalFile(clip.path));
            handleVideoTrackStatus(slot);
        }
    }

    for (int track = 0; track < 8; ++track) {
        m_audioTrackPlayers[track]->pause();
        m_activeAudioClipIds[track] = -1;
        m_waitingForAudioTrack[track] = false;
        m_failedAudioTrack[track] = false;
    }
}

void MainWindow::stepSequenceFrame(int direction)
{
    if (m_sequencePlaying) {
        statusBar()->showMessage("Pause the timeline before frame stepping", 2500);
        return;
    }
    const FrameTimebase timebase(m_sequenceFpsNumerator, m_sequenceFpsDenominator);
    const qint64 currentFrame = timebase.millisecondsToFrame(m_sequencePositionMs);
    const qint64 targetFrame = qMax<qint64>(0, currentFrame + direction);
    const qint64 durationFrames = timebase.millisecondsToFrame(
        m_timeline->sequenceDurationMs());
    m_sequencePositionMs = timebase.frameToMilliseconds(
        qMin(targetFrame, durationFrames));
    m_timeline->setPlayheadMs(m_sequencePositionMs);
    updateSequenceTimeLabel();
    refreshPausedTimelinePreview();
}

void MainWindow::setSequenceFrameRate()
{
    const QStringList rates = {
        "24 fps", "25 fps", "30 fps", "50 fps", "60 fps",
        "29.97 fps (30000/1001)", "59.94 fps (60000/1001)"
    };
    QString currentRate = m_sequenceFpsDenominator == 1001
        ? (m_sequenceFpsNumerator == 30000 ? rates.at(5) : rates.at(6))
        : QString("%1 fps").arg(m_sequenceFpsNumerator);
    bool accepted = false;
    const QString selected = QInputDialog::getItem(
        this, "Sequence Settings", "Project frame rate:",
        rates, qMax(0, rates.indexOf(currentRate)), false, &accepted);
    if (!accepted || selected.isEmpty()) return;

    int numerator = 25, denominator = 1;
    if (selected == "24 fps") numerator = 24;
    else if (selected == "30 fps") numerator = 30;
    else if (selected == "50 fps") numerator = 50;
    else if (selected == "60 fps") numerator = 60;
    else if (selected == "29.97 fps (30000/1001)") { numerator = 30000; denominator = 1001; }
    else if (selected == "59.94 fps (60000/1001)") { numerator = 60000; denominator = 1001; }
    if (numerator == m_sequenceFpsNumerator && denominator == m_sequenceFpsDenominator) return;

    stopSequencePlayback(false);
    m_sequenceFpsNumerator = numerator;
    m_sequenceFpsDenominator = denominator;
    m_timeline->setFrameRate(numerator, denominator);
    m_sequencePositionMs = m_timeline->playheadMs();
    m_projectDirty = true;
    updateSequenceTimeLabel();
    refreshPausedTimelinePreview();
    statusBar()->showMessage(QString("Sequence frame rate set to %1").arg(selected), 4000);
}

void MainWindow::syncVideoTracks()
{
    if (!m_sequencePlaying) return;
    for (int parentTrack = 0; parentTrack < 3; ++parentTrack) {
        const QVector<TimelineWidget::ClipInfo> clips =
            m_timeline->isTrackMuted(parentTrack) ? QVector<TimelineWidget::ClipInfo>()
                : m_timeline->clipsAtTimeOnTrack(m_sequencePositionMs, parentTrack);
        const bool multicamActive = std::any_of(clips.cbegin(), clips.cend(),
            [](const TimelineWidget::ClipInfo &clip) { return clip.multicamSource; });
        if (multicamActive)
            m_monitor->setMulticamView(true, parentTrack, m_multicamActiveAngle);
        else if (parentTrack == 0)
            m_monitor->setMulticamView(false, 0, m_multicamActiveAngle);
        for (int childLayer = 0; childLayer < 3; ++childLayer) {
            const int slot = parentTrack * 3 + childLayer;
            auto *player = m_videoTrackPlayers[slot];
            TimelineWidget::ClipInfo clip;
            bool found = false;
            for (const auto &candidate : clips) {
                const int candidateLayer = candidate.nestedTrack < 0 ? 0 : candidate.nestedTrack;
                if (candidateLayer == childLayer) {
                    clip = candidate; found = true;
                }
            }
            if (!found) {
                m_videoTrackAudioOutputs[slot]->setMuted(true);
                if (m_activeVideoClipIds[slot] != -1) {
                    player->stop(); player->setSource(QUrl());
                    m_activeVideoClipIds[slot] = -1;
                    m_waitingForVideoTrack[slot] = false;
                    m_failedVideoTrack[slot] = false;
                    m_monitor->clearFrame(slot);
                }
                continue;
            }

            // Route embedded camera audio during active playback as well as paused preview.
            // Only the selected multicam angle may feed the program audio output.
            const bool selectedMulticamAudio =
                TimelineWidget::isMulticamAudioAngleActive(clip.multicamSource,
                    clip.nestedTrack, m_multicamActiveAngle, clip.audioMuted)
                && !m_timeline->isTrackMuted(parentTrack) && !m_masterMuted;
            m_videoTrackAudioOutputs[slot]->setVolume(
                faderToLinearGain(clip.nestedContent ? clip.audioVolume
                    : m_timeline->evaluatedAudioVolume(clip.id, m_sequencePositionMs))
                * m_masterGain);
            m_videoTrackAudioOutputs[slot]->setMuted(!selectedMulticamAudio);

            const int brightness = clip.nestedContent ? clip.brightness
                : m_timeline->evaluatedBrightness(clip.id, m_sequencePositionMs);
            const int contrast = clip.nestedContent ? clip.contrast
                : m_timeline->evaluatedContrast(clip.id, m_sequencePositionMs);
            const int saturation = clip.nestedContent ? clip.saturation
                : m_timeline->evaluatedSaturation(clip.id, m_sequencePositionMs);
            int scale = clip.scale, x = clip.positionX, y = clip.positionY;
            if (!clip.nestedContent)
                m_timeline->evaluatedTransform(clip.id, m_sequencePositionMs, &scale, &x, &y);
            m_monitor->setTrackTransform(slot, scale, x, y);
            double transitionOpacity = 1.0;
            if (clip.videoTransitionInMs > 0) {
                transitionOpacity = KadrisAudio::videoCrossDissolveOpacity(
                    m_sequencePositionMs, clip.timelineStartMs,
                    clip.timelineStartMs + clip.videoTransitionInMs, true);
            } // Keep the outgoing layer opaque; the incoming layer fades over it.
            const qint64 clipElapsedMs = qMax<qint64>(0,
                m_sequencePositionMs - clip.timelineStartMs);
            const double fadeGain = KadrisAudio::videoFadeOpacity(
                clipElapsedMs, clip.durationMs, clip.fadeInMs, clip.fadeOutMs);
            const int animatedOpacity = clip.nestedContent ? clip.opacity
                : m_timeline->evaluatedOpacity(clip.id, m_sequencePositionMs);
            m_monitor->setTrackOpacity(slot,
                qRound(animatedOpacity * fadeGain * transitionOpacity));
            m_monitor->setTrackBlendMode(slot, clip.blendMode);
            m_monitor->setTrackColorGrade(slot, brightness, contrast, saturation,
                clip.shadows, clip.midtones, clip.highlights, clip.redCurve,
                clip.greenCurve, clip.blueCurve);
            // Keep playback rendering consistent with the paused timeline preview.
            m_monitor->setTrackImageEffects(slot, clip.blur, clip.sharpen, clip.vignette);

            // Subtitle clips are drawn from their cue list, without a decoder.
            if (showSubtitleFrame(slot, clip.path, kadrisSourcePositionMilliseconds(
                    clip.sourceInMs, m_sequencePositionMs,
                    clip.timelineStartMs, clip.playbackRate))) {
                if (player->source().isValid()) player->setSource(QUrl());
                m_activeVideoClipIds[slot] = clip.id;
                m_waitingForVideoTrack[slot] = false;
                continue;
            }

            if (m_activeVideoClipIds[slot] == clip.id) {
                player->setPlaybackRate(clip.playbackRate);
                if (m_waitingForVideoTrack[slot]) {
                    handleVideoTrackStatus(slot);
                } else if (!m_failedVideoTrack[slot]) {
                    const qint64 source = kadrisSourcePositionMilliseconds(
                        clip.sourceInMs, m_sequencePositionMs,
                        clip.timelineStartMs, clip.playbackRate);
                    if (player->playbackState() == QMediaPlayer::PlayingState) {
                        // Avoid repeatedly seeking a decoder for small scheduling jitter.
                        // The old two-frame threshold could trigger corrective seeks almost
                        // continuously when the decoder reports slightly behind real time.
                        // Four frames keeps A/V picture alignment tight while allowing normal
                        // decoder buffering to proceed without unnecessary seek churn.
                        const qint64 videoSyncToleranceMs =
                            FrameTimebase(m_sequenceFpsNumerator,
                                m_sequenceFpsDenominator).frameWindowMilliseconds(4);
                        if (kadrisPlaybackPositionNeedsCorrection(
                                player->position(), source, videoSyncToleranceMs))
                            player->setPosition(source);
                    } else {
                        player->setPosition(source);
                        player->play();
                    }
                }
                continue;
            }

            player->stop();
            m_monitor->clearFrame(slot);
            m_activeVideoClipIds[slot] = clip.id;
            m_waitingForVideoTrack[slot] = false;
            m_failedVideoTrack[slot] = false;
            if (!QFileInfo::exists(clip.path)) {
                m_failedVideoTrack[slot] = true;
                m_videoTrackAudioOutputs[slot]->setMuted(true);
                statusBar()->showMessage(QString("Missing media on VIDEO %1: %2")
                    .arg(parentTrack + 1).arg(QFileInfo(clip.path).fileName()), 6000);
                continue;
            }
            if (KadrisMedia::isStillImage(clip.path)) {
                player->setSource(QUrl());
                m_monitor->setFrame(slot, QImage(clip.path));
                continue;
            }
            m_waitingForVideoTrack[slot] = true;
            player->setSource(QUrl::fromLocalFile(clip.path));
            handleVideoTrackStatus(slot);
        }
    }
}

void MainWindow::handleVideoTrackStatus(int slot)
{
    if (slot < 0 || slot >= 9) return;
    QMediaPlayer *player = m_videoTrackPlayers[slot];
    const int parentTrack = slot / 3;
    const int childLayer = slot % 3;
    const auto findClip = [this, parentTrack, childLayer](TimelineWidget::ClipInfo *out) {
        const auto clips = m_timeline->clipsAtTimeOnTrack(m_sequencePositionMs, parentTrack);
        for (const auto &candidate : clips) {
            const int layer = candidate.nestedTrack < 0 ? 0 : candidate.nestedTrack;
            if (layer == childLayer) {
                if (out) *out = candidate;
                return true;
            }
        }
        return false;
    };
    const auto status = player->mediaStatus();
    if (status == QMediaPlayer::EndOfMedia && !m_waitingForVideoTrack[slot]) {
        m_failedVideoTrack[slot] = true;
        m_monitor->clearFrame(slot);
        return;
    }
    if (!m_waitingForVideoTrack[slot]) return;
    if (status == QMediaPlayer::LoadedMedia || status == QMediaPlayer::BufferedMedia) {
        TimelineWidget::ClipInfo clip;
        if (!findClip(&clip) || clip.id != m_activeVideoClipIds[slot]) {
            m_waitingForVideoTrack[slot] = false;
            return;
        }
        const qint64 source = kadrisSourcePositionMilliseconds(
            clip.sourceInMs, m_sequencePositionMs,
            clip.timelineStartMs, clip.playbackRate);
        player->setPlaybackRate(clip.playbackRate);
        player->setPosition(source);
        m_waitingForVideoTrack[slot] = false;
        if (m_sequencePlaying) player->play(); else player->pause();
    } else if (status == QMediaPlayer::InvalidMedia || status == QMediaPlayer::EndOfMedia) {
        m_waitingForVideoTrack[slot] = false;
        m_failedVideoTrack[slot] = true;
        m_monitor->clearFrame(slot);
        statusBar()->showMessage(QString("Could not load VIDEO %1 layer %2")
            .arg(parentTrack + 1).arg(childLayer + 1), 6000);
    }
}

void MainWindow::applyAudioMixerState()
{
    const bool anySolo = m_audioTrackSolo[0] || m_audioTrackSolo[1];
    constexpr int firstAudioTrack = 3;
    QVector<QPair<int, TimelineWidget::ClipInfo>> activeClips;
    if (m_timeline) {
        for (int parentIndex = 0; parentIndex < 2; ++parentIndex) {
            const int parentTrack = firstAudioTrack + parentIndex;
            if (m_audioTrackMuted[parentIndex] || m_timeline->isTrackMuted(parentTrack))
                continue;
            const auto clips = m_timeline->clipsAtTimeOnTrack(
                m_sequencePositionMs, parentTrack);
            for (const auto &clip : clips)
                activeClips.append(qMakePair(parentIndex, clip));
        }
    }

    for (int slot = 0; slot < 8; ++slot) {
        const int parentIndex = slot / 4;
        const int childLayer = (slot % 4) / 2;
        QAudioOutput *output = m_audioTrackOutputs[slot];
        if (!output) continue;
        const bool mutedBySolo = anySolo && !m_audioTrackSolo[parentIndex];
        float clipGain = 1.0f;
        bool clipMuted = false;
        const TimelineWidget::ClipInfo *activeClip = nullptr;
        for (const auto &entry : activeClips) {
            const auto &candidate = entry.second;
            const int candidateLayer = candidate.nestedTrack < 0
                ? 0 : candidate.nestedTrack - 3;
            if (entry.first == parentIndex && candidateLayer == childLayer
                && candidate.id == m_activeAudioClipIds[slot]) {
                activeClip = &candidate;
                break;
            }
        }

        if (activeClip) {
            int evaluatedVolume = activeClip->audioVolume;
            const auto &volumeFrames = activeClip->audioVolumeAutomation;
            if (!volumeFrames.isEmpty()) {
                const double position = static_cast<double>(m_sequencePositionMs);
                if (position <= volumeFrames.first().timeMs) {
                    evaluatedVolume = qRound(volumeFrames.first().value);
                } else if (position >= volumeFrames.last().timeMs) {
                    evaluatedVolume = qRound(volumeFrames.last().value);
                } else {
                    for (int frameIndex = 1; frameIndex < volumeFrames.size(); ++frameIndex) {
                        const auto &left = volumeFrames.at(frameIndex - 1);
                        const auto &right = volumeFrames.at(frameIndex);
                        if (position <= right.timeMs) {
                            const double span = right.timeMs - left.timeMs;
                            const double amount = span <= 0.0 ? 0.0
                                : (position - left.timeMs) / span;
                            const double eased = TimelineWidget::evaluateKeyframeInterpolation(
                                amount, left.interpolation, left.bezierX1, left.bezierY1,
                                left.bezierX2, left.bezierY2);
                            evaluatedVolume = qRound(left.value
                                + (right.value - left.value) * eased);
                            break;
                        }
                    }
                }
            }
            clipGain = qBound(0, evaluatedVolume, 100) / 100.0f;
            clipMuted = activeClip->audioMuted || activeClip->nestedTrackMuted;
            const qint64 localMs = qMax<qint64>(
                0, m_sequencePositionMs - activeClip->timelineStartMs);
            if (activeClip->fadeInMs > 0 && localMs < activeClip->fadeInMs)
                clipGain *= static_cast<float>(localMs) / activeClip->fadeInMs;
            const qint64 remainingMs = qMax<qint64>(
                0, activeClip->durationMs - localMs);
            if (activeClip->fadeOutMs > 0 && remainingMs < activeClip->fadeOutMs)
                clipGain *= static_cast<float>(remainingMs) / activeClip->fadeOutMs;

            const qint64 currentEnd = activeClip->timelineStartMs + activeClip->durationMs;
            for (const auto &entry : activeClips) {
                const auto &other = entry.second;
                if (other.id == activeClip->id
                    || other.audioMuted || other.nestedTrackMuted) continue;
                const bool sameParent = entry.first == parentIndex;
                if (sameParent && other.nestedTrack != activeClip->nestedTrack)
                    continue;
                const qint64 otherEnd = other.timelineStartMs + other.durationMs;
                const qint64 overlapStart = qMax(
                    activeClip->timelineStartMs, other.timelineStartMs);
                const qint64 overlapEnd = qMin(currentEnd, otherEnd);
                if (overlapEnd <= overlapStart
                    || m_sequencePositionMs < overlapStart
                    || m_sequencePositionMs > overlapEnd)
                    continue;
                const bool incoming = activeClip->timelineStartMs
                    >= other.timelineStartMs;
                clipGain *= static_cast<float>(
                    KadrisAudio::equalPowerCrossfadeGain(
                        m_sequencePositionMs, overlapStart, overlapEnd, incoming));
                break;
            }
        }

        output->setVolume(qBound(0.0f,
            m_audioTrackGains[parentIndex] * m_masterGain * clipGain, 1.0f));
        output->setMuted(m_masterMuted || m_audioTrackMuted[parentIndex] || mutedBySolo
            || clipMuted || (m_timeline
                && m_timeline->isTrackMuted(firstAudioTrack + parentIndex)));
    }
}

void MainWindow::syncAudioTracks()
{
    if (!m_sequencePlaying) return;
    constexpr int firstAudioTrack = 3;
    for (int parentIndex = 0; parentIndex < 2; ++parentIndex) {
        const int timelineTrack = firstAudioTrack + parentIndex;
        const auto clips = (m_audioTrackMuted[parentIndex]
            || m_timeline->isTrackMuted(timelineTrack))
            ? QVector<TimelineWidget::ClipInfo>()
            : m_timeline->clipsAtTimeOnTrack(m_sequencePositionMs, timelineTrack);

        for (int childLayer = 0; childLayer < 2; ++childLayer) {
            QVector<TimelineWidget::ClipInfo> candidates;
            for (const auto &candidate : clips) {
                const int candidateLayer = candidate.nestedTrack < 0
                    ? 0 : candidate.nestedTrack - 3;
                if (candidateLayer == childLayer)
                    candidates.append(candidate);
            }
            // Two independent decoders per child layer permit a genuine
            // overlap between clips on the same timeline audio track.
            for (int overlapSlot = 0; overlapSlot < 2; ++overlapSlot) {
                const int slot = parentIndex * 4 + childLayer * 2 + overlapSlot;
                QMediaPlayer *player = m_audioTrackPlayers[slot];
                const bool found = overlapSlot < candidates.size();
                if (!found) {
                    if (m_activeAudioClipIds[slot] != -1) {
                        player->stop();
                        player->setSource(QUrl());
                    }
                    m_activeAudioClipIds[slot] = -1;
                    m_waitingForAudioTrack[slot] = false;
                    m_failedAudioTrack[slot] = false;
                    continue;
                }

                const TimelineWidget::ClipInfo &clip = candidates.at(overlapSlot);
                const qint64 sourcePosition = kadrisSourcePositionMilliseconds(
                    clip.sourceInMs, m_sequencePositionMs,
                    clip.timelineStartMs, clip.playbackRate);
                if (clip.id == m_activeAudioClipIds[slot]) {
                    player->setPlaybackRate(clip.playbackRate);
                    if (m_waitingForAudioTrack[slot]) {
                        handleAudioTrackStatus(slot);
                        continue;
                    }
                    if (m_failedAudioTrack[slot]) continue;
                    if (player->duration() > 0 && sourcePosition >= player->duration()) {
                        player->stop();
                        m_failedAudioTrack[slot] = true;
                        continue;
                    }
                    if (player->playbackState() == QMediaPlayer::PlayingState) {
                        // Correct audible drift within a 40 ms window while
                        // avoiding seeks for small decoder-clock variations.
                        if (kadrisPlaybackPositionNeedsCorrection(
                                player->position(), sourcePosition, 40))
                            player->setPosition(sourcePosition);
                    } else {
                        player->setPosition(qMax<qint64>(0, sourcePosition));
                        player->play();
                    }
                    continue;
                }

                player->stop();
                m_activeAudioClipIds[slot] = clip.id;
                m_waitingForAudioTrack[slot] = false;
                m_failedAudioTrack[slot] = false;
                if (!QFileInfo::exists(clip.path)) {
                    m_failedAudioTrack[slot] = true;
                    statusBar()->showMessage(QString("Missing media on AUDIO %1: %2")
                        .arg(parentIndex + 1).arg(QFileInfo(clip.path).fileName()), 6000);
                    continue;
                }
                m_waitingForAudioTrack[slot] = true;
                player->setSource(QUrl::fromLocalFile(clip.path));
                handleAudioTrackStatus(slot);
            }
        }
    }
    applyAudioMixerState();
}

void MainWindow::handleAudioTrackStatus(int slot)
{
    if (slot < 0 || slot >= 8 || !m_sequencePlaying) return;
    QMediaPlayer *player = m_audioTrackPlayers[slot];
    const QMediaPlayer::MediaStatus status = player->mediaStatus();
    if (status == QMediaPlayer::EndOfMedia && !m_waitingForAudioTrack[slot]) {
        m_failedAudioTrack[slot] = true; return;
    }
    if (!m_waitingForAudioTrack[slot]) return;
    if (status == QMediaPlayer::LoadedMedia || status == QMediaPlayer::BufferedMedia) {
        constexpr int firstAudioTrack = 3;
        const int parentIndex = slot / 4;
        const int childLayer = (slot % 4) / 2;
        const auto clips = m_timeline->clipsAtTimeOnTrack(
            m_sequencePositionMs, firstAudioTrack + parentIndex);
        TimelineWidget::ClipInfo clip;
        bool found = false;
        for (const auto &candidate : clips) {
            const int candidateLayer = candidate.nestedTrack < 0 ? 0 : candidate.nestedTrack - 3;
            if (candidateLayer == childLayer && candidate.id == m_activeAudioClipIds[slot]) {
                clip = candidate; found = true; break;
            }
        }
        if (!found) { m_waitingForAudioTrack[slot] = false; return; }
        const qint64 sourcePosition = kadrisSourcePositionMilliseconds(
                            clip.sourceInMs, m_sequencePositionMs,
                            clip.timelineStartMs, clip.playbackRate);
        if (player->duration() > 0 && sourcePosition >= player->duration()) {
            m_waitingForAudioTrack[slot] = false; m_failedAudioTrack[slot] = true; return;
        }
        player->setPlaybackRate(clip.playbackRate);
        player->setPosition(qMax<qint64>(0, sourcePosition));
        m_waitingForAudioTrack[slot] = false;
        player->play();
    } else if (status == QMediaPlayer::InvalidMedia || status == QMediaPlayer::EndOfMedia) {
        m_waitingForAudioTrack[slot] = false; m_failedAudioTrack[slot] = true;
        statusBar()->showMessage(QString("Could not play nested audio layer %1").arg(slot + 1), 6000);
    }
}

void MainWindow::updateSequenceTimeLabel()
{
    if (m_sequenceTimeLabel) {
        const FrameTimebase timebase(m_sequenceFpsNumerator, m_sequenceFpsDenominator);
        m_sequenceTimeLabel->setText(QString::fromStdString(
            timebase.timecode(timebase.millisecondsToFrame(m_sequencePositionMs))));
    }
}

void MainWindow::updatePosition(qint64 position)
{
    if (!m_seekSlider->isSliderDown()) m_seekSlider->setValue(static_cast<int>(position));
    m_timeLabel->setText(formatTime(position) + " / " + formatTime(m_player->duration()));
}

void MainWindow::updateDuration(qint64 duration)
{
    m_seekSlider->setRange(0, static_cast<int>(qMin<qint64>(duration, 2147483647)));
    m_timeLabel->setText(formatTime(m_player->position()) + " / " + formatTime(duration));
}

QString MainWindow::formatTime(qint64 milliseconds) const
{
    const qint64 secondsTotal = qMax<qint64>(0, milliseconds) / 1000;
    return QString("%1:%2").arg(secondsTotal / 60, 2, 10, QChar('0'))
                           .arg(secondsTotal % 60, 2, 10, QChar('0'));
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_exportQueueRunner && m_exportQueueRunner->isRunning()) {
        QMessageBox::information(this, uiText("Export in progress"),
            uiText("Wait for the current queued export to finish before closing KadrisStudio."));
        event->ignore();
        return;
    }
    if (m_projectDirty) {
        QMessageBox prompt(this);
        prompt.setIcon(QMessageBox::Warning);
        prompt.setWindowTitle(uiText("Unsaved Changes"));
        prompt.setText(uiText("This project has unsaved changes. Do you want to save before closing?"));
        auto *saveButton = prompt.addButton(uiText("Save"), QMessageBox::AcceptRole);
        auto *discardButton = prompt.addButton(uiText("Discard"), QMessageBox::DestructiveRole);
        auto *cancelButton = prompt.addButton(uiText("Cancel"), QMessageBox::RejectRole);
        prompt.setDefaultButton(qobject_cast<QPushButton *>(saveButton));
        prompt.exec();

        if (prompt.clickedButton() == cancelButton) {
            event->ignore();
            return;
        }
        if (prompt.clickedButton() == saveButton) {
            saveProject();
            // Save As can be cancelled, and a failed save must never close the app.
            if (m_projectDirty) {
                event->ignore();
                return;
            }
        } else if (prompt.clickedButton() == discardButton) {
            if (!m_projectPath.isEmpty())
                QFile::remove(m_projectPath + ".autosave");
            QFile::remove(untitledRecoveryPath());
            m_projectDirty = false;
        }
    }

    // Keep the export queue and custom panel layout between sessions.
    QSettings settings;
    persistExportQueue();
    settings.setValue("Workspace/Layout", saveState(1));
    settings.sync();
    QMainWindow::closeEvent(event);
}

void MainWindow::updateWindowTitle()
{
    const QString name = m_projectPath.isEmpty()
        ? "Untitled Project" : QFileInfo(m_projectPath).fileName();
    setWindowTitle(name + " — Kadris Studio");
}


void MainWindow::openExportQueue()
{
    QJsonObject jobSettings;
    jobSettings.insert("schemaVersion", 1);
    jobSettings.insert("timeline", QJsonArray::fromVariantList(
        m_timeline->toJson().toVariantList()));
    jobSettings.insert("fpsNumerator", m_sequenceFpsNumerator);
    jobSettings.insert("fpsDenominator", m_sequenceFpsDenominator);
    ExportQueueDialog dialog(m_exportQueue, jobSettings, [this]() {
        if (m_exportQueueRunner && m_exportQueueRunner->isRunning())
            m_exportQueueRunner->cancel();
    }, this);
    dialog.exec();
    persistExportQueue();
    startNextExportQueueJob();
}

void MainWindow::persistExportQueue()
{
    QSettings settings;
    settings.setValue("ExportQueue/Jobs",
        QJsonDocument(m_exportQueue.toJson()).toJson(QJsonDocument::Compact));
    settings.sync();
}

void MainWindow::startNextExportQueueJob()
{
    if (!m_exportQueueRunner || m_exportQueueRunner->isRunning()
        || m_exportQueue.hasRunningJob())
        return;

    const int index = m_exportQueue.startNext();
    if (index < 0) return;
    m_activeExportQueueIndex = index;
    persistExportQueue();

    const ExportQueue::Job job = m_exportQueue.jobs().at(index);
    QString error;
    if (!m_exportQueueRunner->start(job.settings, job.outputPath, &error)) {
        m_exportQueue.finish(index, false, error);
        m_activeExportQueueIndex = -1;
        persistExportQueue();
        statusBar()->showMessage(QString("%1: %2")
            .arg(uiText("Queued export could not start"), error), 8000);
        QTimer::singleShot(0, this, &MainWindow::startNextExportQueueJob);
    }
}

void MainWindow::exportVideo()
{
    const QString language = qApp->property("kadrisLanguage").toString();
    const auto tr = [language](const QString &source) {
        return KadrisLanguage::uiText(language, source);
    };
    if (m_exportProcess) {
        statusBar()->showMessage(tr("An export is already running"), 3500);
        return;
    }

    const QString ffmpeg = KadrisTools::findFfmpegExecutable(QCoreApplication::applicationDirPath());
    if (ffmpeg.isEmpty()) {
        QMessageBox::warning(this, tr("Export Video"),
            tr("FFmpeg was not found. Place ffmpeg.exe beside KadrisStudio, in ffmpeg\\bin or tools\\ffmpeg\\bin, or install it and add its folder to PATH."));
        return;
    }

    // Export profiles are stored per user and can be reused in later sessions.
    QSettings settings;
    const QString profileRoot = "ExportProfiles";
    QStringList profileNames = {"Balanced (Full HD)", "Web (HD)", "Archive (4K)"};
    settings.beginGroup(profileRoot);
    const QStringList savedProfiles = settings.childGroups();
    settings.endGroup();
    for (const QString &name : savedProfiles)
        if (!profileNames.contains(name)) profileNames << name;

    bool accepted = false;
    const QString selectedProfile = QInputDialog::getItem(
        this, tr("Export Profiles"), tr("Load an export profile:"), profileNames, 0, false, &accepted);
    if (!accepted) return;

    int profileWidth = 1920;
    int profileHeight = 1080;
    int profileCrf = 23;
    QString profilePreset = "medium";
    int profileAudioBitrate = 192;
    int profileAudioSampleRate = 48000;
    if (selectedProfile == "Web (HD)") {
        profileWidth = 1280; profileHeight = 720;
        profileCrf = 26; profilePreset = "fast";
        profileAudioBitrate = 128;
    } else if (selectedProfile == "Archive (4K)") {
        profileWidth = 3840; profileHeight = 2160;
        profileCrf = 18; profilePreset = "slow";
        profileAudioBitrate = 320;
    } else if (savedProfiles.contains(selectedProfile)) {
        settings.beginGroup(profileRoot + "/" + selectedProfile);
        profileWidth = settings.value("width", 1920).toInt();
        profileHeight = settings.value("height", 1080).toInt();
        profileCrf = settings.value("crf", 23).toInt();
        profilePreset = settings.value("preset", "medium").toString();
        profileAudioBitrate = settings.value("audioBitrate", 192).toInt();
        profileAudioSampleRate = settings.value("audioSampleRate", 48000).toInt();
        settings.endGroup();
    }

    const QStringList resolutions = {
        "1920 × 1080 (Full HD)", "1280 × 720 (HD)", "3840 × 2160 (4K)"
    };
    int resolutionIndex = profileWidth == 1280 ? 1 : (profileWidth == 3840 ? 2 : 0);
    const QString resolution = QInputDialog::getItem(
        this, tr("Export Settings"), tr("Resolution:"), resolutions, resolutionIndex, false, &accepted);
    if (!accepted) return;

    int width = 1920;
    int height = 1080;
    if (resolution.startsWith("1280")) {
        width = 1280;
        height = 720;
    } else if (resolution.startsWith("3840")) {
        width = 3840;
        height = 2160;
    }

    const QStringList qualityOptions = {
        "Best quality (larger file)", "High quality (balanced)",
        "Smaller file (faster export)"
    };
    const int qualityIndex = profileCrf <= 20 ? 0 : (profileCrf >= 27 ? 2 : 1);
    const QString quality = QInputDialog::getItem(
        this, tr("Export Settings"), tr("Encoding quality:"), qualityOptions, qualityIndex, false, &accepted);
    if (!accepted) return;
    int qualityCrf = profileCrf;
    QString encodingPreset = profilePreset;
    if (quality.startsWith("Best")) {
        qualityCrf = 18;
        encodingPreset = "slow";
    } else if (quality.startsWith("Smaller")) {
        qualityCrf = 28;
        encodingPreset = "fast";
    }

    const QStringList audioBitrateOptions = {
        "96 kbps", "128 kbps", "160 kbps", "192 kbps", "256 kbps", "320 kbps"
    };
    const int bitrateIndex = audioBitrateOptions.indexOf(QString("%1 kbps").arg(profileAudioBitrate));
    const QString audioBitrate = QInputDialog::getItem(
        this, tr("Export Audio Settings"), tr("AAC audio bitrate:"), audioBitrateOptions,
        qMax(0, bitrateIndex), false, &accepted);
    if (!accepted) return;
    const int audioBitrateKbps = audioBitrate.section(' ', 0, 0).toInt();

    const QStringList audioSampleRateOptions = {"44.1 kHz", "48 kHz"};
    const QString audioSampleRate = QInputDialog::getItem(
        this, tr("Export Audio Settings"), tr("Audio sample rate:"), audioSampleRateOptions,
        profileAudioSampleRate == 44100 ? 0 : 1, false, &accepted);
    if (!accepted) return;
    const int audioSampleRateHz = audioSampleRate.startsWith("44.1") ? 44100 : 48000;

    const QString newProfileName = QInputDialog::getText(
        this, tr("Save Export Profile"), tr("Save these settings as a profile? Enter a name (leave blank to skip):"));
    if (!newProfileName.trimmed().isEmpty()) {
        settings.beginGroup(profileRoot + "/" + newProfileName.trimmed());
        settings.setValue("width", width);
        settings.setValue("height", height);
        settings.setValue("crf", qualityCrf);
        settings.setValue("preset", encodingPreset);
        settings.setValue("audioBitrate", audioBitrateKbps);
        settings.setValue("audioSampleRate", audioSampleRateHz);
        settings.endGroup();
        settings.sync();
        if (settings.status() != QSettings::NoError) {
            QMessageBox::warning(this, tr("Export Profiles"),
                tr("The profile could not be saved to your user settings."));
        }
    }

    QString outputPath = QFileDialog::getSaveFileName(
        this, tr("Export Video"), "KadrisStudio-Export.mp4",
        "MP4 Video (*.mp4)");
    if (outputPath.isEmpty()) return;
    if (QFileInfo(outputPath).suffix().compare("mp4", Qt::CaseInsensitive) != 0)
        outputPath += ".mp4";

    QString outputPathError;
    if (!FfmpegExport::validateOutputPath(m_timeline->toJson(), outputPath, &outputPathError)) {
        QMessageBox::warning(this, tr("Export Video"), tr("%1").arg(outputPathError));
        return;
    }

    // Render beside the destination; keep an existing export until validation succeeds.
    const QString tempOutputPath = outputPath + ".kadris-render-"
        + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".mp4";

    QStringList arguments;
    QString error;
    if (!FfmpegExport::buildArguments(
            m_timeline->toJson(), width, height,
            m_sequenceFpsNumerator, m_sequenceFpsDenominator,
            tempOutputPath, &arguments, &error, qualityCrf, encodingPreset,
            audioBitrateKbps, audioSampleRateHz)) {
        QMessageBox::warning(this, tr("Export Video"),
            tr("The timeline cannot be exported yet:") + "\n\n" + error);
        return;
    }

    qint64 totalDurationMs = 0;
    for (const QJsonValue &value : m_timeline->toJson()) {
        if (!value.isObject()) continue;
        const QJsonObject clip = value.toObject();
        totalDurationMs = qMax(totalDurationMs,
            static_cast<qint64>(clip.value("timelineStartMs").toDouble())
            + static_cast<qint64>(clip.value("durationMs").toDouble()));
    }
    if (totalDurationMs <= 0) totalDurationMs = 1;

    // FFmpeg reports machine-readable progress on stdout; keep diagnostics on stderr.
    arguments.insert(0, "-progress");
    arguments.insert(1, "pipe:1");
    arguments.insert(2, "-nostats");

    auto *process = new QProcess(this);
    m_exportProcess = process;
    m_exportCancelled = false;
    auto *progress = new QProgressDialog(
        tr("Rendering your timeline to MP4… 0%"), tr("Cancel Export"), 0, 1000, this);
    m_exportProgress = progress;
    progress->setWindowTitle(tr("KadrisStudio Export"));
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(0);
    progress->setAutoClose(false);
    progress->setAutoReset(false);
    connect(progress, &QProgressDialog::canceled, this, [this, process, tr]() {
        m_exportCancelled = true;
        statusBar()->showMessage(tr("Cancelling export…"), 3000);
        process->kill();
    });

    connect(process, &QProcess::readyReadStandardOutput, this,
        [process, progress, totalDurationMs, tr, pending = QString()]() mutable {
            pending += QString::fromLocal8Bit(process->readAllStandardOutput());
            while (true) {
                const int newline = pending.indexOf('\n');
                if (newline < 0) break;
                const QString line = pending.left(newline).trimmed();
                pending.remove(0, newline + 1);

                qint64 renderedUs = -1;
                if (line.startsWith("out_time_us=")) {
                    bool ok = false;
                    renderedUs = line.mid(QStringLiteral("out_time_us=").size()).toLongLong(&ok);
                    if (!ok) renderedUs = -1;
                } else if (line.startsWith("out_time=")) {
                    const std::string timestamp =
                        line.mid(QStringLiteral("out_time=").size()).toStdString();
                    renderedUs = KadrisExportProgress::parseTimestampMicroseconds(timestamp);
                } else if (line == "progress=end") {
                    progress->setValue(1000);
                    progress->setLabelText(tr("Rendering your timeline to MP4… 100%"));
                }

                if (renderedUs >= 0) {
                    const int value =
                        KadrisExportProgress::toPermille(renderedUs, totalDurationMs);
                    progress->setValue(value);
                    progress->setLabelText(
                        tr("Rendering your timeline to MP4… %1%").arg(value / 10.0, 0, 'f', 1));
                }
            }
        });

    connect(process,
        qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
        this, [this, process, progress, outputPath, tempOutputPath, ffmpeg, totalDurationMs, tr](
                int exitCode, QProcess::ExitStatus exitStatus) {
            const QString diagnostics =
                QString::fromLocal8Bit(process->readAllStandardError()).trimmed();
            progress->close();
            m_exportProgress = nullptr;
            m_exportProcess = nullptr;
            process->deleteLater();
            progress->deleteLater();

            const bool cancelled = m_exportCancelled;
            m_exportCancelled = false;
            const bool ffmpegSucceeded = exitStatus == QProcess::NormalExit && exitCode == 0
                && QFileInfo::exists(tempOutputPath) && QFileInfo(tempOutputPath).size() > 0;
            bool succeeded = false;
            QString verificationError;
            if (ffmpegSucceeded) {
                const QString ffprobe = KadrisTools::findFfprobeExecutable(ffmpeg);
                if (ffprobe.isEmpty()) {
                    verificationError = "FFprobe was not found; the exported MP4 could not be verified.";
                } else {
                    QProcess verifier;
                    verifier.start(ffprobe, {"-v", "error", "-show_entries",
                        "format=duration:stream=codec_type", "-of", "json", tempOutputPath});
                    if (!verifier.waitForStarted(5000) || !verifier.waitForFinished(20000)) {
                        verificationError = "FFprobe could not finish checking the exported MP4.";
                        verifier.kill();
                        verifier.waitForFinished(1000);
                    } else if (verifier.exitStatus() != QProcess::NormalExit || verifier.exitCode() != 0) {
                        verificationError = QString::fromLocal8Bit(verifier.readAllStandardError()).trimmed();
                        if (verificationError.isEmpty())
                            verificationError = "FFprobe reported that the exported MP4 is invalid.";
                    } else {
                        const double expectedDurationSeconds =
                            static_cast<double>(totalDurationMs) / 1000.0;
                        succeeded = FfmpegExport::validateProbeOutput(
                            verifier.readAllStandardOutput(), &verificationError,
                            expectedDurationSeconds);
                    }
                }
            }

            if (cancelled) {
                QFile::remove(tempOutputPath);
                statusBar()->showMessage(
                    tr("Export cancelled — incomplete output file removed"), 6000);
            } else if (succeeded) {
                const QString backupPath = outputPath + ".kadris-backup-"
                    + QUuid::createUuid().toString(QUuid::WithoutBraces);
                const bool hadPreviousExport = QFileInfo::exists(outputPath);
                const bool previousMoved = hadPreviousExport && QFile::rename(outputPath, backupPath);
                const bool installed = (!hadPreviousExport || previousMoved)
                    && QFile::rename(tempOutputPath, outputPath);
                if (!installed) {
                    if (previousMoved) QFile::rename(backupPath, outputPath);
                    QFile::remove(tempOutputPath);
                    QMessageBox::warning(this, tr("Export Failed"),
                        tr("The verified export could not be moved into place. The previous export, if any, was preserved."));
                    return;
                }
                if (previousMoved) QFile::remove(backupPath);
                QMessageBox::information(this, tr("Export Complete"),
                    tr("Your video was exported successfully:") + "\n\n" + outputPath);
                statusBar()->showMessage(tr("MP4 export completed"), 5000);
            } else {
                QFile::remove(tempOutputPath);
                const QString detail = !verificationError.isEmpty()
                    ? verificationError
                    : (diagnostics.isEmpty()
                        ? QString("FFmpeg exited with code %1.").arg(exitCode)
                        : diagnostics.right(2500));
                QMessageBox::warning(this, tr("Export Failed"),
                    tr("The video could not be exported. Any incomplete output file was removed.") + "\n\n"
                    + detail);
            }
        });

    connect(process, &QProcess::errorOccurred, this,
        [this, process, progress, tempOutputPath, tr](QProcess::ProcessError processError) {
            if (processError != QProcess::FailedToStart) return;
            QFile::remove(tempOutputPath);
            const QString detail = process->errorString();
            progress->close();
            m_exportProgress = nullptr;
            m_exportProcess = nullptr;
            process->deleteLater();
            progress->deleteLater();
            QMessageBox::warning(this, tr("Export Failed"),
                tr("FFmpeg could not be started:") + "\n\n" + detail);
        });

    process->setProgram(ffmpeg);
    process->setArguments(arguments);
    process->start();
    if (!process->waitForStarted(1500)) {
        if (process->error() == QProcess::FailedToStart) return;
    }
    statusBar()->showMessage(tr("MP4 export started"), 4000);
}
