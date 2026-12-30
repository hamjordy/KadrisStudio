# KadrisStudio Professional Editing Workspace — UI Parity Plan

## Product direction

KadrisStudio should feel immediately familiar to an experienced Adobe Premiere Pro editor: the same professional editing conventions, information hierarchy, panel roles, and efficient workflows. The target is very high visual and workflow fidelity to the Premiere Pro 2027 editing experience, while retaining KadrisStudio's own name, graphite/black surfaces, purple accent system, icons, and original assets. Do not use Adobe logos, proprietary artwork, copied source, or claim affiliation.

This is a product-quality target, not a claim that the current application already matches it. Implement in reviewable stages and verify every stage with Windows screenshots at 1920x1080 and 1024x768.

## Reference editing workspace

### Global frame
- Compact application menu row at the top with familiar File, Edit, Clip, Sequence, Markers, Graphics/Titles, View, Window, and Help groupings where the corresponding commands exist.
- Workspace switcher directly below/alongside the menu: Import, Editing, Color, Effects, Audio, Captions/Titles, and Export. Active workspace must be unmistakable.
- Contextual tool strip with selection, track select, ripple/rolling edit, razor, slip/slide, pen, hand, and zoom tools only when implemented; unavailable tools must not be presented as functional.
- Consistent panel tabs, panel menus, separators, docking affordances, and visible focus/selection states.

### Editing workspace
- Left: Project/Media bin with list and icon/thumbnail views, search, bins, metadata columns, sort/filter, import, and source clip preview access.
- Center/top: large Program Monitor with timecode, playback resolution, fit/zoom, transport, step-frame, mark in/out, safe-margins and comparison/view controls as implemented.
- Right: tabbed Effect Controls / Properties / Effects / Essential Graphics-style controls. Context-sensitive selection: clip properties when a clip is selected, sequence properties when no clip is selected.
- Bottom: dominant multi-track timeline with time ruler, playhead, video/audio track headers, track targeting, lock, mute/solo, waveforms, thumbnails, markers, snapping, zoom and horizontal/vertical scrolling. Timeline must never disappear or collapse to an unusable strip.
- Source Monitor and Program Monitor must be distinct concepts; source preview must not be confused with sequence output.

### Dedicated workspaces
- Color: primary correction controls, wheels/curves, scopes area, LUT/look management.
- Effects: searchable effect browser and editable effect stack with keyframes.
- Audio: track mixer, meters, routing controls, clip audio controls and audio effects.
- Titles/Captions: title and subtitle tools with timeline integration.
- Export: queue, format/preset, output path, video/audio settings, estimated size/duration and progress.

## Interaction and quality requirements
- All primary panels independently dockable, tab-stackable, floatable, closable and restorable through named workspace layouts.
- Resizing must preserve minimum useful widths/heights and never clip labels or controls. At 1024x768, allow scrolling and adaptive panel arrangement rather than unreadable compression.
- Persist panel arrangement and workspace selection between launches; provide Reset Workspace.
- Consistent professional typography, restrained separators, compact control density, clear active/hover/focus/disabled states, useful tooltips and keyboard shortcuts.
- Avoid dead space and oversized decorative headers. Prioritize usable editing canvas and timeline area.
- Preserve existing project compatibility, editing functionality, keyboard shortcuts, autosave/recovery, media relinking and export behavior.

## Implementation stages

1. **Workspace shell and layout:** audit current QMainWindow/dock construction; establish menu/workspace/tool rows, panel hierarchy, tab groups, dock behavior, adaptive sizing and persisted layouts.
2. **Editing workspace fidelity:** refine Project/Media, Source Monitor, Program Monitor, Effect Controls/Inspector and timeline proportions/controls.
3. **Tooling and panel polish:** contextual tool strip, panel menus, metadata/thumbnail modes, transport and timecode details, consistent iconography.
4. **Color, Effects, Audio and Titles workspaces:** give each a coherent professional panel arrangement and connect controls only to implemented features.
5. **Export workspace:** professional queue/settings layout and reliable export feedback.
6. **Visual and interaction validation:** screenshots at 1920x1080 and 1024x768, regression tests, then hands-on Windows 11 testing.

## Acceptance gates
- No overlap, clipped labels, hidden primary controls, or unusable timeline at either target resolution.
- Program Monitor remains prominent while timeline remains visible and usable.
- Panel docking, floating, tabbing, closing/reopening and workspace reset work in the actual Windows app.
- Screenshots are inspected, not merely generated; CI success is not treated as proof of interactive desktop behavior.
- Every advertised control has a working action or is clearly disabled/not shown.
