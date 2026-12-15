#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace fs = std::filesystem;

constexpr int TARGET_MIN_HEIGHT = 40;

static int run_cmd(const std::string& cmd) {
#ifdef _WIN32
    int len = MultiByteToWideChar(CP_UTF8, 0, cmd.c_str(), -1, nullptr, 0);
    std::wstring wcmd(len > 0 ? len - 1 : 0, L'\0');
    if (len > 0) MultiByteToWideChar(CP_UTF8, 0, cmd.c_str(), -1, wcmd.data(), len);
    return _wsystem(wcmd.c_str());
#else
    return std::system(cmd.c_str());
#endif
}

static std::string quote(const std::string& s) {
    return "\"" + s + "\"";
}

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    std::vector<std::string> args;
    if (wargv) {
        for (int i = 0; i < wargc; ++i) {
            int len = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, nullptr, 0, nullptr, nullptr);
            std::string s(len > 0 ? len - 1 : 0, '\0');
            if (len > 0) WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, s.data(), len, nullptr, nullptr);
            args.push_back(std::move(s));
        }
        LocalFree(wargv);
    }
#else
    std::vector<std::string> args(argv, argv + argc);
#endif

    if (args.size() < 3) {
        std::cerr << "Usage: " << (args.empty() ? "weirdm_40" : args[0]) << " <input_video> <output.webm>\n";
        return 1;
    }

    const std::string in_path = args[1];
    const std::string out_path = args[2];

    fs::path tmp_dir = fs::current_path() / "_weirdm_tmp";
    fs::path frames_dir = tmp_dir / "frames";
    fs::path parts_dir = tmp_dir / "parts";
    fs::remove_all(tmp_dir);
    fs::create_directories(frames_dir);
    fs::create_directories(parts_dir);

    // 1. Probe original height and fps
    int orig_h = 480;
    double fps = 30.0;
    {
        std::string probe_txt = (tmp_dir / "probe.txt").string();
        std::string cmd = "ffprobe -v error -select_streams v:0 -show_entries stream=height,r_frame_rate -of csv=p=0 " +
                          quote(in_path) + " > " + quote(probe_txt);
        if (run_cmd(cmd) == 0) {
            std::ifstream pf(probe_txt);
            std::string line;
            if (std::getline(pf, line)) {
                size_t comma = line.find(',');
                if (comma != std::string::npos) {
                    orig_h = std::max(TARGET_MIN_HEIGHT, std::stoi(line.substr(0, comma)));
                    std::string rate = line.substr(comma + 1);
                    size_t slash = rate.find('/');
                    if (slash != std::string::npos) {
                        double num = std::stod(rate.substr(0, slash));
                        double den = std::stod(rate.substr(slash + 1));
                        if (den > 0) fps = num / den;
                    } else if (!rate.empty()) {
                        fps = std::stod(rate);
                    }
                }
            }
        }
    }

    std::cout << "Input height: " << orig_h << "px, FPS: " << fps << "\n";

    // 2. Extract frames
    std::string extract_cmd = "ffmpeg -y -v error -i " + quote(in_path) + " " +
                              quote((frames_dir / "%06d.png").string());
    if (run_cmd(extract_cmd) != 0) {
        std::cerr << "Failed to extract frames\n";
        return 1;
    }

    int total_frames = 0;
    for (const auto& entry : fs::directory_iterator(frames_dir)) {
        if (entry.path().extension() == ".png") total_frames++;
    }
    if (total_frames == 0) {
        std::cerr << "No frames extracted\n";
        return 1;
    }
    std::cout << "Extracted " << total_frames << " frames. Encoding resizing WebM parts...\n";

    // 3. Encode each frame as a WebM part with height shrinking from orig_h down to 40px
    std::ofstream concat_file(tmp_dir / "concat.txt");
    for (int i = 1; i <= total_frames; ++i) {
        char fname[32];
        std::snprintf(fname, sizeof(fname), "%06d.png", i);
        fs::path frame_path = frames_dir / fname;
        fs::path part_path = parts_dir / (std::to_string(i) + ".webm");

        double t = (total_frames > 1) ? static_cast<double>(i - 1) / (total_frames - 1) : 1.0;
        int h = static_cast<int>(std::round(orig_h - t * (orig_h - TARGET_MIN_HEIGHT)));
        h = std::max(TARGET_MIN_HEIGHT, h);
        if (h % 2 != 0) h += 1;

        std::ostringstream oss;
        oss << "ffmpeg -y -v error -loop 1 -i " << quote(frame_path.string())
            << " -t " << (1.0 / fps)
            << " -vf " << quote("scale=iw:" + std::to_string(h) + ",setsar=1:1,fps=" + std::to_string(fps))
            << " -c:v libvpx -pix_fmt yuv420p -crf 42 -b:v 1M -an "
            << quote(part_path.string());

        if (run_cmd(oss.str()) != 0) {
            std::cerr << "Failed encoding frame " << i << "\n";
            return 1;
        }
        concat_file << "file 'parts/" << i << ".webm'\n";
    }
    concat_file.close();

    // 4. Concatenate all WebM parts
    fs::path vid_webm = tmp_dir / "vid.webm";
    std::string concat_cmd = "ffmpeg -y -v error -f concat -safe 0 -i " +
                             quote((tmp_dir / "concat.txt").string()) +
                             " -c copy " + quote(vid_webm.string());
    if (run_cmd(concat_cmd) != 0) {
        std::cerr << "Failed to concatenate WebM parts\n";
        return 1;
    }

    // 5. Mux with original audio
    std::string mux_cmd = "ffmpeg -y -v error -i " + quote(vid_webm.string()) +
                          " -i " + quote(in_path) +
                          " -c:v copy -map 0:v -map 1:a? -metadata title=WeirdM -shortest " +
                          quote(out_path);
    if (run_cmd(mux_cmd) != 0) {
        std::cerr << "Failed to mux audio\n";
        return 1;
    }

    fs::remove_all(tmp_dir);
    std::cout << "Done! Saved Discord-resizing WebM to: " << out_path << "\n";
    return 0;
}
