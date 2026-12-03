## Unreleased
- Added a confirmed Multicam > Align Angles by First Clip action that shifts each camera's clips by its measured first-clip offset; clearly warns that this is timeline-start alignment, not audio waveform or lip-sync analysis, with regression coverage for all tracks and unchanged aligned clips.
- Added a Multicam > Analyze Synchronization report for the selected multicam source, showing each camera's earliest clip start, offset from the first detected angle, clip count, and missing angles; regression tests cover offsets and empty/missing-angle cases.
- Unified Program Monitor clicks and Ctrl+Alt+1/2/3 menu shortcuts through the same multicam angle-switch handler, so keyboard cuts now trigger the same 180 ms picture/audio crossfade and paused-preview refresh.
- Corrected the multicam dissolve regression assertion to verify the active green camera feed is blended with the outgoing red feed at the midpoint.
- Multicam angle switching now crossfades both the live Program Monitor picture and embedded camera audio over 180 ms; monitor rendering has midpoint blend regression coverage.
- The Program Monitor blends the outgoing and incoming camera frames in the dedicated PROGRAM tile while keeping the three source-angle tiles unchanged; the dissolve now composites the incoming frame over a fully drawn outgoing frame for a true midpoint blend.

## Unreleased

## Unreleased
- Multicamera playback now routes embedded camera audio from the selected angle only, respects clip mute/volume, parent video-track mute, and master mute/gain; inactive camera audio outputs stay muted while all camera video feeds remain available in the multicamera monitor.

## Unreleased
- Isolated multicamera monitor regression coverage from image-effect state left by earlier monitor tests.
- Multicam program monitor now uses a four-panel layout with three selectable camera angles and a dedicated live program-output preview. Clicking an angle updates the program tile immediately; regression coverage verifies the four panels and switching.

# Changelog

## Unreleased
- Audio volume automation keyframes can be dragged horizontally to change timing and vertically to adjust volume.
- Audio automation keyframes maintain a one-frame minimum gap when moved, preventing overlaps and preserving interpolation metadata.

## 0.1.0 — Initial development foundation
- Native Qt 6 / C++20 Windows desktop application shell.
- Original Kadris Studio SVG identity and dark graphite theme.
- Dockable Media, Inspector, and Timeline panels.
- Local media import and source playback through Qt Multimedia.
- Basic .kadris project save/open.
- Initial timeline visualization.
- Windows GitHub Actions build workflow.

This is an early prototype. A full non-linear editing engine, sequence rendering, advanced editing tools, effects, audio mixing, color grading, subtitles, and export are not included yet.


- Nested sequence safety: cap editing depth at eight levels and reject deeper navigation before changing the active timeline.

- Regression coverage verifies the depth limit and rejects negative nesting depth.

- Multicam source foundation: create a named synchronized camera group from at least two selected video angles (V1–V3); nested clip offsets and optional linked audio remain preserved. Shortcut: Ctrl+Alt+M.

- Multicam validation tests cover single-angle rejection, audio-only rejection, and valid two/three-angle selections.

- Multicam live angle switching: multicamera source identity is persisted, resolved through nested sequences, and preview/playback can select Camera 1–3 using Ctrl+Alt+1/2/3 without changing the edit or audio sync.

- Added regression coverage for multicam angle selection, including save/restore and nested angle metadata propagation.

- Program Monitor multicamera view: displays three synchronized camera inputs side-by-side, highlights the active program angle, and allows direct angle selection by clicking a camera tile; all camera streams remain available while the selected angle is switched.

- Corrected multicamera monitor public API visibility and ensured all nested angle feeds remain loaded for the multiview.
