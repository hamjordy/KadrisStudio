# KadrisStudio

KadrisStudio is an independent, open-source Windows desktop video-editor project built with C++20 and Qt 6. It has original branding and a dark graphite interface with purple accents.

**Development status:** active pre-release development. The application has a multi-track timeline, project persistence and recovery, a program monitor, clip adjustments and keyframes, audio mixing, nested sequences, and an FFmpeg-based MP4 export path. It is not yet a feature-complete professional nonlinear editor. See the limitations below before using it for important work.

## Current editing capabilities

### Media and projects
- Import local video, audio, and image files and preview source media through Qt Multimedia. Supported formats depend on the Windows multimedia backend and installed codecs.
- Create, save, and reopen `.kadris` projects.
- Store media references relative to the project when possible; collect project media into a `Media` folder with collision-safe filenames and missing-file reporting.
- Persist clip timing, source in-points, track assignments, adjustments, keyframes, markers, and track states.
- Automatic project backups, autosave, and a Recovery Center for available recovery snapshots.

### Timeline and sequences
- Multi-track clip placement, selection, movement, trimming, splitting, deletion, duplication, group editing, snapping, and ripple operations.
- Track targeting, lock, mute, solo/sync-related controls, and named track groups.
- Timeline markers and frame-based navigation on the current 25 fps timeline.
- Nested sequences with recursive editing and nested video/audio layer resolution.
- WAV waveform display, fade overlays, and audio automation curves/keyframe markers.

### Video and image adjustments
- Per-clip brightness, contrast, saturation, shadows/midtones/highlights color controls, RGB gamma controls, scale, position, and opacity.
- Opacity, brightness, contrast, and transform keyframes are supported by the MP4 export renderer and evaluated against the sequence clock. Multiply, Screen, and Overlay blend modes are composited in the MP4 export pipeline using the upper clip's alpha mask.
- Per-clip blur, sharpen, and vignette effects are supported in preview and the MP4 export renderer.
- Video fade-in/fade-out and paired Cross Dissolve transitions are supported in preview and MP4 export.
- Editing workspaces for Editing, Color, and Audio.

### Audio
- Per-clip volume, mute, fade-in, fade-out, and interpolated audio-volume keyframes.
- Audio Mixer with track faders, Mute/Solo, master gain, and master mute.
- Nested audio playback, audio overlap handling, and equal-power crossfade behavior for supported overlaps.
- Live peak metering and clipping indication on supported Qt 6.8+ builds.

### Export
- FFmpeg-based asynchronous MP4 export with H.264 video and AAC audio, progress reporting, cancellation, and quality/encoding settings. Completed MP4 files are checked with FFprobe for a valid video stream and duration.
- Audio fades, audio-volume automation, a peak limiter, and unambiguous same-track audio crossfades are included in the export filter pipeline.
- Paired video Cross Dissolve transitions are supported by the export renderer.
- Automated tests exercise FFmpeg argument generation and, when FFmpeg is installed in the test environment, render and inspect real output media.

## Important limitations and release status

- The preview/playback pipeline is not a frame-accurate final render engine. Always inspect exported media before relying on it.
- Preview and export are not yet feature-identical. Brightness, contrast, transform, and opacity keyframes plus Multiply, Screen, and Overlay blend modes are supported by the MP4 export pipeline. Always review the exported file, especially when using nested sequences or layered compositions.
- The export renderer has a deliberately limited transition model. Audio crossfades must be unambiguous overlaps on the same track; complex multi-way overlaps and advanced routing are not supported. Video Cross Dissolves require a valid paired outgoing/incoming clip arrangement.
- Nested sequences support opening and editing child timelines with parent navigation and save-back. Nested sequence export expands nested clips, but nested sequence source trimming and speed changes are not currently supported by the export renderer.
- Multicam editing supports 2–3 source angles, persisted angle identity, nested-sequence propagation, a four-panel monitor, live angle switching, selected-angle audio routing, and timeline-start offset analysis/alignment. It does not yet provide waveform- or lip-sync-based automatic synchronization.
- This is not yet a complete professional editing suite: advanced color scopes, masks/tracking, stabilization, proxy workflows, advanced audio processing, broad plugin support, and a fully polished installer/release process remain future work.
- Media format support depends on Qt/Windows multimedia codecs. WAV waveform display is limited to supported WAV PCM/float formats.
- CI tests verify builds and targeted behavior; they do not replace hands-on testing on a range of Windows PCs, media files, and hardware.

**Pre-release notice:** do not treat a successful CI build as proof that every editing workflow is production-ready. Back up important projects and verify every deliverable export.

## Build on Windows 11

Requirements: Visual Studio 2022 C++ tools, CMake 3.24+, Ninja, and Qt 6.8+ with Widgets, Multimedia, MultimediaWidgets, and Svg. FFmpeg and FFprobe must also be available for timeline export and output verification. The current H.264 export path requires an FFmpeg build with the `libx264` encoder; an LGPL-only build that omits x264 will not work. See [docs/FFMPEG_WINDOWS.md](docs/FFMPEG_WINDOWS.md) for the exact requirement and current redistribution status.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="C:/Qt/6.8.3/msvc2022_64"
cmake --build build --parallel
.\build\kadris-studio.exe
```

Replace the Qt path with your local Qt installation. The GitHub Actions Windows workflow checks compilation and automated tests; it does not certify every workflow on a user's machine.

## Repository layout
- `src/` — application source
- `assets/` — original brand assets
- `resources/` — Qt stylesheet and resources
- `docs/` — roadmap and technical notes
- `.github/workflows/` — CI workflows

See [docs/ROADMAP.md](docs/ROADMAP.md) for development milestones and [docs/BETA-0.1-TEST-CHECKLIST.md](docs/BETA-0.1-TEST-CHECKLIST.md) for the hands-on Windows beta test checklist.

## License and project identity

Licensed under GNU GPL-3.0-or-later. Review [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md) before adding or redistributing external codecs, plugins, models, or libraries.

“KadrisStudio” is a working project name; trademark and domain clearance have not yet been completed. This is an independent project and is not affiliated with Adobe or other video-editing brands.
