# FFmpeg on Windows

KadrisStudio uses FFmpeg to render queued video exports and FFprobe to validate the
completed MP4 before it replaces an existing destination file.

## Install the tools

1. Download a Windows build from a provider linked by the official FFmpeg download
   page: https://ffmpeg.org/download.html
2. The Gyan.dev Windows builds page currently labels its static Windows builds
   GPLv3: https://www.gyan.dev/ffmpeg/builds/
3. Extract the archive and keep both `ffmpeg.exe` and `ffprobe.exe` together.
4. Either add that `bin` directory to your Windows PATH, or place the two files
   beside the extracted KadrisStudio executable at
   `tools/ffmpeg/bin/ffmpeg.exe` and `tools/ffmpeg/bin/ffprobe.exe`.
5. Restart KadrisStudio. The app searches its portable tools folder before PATH.

## Licensing

FFmpeg is a separate project and is not included in this KadrisStudio build.
The Gyan.dev static Windows builds are GPLv3 builds and may include additional
third-party libraries with their own notices. Review the exact build's license
and corresponding-source availability before redistributing its binaries.
Do not assume that downloading a binary grants permission to redistribute it
without satisfying the applicable license conditions.

FFmpeg's licensing guidance: https://ffmpeg.org/legal.html
FFmpeg source and download information: https://ffmpeg.org/download.html
Gyan.dev build information and source references:
https://www.gyan.dev/ffmpeg/builds/

KadrisStudio does not provide, modify, or claim ownership of FFmpeg.
