# Product roadmap

This roadmap distinguishes implemented prototype functionality from work still required for a dependable editing workstation. A feature is marked complete only when it is implemented; a successful CI build confirms compilation, not full end-user runtime behavior.

## Milestone 0 — Application foundation
- [x] C++20 / Qt 6 Windows desktop shell
- [x] Original SVG brand identity and dark graphite interface
- [x] Dockable Media, Inspector, Timeline, and Audio Mixer panels
- [x] Local media import and source preview through Qt Multimedia
- [x] Basic `.kadris` project save/open
- [x] Windows CI build workflow

## Milestone 1 — Media and project reliability
- [x] Relative media paths for media-bin items and timeline clips, with legacy absolute-path compatibility
- [x] Relink a missing media-bin item and update every matching timeline clip without losing edit settings
- [x] Timed autosave of dirty projects and recovery of unsaved sessions
- [x] Recovery Center to inspect, restore, and discard available autosave snapshots
- [ ] End-to-end crash/restart recovery regression tests
- [x] Timestamped project backups with automatic retention (maximum 10)
- [ ] Media metadata, searchable bins, and thumbnail generation
- [x] Drag-and-drop import of supported local video, audio, and image files onto the application window
- [x] Collect referenced project media into a sibling `Media` folder with collision-safe names and missing-file checks
- [ ] Create portable project archives
- [x] Dedicated timeline serialization regression tests
- [x] Atomic project-file saving to protect existing work during interrupted saves

## Milestone 2 — Timeline editing
- [x] Time-based multi-track clip model and track assignment
- [x] Select, move, trim, split, delete, duplicate, and ripple-delete clips
- [x] Multi-select and group move/delete/duplicate/ripple-delete/nudge
- [x] Move selected clip groups between tracks while preserving offsets
- [x] 25 fps frame snapping and frame-based playhead navigation
- [x] Snap clip edges to other clip edges and timeline markers
- [x] Add, navigate, and remove timeline markers
- [x] Track lock and mute states
- [x] User-selectable sequence frame rate (24/25/30/50/60 and 29.97/59.94 fps), stored per project
- [x] Shift-drag a clip's right edge for ripple trim on its track (locked downstream tracks are protected)
- [x] Roll, slip, and slide editing modes
- [x] Rate Stretch (Ctrl+Shift + drag rechter cliprand; 0,25x–4x, per clip opgeslagen)
- [x] Timeline undo/redo history (up to 100 snapshots; keyboard shortcuts)
- [x] Track targeting for Add Edit to All Tracks and per-track sync locks for ripple delete and ripple trim
- [x] Basic nested-sequence container, serialization, unnesting, preview lookup, and nested export expansion
- [x] Named track groups: assign tracks to shared groups, display group labels, and persist in projects
- [x] Group-aware bulk track controls (Shift-click T/L/S/M applies to the named track group)
- [x] Nested-sequence open/edit workflow with parent navigation and child timeline save-back

## Milestone 3 — Preview, compositing, and rendering
- [x] Basic timeline playback across supported video clips
- [x] Preview compositing of active clips across video tracks
- [x] Basic synchronized playback on supported audio tracks
- [ ] Frame-accurate compositing clock and robust A/V synchronization
- [ ] Dedicated decode, cache, and render pipeline
- [ ] FFmpeg integration with documented licensing/build choices
- [x] Sequence export and export presets
- [x] Batch export queue state engine: ordered jobs, one active render, retry failed items, cancel pending items, and restore interrupted renders from saved queue data
- [x] Batch export queue UI and FFmpeg orchestration (queue dialog, progress, cancellation, retry, and persisted queue state)
- [x] Verify completed MP4 output before replacing an existing export; render to a temporary file so cancellation/failure preserves the previous export
- [ ] Render retry and recovery after interrupted renders

## Milestone 4 — Creative tools
- [x] Per-clip brightness, contrast, saturation, color wheels, and RGB curves
- [x] Brightness, contrast, transform, and opacity keyframes rendered in MP4 export
- [x] Per-clip transform, opacity, and blend modes
- [x] Brightness, contrast, transform, and opacity keyframes
- [x] Per-clip audio volume, mute, fades, and volume automation keyframes
- [x] WAV waveform display and timeline audio automation overlays
- [ ] Transitions and effect stacks with keyframes and presets
- [ ] Masks, chroma key, and tracked masks
- [ ] Color scopes, LUTs, and color management
- [ ] Titles, lower thirds, and motion graphics
- [ ] Captions and subtitle editing
- [ ] Audio meters, pan/balance, buses, sends, and advanced effects

## Milestone 5 — Professional workflows
- [x] Multicam source groups (2–3 angles), persisted angle identity, nested-sequence propagation, four-panel monitor, live angle switching, selected-angle audio routing, and timeline-start offset analysis/alignment. This is not waveform or lip-sync auto-sync.
- [ ] Proxy workflows and cache management
- [ ] Project interchange formats
- [x] Customizable workspaces, named presets, import/export, and keyboard shortcuts
- [ ] Plugin API and documented extension SDK
- [ ] Optional local/provider-based AI assistance
- [ ] Performance, accessibility, localization, and regression testing

## Immediate priorities

1. Complete end-to-end crash/restart recovery tests against the real application startup and Recovery Center flows.
2. Improve frame-accurate preview compositing and robust audio/video synchronization across mixed frame rates.
3. Implement render retry and safe recovery after interrupted exports; the batch queue, cancellation, and ordinary retry workflow are already implemented.
4. Add media metadata and thumbnail generation, then complete portable project archives; media import, relinking, and searchable-bin filtering are already implemented.
5. Expand hands-on Windows testing across different PCs, media formats, and long editing sessions.

## Long-term target

The goal is a complete, reliable Windows editing workstation with its own implementation and identity. The roadmap items above are product targets, not claims that the current prototype already supports them.
