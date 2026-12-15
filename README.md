# Weird Video Transformation

An offline C++ editor for creating WebM videos whose frame dimensions change during playback, producing the Discord resizing effect. Videos are processed locally; you do not need to upload them to a website for editing.

## Important: Sharing the effect in Discord

To show this effect in Discord, you cannot simply upload the generated video file as a regular attachment. You need to share a link to the video instead. I have not tested whether YouTube links work for this, but Catbox links worked at the time of this commit. Link previews and Discord behavior may change over time.

## Project background

The effect concept and the WeirdM web version belong to [rebane2001/weirdm](https://github.com/rebane2001/weirdm) ([online version](https://rebane2001.com/weirdm/)). This project uses WeirdM as a starting point and provides separate offline C++ tools for working with video.

## Video editor

`video_editor.cpp` is a Qt 6 desktop application. It lets you:

- choose an input video in a standard file dialog and preview how the frame changes during playback;
- create, edit, and delete multiple keyframes at different times in the video;
- set the frame width and height independently at each keyframe, so the frame can shrink or grow;
- choose linear or smooth interpolation between keyframes;
- choose which edges to preserve: left/center/right and top/center/bottom;
- choose the output filename and save location in a file dialog;
- export a WebM with variable frame dimensions and the original audio.

The editor starts with two keyframes: the original dimensions at the beginning and a height of 40 px at the end. Seek to the desired time, set the width and height, and add a keyframe. Use the table to select, update, or delete keyframes. Frame dimensions are interpolated between adjacent keyframes. The frame is cropped from the selected edges rather than stretched. These variable frame dimensions create the effect that can make Discord resize the video element and message row.

### Build

Requirements: a C++17 compiler, CMake 3.21+, Qt 6 with the Widgets and Multimedia modules, and `ffmpeg` and `ffprobe` on `PATH`. The `libvpx` and `libopus` encoders are required for export.

```powershell
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

On Windows, CMake copies Qt and the MinGW runtime into the build directory. Run `build\weirdm_editor.exe`; `weirdm_40.exe` is built alongside it. `ffmpeg.exe` and `ffprobe.exe` must be available on `PATH`.

## Other C++ utilities

- `weirdm_40.cpp` is the variable-dimension video generator used by the graphical editor. Without additional parameters, it retains a compatible mode that reduces the frame height to 40 px.
- `resize40.cpp` scales video to a height of 40 px while preserving aspect ratio. It requires the FFmpeg libraries (`libavcodec`, `libavformat`, `libavutil`, and `libswscale`) to compile and does not copy audio.

For an analysis of the existing C++ utilities and their limitations, see [`CPP_VIDEO_ANALYSIS.md`](./CPP_VIDEO_ANALYSIS.md).
