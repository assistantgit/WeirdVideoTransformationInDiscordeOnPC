#include "video_transform.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace fs = std::filesystem;

struct TemporaryDirectory {
    fs::path path;

    ~TemporaryDirectory() {
        std::error_code error;
        fs::remove_all(path, error);
        if (error) {
            std::cerr << "Warning: could not remove temporary files: " << error.message() << "\n";
        }
    }
};

struct Keyframe {
    double progress;
    video_transform::Size size;
    long long timeMs;
};

static std::string quote(const std::string& value) {
    return "\"" + value + "\"";
}

static std::string utf8Path(const fs::path& path) {
    return path.u8string();
}

static int runCommand(const std::string& command) {
#ifdef _WIN32
    const int length = MultiByteToWideChar(CP_UTF8, 0, command.c_str(), -1, nullptr, 0);
    if (length <= 0) {
        std::cerr << "Failed to convert a command to UTF-16.\n";
        return -1;
    }
    std::wstring wideCommand(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, command.c_str(), -1, wideCommand.data(), length);
    return _wsystem(wideCommand.c_str());
#else
    return std::system(command.c_str());
#endif
}

static bool parsePositiveInt(const std::string& value, int& result) {
    try {
        size_t parsed = 0;
        const int number = std::stoi(value, &parsed);
        if (parsed != value.size() || number < 2) {
            return false;
        }
        result = number;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

static bool parseNonnegativeTime(const std::string& value, long long& result) {
    try {
        size_t parsed = 0;
        const long long number = std::stoll(value, &parsed);
        if (parsed != value.size() || number < 0) {
            return false;
        }
        result = number;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

static bool parseAxis(const std::string& value, video_transform::Axis& axis) {
    if (value == "width") {
        axis = video_transform::Axis::Width;
    } else if (value == "height") {
        axis = video_transform::Axis::Height;
    } else if (value == "both") {
        axis = video_transform::Axis::Both;
    } else {
        return false;
    }
    return true;
}

static bool parseHorizontalAnchor(const std::string& value,
                                  video_transform::HorizontalAnchor& anchor) {
    if (value == "left") {
        anchor = video_transform::HorizontalAnchor::Left;
    } else if (value == "center") {
        anchor = video_transform::HorizontalAnchor::Center;
    } else if (value == "right") {
        anchor = video_transform::HorizontalAnchor::Right;
    } else {
        return false;
    }
    return true;
}

static bool parseVerticalAnchor(const std::string& value,
                                video_transform::VerticalAnchor& anchor) {
    if (value == "top") {
        anchor = video_transform::VerticalAnchor::Top;
    } else if (value == "center") {
        anchor = video_transform::VerticalAnchor::Center;
    } else if (value == "bottom") {
        anchor = video_transform::VerticalAnchor::Bottom;
    } else {
        return false;
    }
    return true;
}

static bool parseInterpolation(const std::string& value,
                              video_transform::Interpolation& interpolation) {
    if (value == "linear") {
        interpolation = video_transform::Interpolation::Linear;
    } else if (value == "smooth") {
        interpolation = video_transform::Interpolation::Smooth;
    } else {
        return false;
    }
    return true;
}

static bool parseKeyframes(const std::string& value, long long durationMs,
                           video_transform::Size sourceSize, std::vector<Keyframe>& keyframes) {
    std::istringstream points(value);
    std::string point;
    while (std::getline(points, point, ';')) {
        std::istringstream fields(point);
        std::string timeText;
        std::string widthText;
        std::string heightText;
        std::string extra;
        long long timeMs = 0;
        int width = 0;
        int height = 0;
        if (!std::getline(fields, timeText, ',') ||
            !std::getline(fields, widthText, ',') ||
            !std::getline(fields, heightText, ',') ||
            std::getline(fields, extra, ',') ||
            !parseNonnegativeTime(timeText, timeMs) ||
            !parsePositiveInt(widthText, width) ||
            !parsePositiveInt(heightText, height) ||
            timeMs > durationMs ||
            width > sourceSize.width ||
            height > sourceSize.height) {
            return false;
        }
        keyframes.push_back({
            static_cast<double>(timeMs) / static_cast<double>(durationMs),
            {video_transform::evenFloor(width), video_transform::evenFloor(height)},
            timeMs
        });
    }

    std::sort(keyframes.begin(), keyframes.end(),
              [](const Keyframe& left, const Keyframe& right) {
                  return left.timeMs < right.timeMs;
              });
    if (keyframes.empty()) {
        return false;
    }
    for (size_t i = 1; i < keyframes.size(); ++i) {
        if (keyframes[i - 1].timeMs == keyframes[i].timeMs) {
            return false;
        }
    }
    return true;
}

static video_transform::Size sizeAtProgress(const std::vector<Keyframe>& keyframes,
                                             double progress,
                                             video_transform::Interpolation interpolation) {
    if (progress <= keyframes.front().progress) {
        return keyframes.front().size;
    }
    if (progress >= keyframes.back().progress) {
        return keyframes.back().size;
    }
    for (size_t i = 1; i < keyframes.size(); ++i) {
        if (progress <= keyframes[i].progress) {
            const Keyframe& from = keyframes[i - 1];
            const Keyframe& to = keyframes[i];
            const double segmentProgress =
                (progress - from.progress) / (to.progress - from.progress);
            return video_transform::interpolate(from.size, to.size, segmentProgress, interpolation);
        }
    }
    return keyframes.back().size;
}

static std::vector<std::string> getArguments(int argc, char** argv) {
#ifdef _WIN32
    int wideArgc = 0;
    LPWSTR* wideArgv = CommandLineToArgvW(GetCommandLineW(), &wideArgc);
    if (!wideArgv) {
        return {};
    }

    std::vector<std::string> arguments;
    arguments.reserve(static_cast<size_t>(wideArgc));
    for (int i = 0; i < wideArgc; ++i) {
        const int length = WideCharToMultiByte(CP_UTF8, 0, wideArgv[i], -1, nullptr, 0, nullptr, nullptr);
        if (length <= 0) {
            LocalFree(wideArgv);
            return {};
        }
        std::string value(static_cast<size_t>(length), '\0');
        WideCharToMultiByte(CP_UTF8, 0, wideArgv[i], -1, value.data(), length, nullptr, nullptr);
        value.resize(static_cast<size_t>(length - 1));
        arguments.push_back(std::move(value));
    }
    LocalFree(wideArgv);
    return arguments;
#else
    return std::vector<std::string>(argv, argv + argc);
#endif
}

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    const std::vector<std::string> arguments = getArguments(argc, argv);
    if (arguments.size() != 3 && arguments.size() != 8) {
        std::cerr << "Usage: weirdm_40 <input_video> <output.webm> "
                     "[horizontal_anchor vertical_anchor linear|smooth duration_ms time_ms,width,height;...]\n";
        return 1;
    }

    const fs::path inputPath = fs::u8path(arguments[1]);
    const fs::path outputPath = fs::u8path(arguments[2]);
    video_transform::Axis axis = video_transform::Axis::Height;
    video_transform::HorizontalAnchor horizontalAnchor = video_transform::HorizontalAnchor::Center;
    video_transform::VerticalAnchor verticalAnchor = video_transform::VerticalAnchor::Center;
    video_transform::Interpolation interpolation = video_transform::Interpolation::Linear;
    std::string keyframeSpec;
    long long keyframeDurationMs = 0;
    int requestedWidth = 0;
    int requestedHeight = 40;
    const bool usesKeyframes = arguments.size() == 8 &&
        (arguments[3] == "left" || arguments[3] == "center" || arguments[3] == "right");

    if (usesKeyframes) {
        if (!parseHorizontalAnchor(arguments[3], horizontalAnchor) ||
            !parseVerticalAnchor(arguments[4], verticalAnchor) ||
            !parseInterpolation(arguments[5], interpolation) ||
            !parseNonnegativeTime(arguments[6], keyframeDurationMs) ||
            keyframeDurationMs <= 0) {
            std::cerr << "Invalid crop anchor, interpolation, or keyframe duration.\n";
            return 1;
        }
        keyframeSpec = arguments[7];
    } else if (arguments.size() == 8) {
        if (!parsePositiveInt(arguments[3], requestedWidth) ||
            !parsePositiveInt(arguments[4], requestedHeight) ||
            !parseAxis(arguments[5], axis) ||
            !parseHorizontalAnchor(arguments[6], horizontalAnchor) ||
            !parseVerticalAnchor(arguments[7], verticalAnchor)) {
            std::cerr << "Invalid size, resize axis, or crop anchor.\n";
            return 1;
        }
    }

    std::string extension = outputPath.extension().u8string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (extension != ".webm") {
        std::cerr << "The output file must use the .webm extension.\n";
        return 1;
    }

    std::error_code filesystemError;
    const fs::path tempRoot = fs::temp_directory_path(filesystemError);
    if (filesystemError) {
        std::cerr << "Could not locate a temporary directory: " << filesystemError.message() << "\n";
        return 1;
    }
    TemporaryDirectory temp{tempRoot / ("weirdm_tmp_" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))};
    if (!fs::create_directories(temp.path / "frames", filesystemError) ||
        filesystemError ||
        !fs::create_directories(temp.path / "parts", filesystemError) ||
        filesystemError) {
        std::cerr << "Could not create temporary folders: " << filesystemError.message() << "\n";
        return 1;
    }
    const fs::path framesDir = temp.path / "frames";
    const fs::path partsDir = temp.path / "parts";

    int sourceWidth = 0;
    int sourceHeight = 0;
    double fps = 30.0;
    std::vector<Keyframe> keyframes;
    const fs::path probeFile = temp.path / "probe.txt";
    const std::string probeCommand =
        "ffprobe -v error -select_streams v:0 -show_entries stream=width,height,avg_frame_rate "
        "-of csv=p=0 " + quote(utf8Path(inputPath)) + " > " + quote(utf8Path(probeFile));
    if (runCommand(probeCommand) != 0) {
        std::cerr << "ffprobe failed to read the input video.\n";
        return 1;
    }

    {
        std::ifstream probe(probeFile);
        std::string line;
        if (!probe || !std::getline(probe, line)) {
            std::cerr << "ffprobe returned no video stream information.\n";
            return 1;
        }
        std::replace(line.begin(), line.end(), ',', ' ');
        std::istringstream values(line);
        std::string frameRate;
        if (!(values >> sourceWidth >> sourceHeight >> frameRate)) {
            std::cerr << "Could not parse the input video's dimensions and frame rate.\n";
            return 1;
        }
        const size_t slash = frameRate.find('/');
        try {
            if (slash != std::string::npos) {
                const double numerator = std::stod(frameRate.substr(0, slash));
                const double denominator = std::stod(frameRate.substr(slash + 1));
                if (numerator > 0.0 && denominator > 0.0) {
                    fps = numerator / denominator;
                }
            } else {
                const double parsedRate = std::stod(frameRate);
                if (parsedRate > 0.0) {
                    fps = parsedRate;
                }
            }
        } catch (const std::exception&) {
            std::cerr << "Could not parse the frame rate reported by ffprobe.\n";
            return 1;
        }
    }

    sourceWidth = video_transform::evenFloor(sourceWidth);
    sourceHeight = video_transform::evenFloor(sourceHeight);
    if (sourceWidth < 2 || sourceHeight < 2) {
        std::cerr << "The input video has invalid dimensions.\n";
        return 1;
    }

    video_transform::Size minimum{sourceWidth, sourceHeight};
    if (arguments.size() == 3) {
        minimum.height = video_transform::evenFloor(std::min(40, sourceHeight));
    } else if (!usesKeyframes) {
        if (requestedWidth > sourceWidth || requestedHeight > sourceHeight) {
            std::cerr << "The minimum dimensions cannot be larger than the input video.\n";
            return 1;
        }
        minimum = {video_transform::evenFloor(requestedWidth),
                   video_transform::evenFloor(requestedHeight)};
    }

    if (usesKeyframes) {
        if (!parseKeyframes(keyframeSpec, keyframeDurationMs,
                            {sourceWidth, sourceHeight}, keyframes)) {
            std::cerr << "Invalid keyframe list; check times and dimensions.\n";
            return 1;
        }
    } else {
        if (axis == video_transform::Axis::Width) {
            minimum.height = sourceHeight;
        } else if (axis == video_transform::Axis::Height) {
            minimum.width = sourceWidth;
        }
        keyframes = {
            {0.0, {sourceWidth, sourceHeight}, 0},
            {1.0, minimum, 1}
        };
    }

    std::cout << "PROGRESS=1\n" << std::flush;
    std::cout << "Input: " << sourceWidth << "x" << sourceHeight << " at " << fps << " FPS\n";

    std::ostringstream extractCommand;
    extractCommand << "ffmpeg -y -v error -i " << quote(utf8Path(inputPath))
                   << " -fps_mode passthrough " << quote(utf8Path(framesDir / "%06d.png"));
    if (runCommand(extractCommand.str()) != 0) {
        std::cerr << "Failed to extract input video frames.\n";
        return 1;
    }

    int totalFrames = 0;
    for (const auto& entry : fs::directory_iterator(framesDir)) {
        if (entry.path().extension() == ".png") {
            ++totalFrames;
        }
    }
    if (totalFrames == 0) {
        std::cerr << "No video frames were extracted.\n";
        return 1;
    }
    std::cout << "PROGRESS=3\n" << std::flush;

    std::ofstream concatFile(temp.path / "concat.txt");
    if (!concatFile) {
        std::cerr << "Could not create the WebM concat list.\n";
        return 1;
    }
    const double frameDuration = 1.0 / fps;

    for (int frameIndex = 1; frameIndex <= totalFrames; ++frameIndex) {
        char frameName[32];
        std::snprintf(frameName, sizeof(frameName), "%06d.png", frameIndex);
        const fs::path framePath = framesDir / frameName;
        const fs::path partPath = partsDir / (std::to_string(frameIndex) + ".webm");

        const double progress = totalFrames > 1
            ? static_cast<double>(frameIndex - 1) / static_cast<double>(totalFrames - 1)
            : 1.0;
        const video_transform::Size frameSize =
            sizeAtProgress(keyframes, progress, interpolation);
        const int cropX = video_transform::cropOffset(sourceWidth, frameSize.width, horizontalAnchor);
        const int cropY = video_transform::cropOffset(sourceHeight, frameSize.height, verticalAnchor);

        std::ostringstream filter;
        filter << "crop=" << frameSize.width << ":" << frameSize.height << ":"
               << cropX << ":" << cropY << ":exact=1,setsar=1";

        std::ostringstream encodeCommand;
        encodeCommand << "ffmpeg -y -v error -loop 1 -framerate " << std::setprecision(10) << fps
                      << " -i " << quote(utf8Path(framePath))
                      << " -t " << std::setprecision(12) << frameDuration
                      << " -vf " << quote(filter.str())
                      << " -c:v libvpx -deadline realtime -cpu-used 8 -pix_fmt yuv420p "
                      << "-crf 38 -b:v 1M -an " << quote(utf8Path(partPath));
        if (runCommand(encodeCommand.str()) != 0) {
            std::cerr << "Failed to encode video frame " << frameIndex << ".\n";
            return 1;
        }

        concatFile << "file 'parts/" << frameIndex << ".webm'\n";
        if (!concatFile) {
            std::cerr << "Failed to write the WebM concat list.\n";
            return 1;
        }
        const int percent = 3 + frameIndex * 92 / totalFrames;
        std::cout << "PROGRESS=" << percent << "\n" << std::flush;
    }
    concatFile.close();

    const fs::path videoPath = temp.path / "video.webm";
    const std::string concatCommand =
        "ffmpeg -y -v error -f concat -safe 0 -i " +
        quote(utf8Path(temp.path / "concat.txt")) + " -c copy " + quote(utf8Path(videoPath));
    if (runCommand(concatCommand) != 0) {
        std::cerr << "Failed to join the resized WebM frames.\n";
        return 1;
    }

    const std::string muxCommand =
        "ffmpeg -y -v error -i " + quote(utf8Path(videoPath)) +
        " -i " + quote(utf8Path(inputPath)) +
        " -c:v copy -c:a libopus -b:a 128k -map 0:v:0 -map 1:a? "
        "-metadata title=WeirdM -shortest " + quote(utf8Path(outputPath));
    if (runCommand(muxCommand) != 0) {
        std::cerr << "Failed to add the source audio to the output WebM.\n";
        return 1;
    }

    std::cout << "PROGRESS=100\n" << std::flush;
    std::cout << "Done! Saved Discord-resizing WebM to: " << utf8Path(outputPath) << "\n";
    return 0;
}
