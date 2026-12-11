# FFmpeg on Windows

KadrisStudio uses the FFmpeg command-line tools to render queued video exports and
FFprobe to validate the completed MP4 before it replaces an existing destination.

## Install the tools

FFmpeg's official download page provides source code and links to independent
Windows executable providers: https://ffmpeg.org/download.html

One published Windows x64 option is the FFmpeg-Builds LGPL static variant. The
following exact upstream build was inspected as a candidate (not bundled by this
KadrisStudio build):

- FFmpeg version: 9.1, build revision `n9.1-34-g0cad0744d7`
- Asset: `ffmpeg-n9.1-34-g0cad0744d7-win64-lgpl-9.1.zip`
- Upstream release: https://github.com/FFmpeg-Builds/FFmpeg-Builds/releases/tag/autobuild-2026-12-10-15-30
- SHA-256: `aedf9ff363f2b12269b91a97e7c8efacda95504ab822f157ae9888ca27c74ef7`

After obtaining a compatible Windows build, keep `ffmpeg.exe` and `ffprobe.exe`
together. Either add their `bin` directory to PATH, or place both files beside
the extracted KadrisStudio executable at:

`tools/ffmpeg/bin/ffmpeg.exe`
`tools/ffmpeg/bin/ffprobe.exe`

KadrisStudio searches its portable tools folder before PATH.

## Licensing and redistribution

FFmpeg is a separate project and is not included in this KadrisStudio build.
FFmpeg's default licensing is LGPL 2.1-or-later, but optional GPL components
change the applicable license. The exact build configuration and every included
third-party library must be checked; the label "LGPL" alone is not a complete
redistribution review.

FFmpeg's legal guidance explains the build flags, source-code correspondence,
and other obligations: https://ffmpeg.org/legal.html
FFmpeg source releases and verification information:
https://ffmpeg.org/download.html
FFmpeg-Builds release assets and checksums:
https://github.com/FFmpeg-Builds/FFmpeg-Builds/releases

Do not redistribute the candidate binaries until their exact build configuration,
third-party notices, corresponding source availability, and applicable license
conditions have been reviewed. The LGPL static package is also a large download
(about 170 MiB compressed), so bundling it materially increases the portable ZIP.

KadrisStudio does not provide, modify, or claim ownership of FFmpeg.
