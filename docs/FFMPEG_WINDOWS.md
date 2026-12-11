# FFmpeg on Windows

KadrisStudio uses the FFmpeg command-line tools to render queued video exports and
FFprobe to validate the completed MP4 before it replaces an existing destination.

## Required encoder support

The current H.264 export pipeline explicitly selects FFmpeg's `libx264` encoder.
A build labelled LGPL that omits GPL-only external libraries such as x264 is
therefore **not compatible with the current export settings**. It may start, but
the H.264 export will fail with an encoder-not-found error.

FFmpeg's own legal documentation says that enabling GPL components changes the
applicable FFmpeg license. The x264 project publishes its open-source encoder
under GPL version 2. These are separate command-line tools launched by
KadrisStudio; do not treat them as libraries linked into the KadrisStudio
executable. Redistribution of an FFmpeg build still requires a separate review
of its exact configuration, all included third-party components, and the
corresponding source and notices.

## Install tools for development/testing

For local development, use a Windows x64 FFmpeg distribution whose
`ffmpeg -encoders` output includes `libx264`, and which includes FFprobe.
Keep `ffmpeg.exe` and `ffprobe.exe` together. Either add their `bin` directory
to PATH, or place both files at:

`tools/ffmpeg/bin/ffmpeg.exe`
`tools/ffmpeg/bin/ffprobe.exe`

KadrisStudio searches its portable tools folder before PATH.

To check the encoder before exporting:

```powershell
ffmpeg -hide_banner -encoders | Select-String libx264
ffprobe -version
```

## Redistribution status

FFmpeg is **not bundled** in the current KadrisStudio portable build. The
previously documented LGPL static candidate is not suitable for the current
H.264 export path because the LGPL variant omits x264.

A GPL-enabled FFmpeg distribution is the technical candidate to investigate,
but no third-party binary is approved for bundling yet. Before choosing one,
verify and pin its exact release asset, build configuration, SHA-256, full
dependency/license inventory, corresponding source archive and source revision.
Include the required license texts and notices in the portable package. Do not
use floating `latest` download URLs for a release build.

Official references:
- FFmpeg downloads: https://ffmpeg.org/download.html
- FFmpeg legal and licensing guidance: https://ffmpeg.org/legal.html
- FFmpeg-Builds release assets: https://github.com/FFmpeg-Builds/FFmpeg-Builds/releases
- x264 licensing: https://x264.org/licensing/

This is a technical project note, not legal advice. KadrisStudio does not claim
ownership of FFmpeg or x264.
