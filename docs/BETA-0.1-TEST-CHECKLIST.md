# KadrisStudio 0.1.0 Beta — Windows Test Checklist

This checklist is for hands-on testing of the portable Windows x64 beta. Passing GitHub Actions is not a substitute for testing on a real Windows PC.

## Before testing

- [ ] Use a Windows 10/11 x64 PC with a normal user account.
- [ ] Extract the complete beta ZIP to a writable folder; do not run the application from inside the ZIP.
- [ ] Start `kadris-studio.exe` and confirm that the main window opens without an error.
- [ ] For MP4 export, install a compatible FFmpeg Windows build separately and make both `ffmpeg.exe` and `ffprobe.exe` available on `PATH`.
- [ ] Prepare short, non-critical sample video, audio, and image files. Keep backup copies.

## Core application

- [ ] Application starts and closes normally.
- [ ] Main window, timeline, Program Monitor, Inspector, and Audio Mixer are visible and usable.
- [ ] Editing, Color, and Audio workspaces can be selected; Reset Panels restores the layout.
- [ ] Import a video, an audio file, and an image; verify that each appears in the media bin.
- [ ] Save a new project, close the app, reopen the project, and confirm the timeline and media references are restored.
- [ ] Move a test project together with its media folder to another writable folder; reopen it and confirm media is still found.
- [ ] Try opening a deliberately invalid project copy; confirm the app reports an error instead of crashing.

## Timeline and editing

- [ ] Place clips on more than one video and audio track.
- [ ] Move, trim, split, duplicate, and delete clips.
- [ ] Test snapping, markers, track lock, mute, solo, and ripple editing.
- [ ] Create a nested sequence and place it in a parent sequence.
- [ ] Confirm nested video and audio can be previewed in the parent sequence.
- [ ] Export a short parent sequence containing nested video and audio; inspect the result.
- [ ] Record that direct open/edit/save-back navigation for nested sequences is not yet implemented.

## Picture and sound

- [ ] Adjust brightness, contrast, saturation, color balance, and RGB gamma on a test clip.
- [ ] Adjust scale, position, and opacity.
- [ ] Apply blur, sharpen, and vignette individually and together.
- [ ] Preview video fade-in/fade-out and a paired Cross Dissolve.
- [ ] Adjust clip volume, mute, fade-in/fade-out, and audio-volume keyframes.
- [ ] Test Audio Mixer track faders, Mute/Solo, master gain, master mute, and peak indicators.

## MP4 export

- [ ] Export a short H.264/AAC MP4 using the default profile.
- [ ] Confirm progress is shown and that cancellation stops an in-progress export.
- [ ] Confirm the completed file plays in an external media player.
- [ ] Export a sequence containing supported picture adjustments and image effects; compare the result with the Program Monitor.
- [ ] Export a paired video Cross Dissolve and inspect the transition.
- [ ] Export an audio fade, audio-volume automation, and a simple same-track audio crossfade; listen to the result.
- [ ] Confirm FFprobe verification succeeds for a valid export.
- [ ] Try an unsupported export combination and confirm the app reports the limitation instead of silently omitting the effect.

## Recovery and stability

- [ ] Make edits, wait for autosave, then close and reopen the project.
- [ ] If practical, test recovery using a disposable copy of a project; never simulate a crash while working on an important project.
- [ ] Confirm a recovery snapshot is marked as unsaved until manually saved.
- [ ] Repeat a short edit/export cycle and watch for crashes, freezes, missing media, or audio/video drift.

## Record each issue

For every failure, record:
- Windows version and whether the PC is x64.
- KadrisStudio beta version and the exact action immediately before the issue.
- Whether the issue is repeatable.
- A screenshot or short screen recording, if possible.
- Relevant project copy and media samples, with private material removed.
- Any error message and whether FFmpeg/FFprobe are on PATH.

## Known beta limitations

- This is a portable pre-release build, not a signed installer.
- FFmpeg and FFprobe are separate prerequisites for MP4 export and are not bundled.
- Preview and export are not fully feature-identical. Brightness, contrast, transform, and opacity keyframes plus Multiply, Screen, and Overlay blend modes are implemented in the MP4 export renderer; inspect exported output rather than assuming it will exactly match the Program Monitor.
- Nested sequences can be previewed and expanded for export, but direct open/edit/save-back navigation is not yet implemented. Nested sequence source trimming and speed changes are not currently supported by the export renderer.
- Advanced scopes, masks/tracking, stabilization, multicamera editing, proxy workflows, advanced audio processing, and broad plugin support are not included yet.
- Media format support depends on Qt Multimedia, Windows codecs, and installed components.

**Do not use this beta as the only copy of an important project. Inspect every exported deliverable.**
