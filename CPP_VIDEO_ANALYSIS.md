# Analysis of the C++ Video Processing Code

The project contains two C++ command-line programs for local video processing and a separate Qt desktop editor. The editor is covered below in the "Editor with preview" section.

## Summary

| File | What it does | Audio handling |
|---|---|---|
| [`weirdm_40.cpp`](./weirdm_40.cpp) | Creates WebM with variable frame width, height, or both | Adds the original audio, if present |
| [`resize40.cpp`](./resize40.cpp) | Scales the entire video to a constant height of 40 px while preserving aspect ratio | Does not copy or encode audio |

`weirdm_40.cpp` retains a compatible default mode that reduces the frame height to 40 px. The graphical editor passes the generator a list of keyframes, an interpolation mode, and crop anchors.

## `weirdm_40.cpp`

### Usage

The program expects input and output file paths. The older optional-argument format specifies minimum dimensions, the effect axis, and crop anchors; the editor uses the keyframe format.

```text
weirdm_40.exe input.mp4 output.webm
weirdm_40.exe input.mp4 output.webm 320 40 both right bottom
weirdm_40.exe input.mp4 output.webm center bottom smooth 1000 "0,320,240;500,160,120;1000,320,240"
```

In the last example, the arguments are: horizontal anchor, vertical anchor, interpolation (`linear` or `smooth`), duration in milliseconds, and a list of keyframes in `time,width,height` format, separated by semicolons. Each keyframe time must be within the video duration. Keyframes are sorted by time, and duplicate timestamps are rejected.

On Windows, command-line arguments are converted from UTF-16 to UTF-8 to support paths containing non-Latin characters. This program uses `std::system` or `_wsystem` to run `ffmpeg` and `ffprobe`.

### Processing steps

1. **Validate arguments.** Read paths, minimum width/height, the axis (`width`, `height`, or `both`), and the crop anchors.
2. **Read video properties.** `ffprobe` provides the width, height, and average FPS.
3. **Extract frames.** `ffmpeg` saves each video frame in a unique temporary directory.
4. **Calculate geometry.** For each frame, dimensions are calculated between adjacent keyframes using linear or smooth interpolation. Any sequence of dimensions can be specified, including growing after shrinking.
5. **Crop frames.** FFmpeg crops each frame to the calculated dimensions, using the horizontal and vertical anchors selected in the editor.
6. **Encode and concatenate.** Frames are encoded with `libvpx`, and WebM fragments with different dimensions are joined using the concat demuxer.
7. **Add audio.** Original audio is transcoded to Opus and added to the WebM.
8. **Clean up temporary data.** The temporary directory is removed when the generator exits, including after an error.

### Dependencies and limitations

- `ffmpeg`, `ffprobe`, and the `libvpx` and `libopus` encoders must be available on `PATH`.
- Processing creates PNG files for all frames and starts FFmpeg for each one. Long videos may take a while to process and require significant temporary disk space.
- If the source has missing or invalid FPS information, the generator uses 30 FPS. Frames from variable-frame-rate video do not preserve their original irregular timestamps.
- Commands are assembled as shell strings. Simply quoting file paths does not handle every possible special character in filenames.

## `resize40.cpp`

### Usage

The program also takes input and output paths:

```text
resize40.exe input.mp4 output.mp4
```

FFmpeg determines the output container from the output filename.

### Processing steps

1. **Open the video.** The `libavformat` library reads the container and finds the best video stream.
2. **Configure the decoder.** `libavcodec` selects a decoder based on the input codec.
3. **Calculate output dimensions.** The height is set by the `TARGET_HEIGHT = 40` constant. The width is calculated proportionally to the original frame and, when needed, rounded to an even number for `yuv420p`.
4. **Scale frames.** `libswscale` converts each decoded frame to a height of 40 px.
5. **Encode and write.** `libavcodec` encodes the video frames, and `libavformat` writes them to the output file. The program attempts to use H.264 and falls back to the default encoder for the output container if that encoder is unavailable.
6. **Finish.** Buffers and contexts are freed, and the output dimensions are printed to the console.

### Dependencies and limitations

- Compilation requires the FFmpeg libraries: `libavcodec`, `libavformat`, `libavutil`, and `libswscale`.
- The program processes only the video stream. It does not copy the original audio to the output.
- The 40 px height is hard-coded and cannot be changed while the program is running.
- The code checks some FFmpeg errors, but not every packet, frame, and write operation is checked. Before using it in a GUI, error handling should be made consistent so users can see why an export failed.

## Editor with preview

[`video_editor.cpp`](./video_editor.cpp) is a GUI application built with Qt 6 Widgets and Qt Multimedia. It passes crop settings and keyframes to the `weirdm_40.exe` generator using `QProcess`.

- Input video and output location are chosen in standard file dialogs.
- `QVideoSink` receives frames from the player; the editor crops the current frame according to playback time and displays its current dimensions.
- Keyframes specify the time and frame dimensions. Users can add, update, and delete keyframes and choose linear or smooth interpolation.
- Width and height can be edited independently at each keyframe, so dimensions can shrink or grow. Horizontal and vertical crop anchors are set separately.
- Export creates a WebM, displays progress, and includes Opus audio if the source has an audio stream.

### Dependencies and build

The editor requires a C++17 compiler, CMake 3.21 or later, Qt 6 Widgets and Multimedia modules, and `ffmpeg` and `ffprobe` with the `libvpx` and `libopus` encoders on `PATH`.

```powershell
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

Build outputs are `build/weirdm_editor.exe` and `build/weirdm_40.exe`. On Windows, CMake copies Qt and the MinGW runtime next to the editor; `ffmpeg.exe` and `ffprobe.exe` must be available on `PATH`.

## Relationship to the WeirdM web version

[`weirdm/app.js`](./weirdm/app.js) contains the browser version's logic: the `height40`, `bounce`, `random`, and `trim` modes, frame processing, and WebM generation using WebAssembly versions of FFmpeg and ImageMagick. The C++ tools in this repository have a narrower scope: one generates an effect using keyframes, and the other scales video to a constant height of 40 px.
