#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <vector>

// The lock screen's own picture, shared by both looks (HomeNX's Settings > HomeNX
// and CardsNX's Settings > Look). It's shown sharp, not frosted. The file holds
// the picture's path; missing or empty means each look's usual background.
namespace switchu::lockpicture {

inline constexpr const char* kPath = "sdmc:/config/SwitchU/lock_picture.txt";

inline std::string get() {
    std::string picture;
    std::getline(std::ifstream(kPath), picture);
    return picture;
}

inline void set(const std::string& picture) {
    std::error_code ec;
    std::filesystem::create_directories("sdmc:/config/SwitchU", ec);
    std::ofstream(kPath) << picture;
}

inline constexpr const char* kPlaylistPath = "sdmc:/config/SwitchU/lock_pictures.txt";
inline constexpr const char* kRotatePath = "sdmc:/config/SwitchU/lock_picture_shuffle";

inline std::vector<std::string> playlist() {
    std::vector<std::string> pictures;
    std::ifstream in(kPlaylistPath);
    std::string path;
    while (pictures.size() < 256 && std::getline(in, path)) {
        if (!path.empty() && path.back() == '\r') path.pop_back();
        if (!path.empty() && std::find(pictures.begin(), pictures.end(), path) == pictures.end()) pictures.push_back(path);
    }
    return pictures;
}

inline void savePlaylist(const std::vector<std::string>& pictures) {
    std::error_code ec;
    std::filesystem::create_directories("sdmc:/config/SwitchU", ec);
    const std::string temporary = std::string(kPlaylistPath) + ".tmp";
    {
        std::ofstream out(temporary, std::ios::trunc);
        for (const auto& path : pictures) if (!path.empty() && path.find_first_of("\r\n") == std::string::npos) out << path << '\n';
        out.flush();
        if (!out) return;
    }
    std::filesystem::rename(temporary, kPlaylistPath, ec);
    if (ec) { // fsdev's SD filesystem does not replace an existing destination.
        std::filesystem::remove(kPlaylistPath, ec);
        if (!ec) std::filesystem::rename(temporary, kPlaylistPath, ec);
    }
}

inline bool rotationEnabled() {
    std::error_code ec;
    return std::filesystem::exists(kRotatePath, ec);
}

inline void setRotation(bool enabled) {
    std::error_code ec;
    std::filesystem::create_directories("sdmc:/config/SwitchU", ec);
    if (enabled) std::ofstream(kRotatePath) << '1';
    else std::filesystem::remove(kRotatePath, ec);
}

// Locked and ignored for this many seconds: standby (both looks). Settings > Lock screen.
inline constexpr const char* kSleepPath = "sdmc:/config/SwitchU/lock_sleep_seconds.txt";

inline int sleepSeconds(int fallback) {
    int s = 0;
    std::ifstream(kSleepPath) >> s;
    return s > 0 ? s : fallback;
}

inline void setSleepSeconds(int s) {
    std::error_code ec;
    std::filesystem::create_directories("sdmc:/config/SwitchU", ec);
    std::ofstream(kSleepPath, std::ios::trunc) << s;
}

// A random picture at each lock, never the same one twice in a row, retaining the last usable one if files were removed.
inline std::string next(std::uint64_t seed) {
    const std::string previous = get();
    if (!rotationEnabled()) return previous;
    auto pictures = playlist();
    std::error_code ec;
    pictures.erase(std::remove_if(pictures.begin(), pictures.end(), [&ec](const std::string& path) {
        return !std::filesystem::is_regular_file(path, ec);
    }), pictures.end());
    if (pictures.empty()) return previous;
    if (pictures.size() > 1) pictures.erase(std::remove(pictures.begin(), pictures.end(), previous), pictures.end());
    const std::string chosen = pictures[(seed ^ (seed >> 17)) % pictures.size()];
    set(chosen);
    return chosen;
}

// Compute whether lock screen text regions are bright enough to need a 1 px black outline.
inline void analyzeBrightnessZones(const std::uint8_t* rgba, int w, int h,
                                   bool& clockOutline, bool& battOutline, bool& hintOutline) {
    clockOutline = battOutline = hintOutline = false;
    if (!rgba || w <= 0 || h <= 0) return;
    auto zoneBright = [&](float x0f, float y0f, float x1f, float y1f) -> bool {
        const int x0 = std::clamp(static_cast<int>(w * x0f), 0, w - 1);
        const int y0 = std::clamp(static_cast<int>(h * y0f), 0, h - 1);
        const int x1 = std::clamp(static_cast<int>(w * x1f), x0 + 1, w);
        const int y1 = std::clamp(static_cast<int>(h * y1f), y0 + 1, h);
        const int step = std::max(1, std::min(x1 - x0, y1 - y0) / 32);
        double sum = 0.0;
        int total = 0, bright = 0;
        for (int y = y0; y < y1; y += step) {
            for (int x = x0; x < x1; x += step) {
                const std::uint8_t* p = rgba + (static_cast<size_t>(y) * w + x) * 4u;
                const float luma = (0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]) / 255.f;
                sum += luma;
                if (luma >= 0.68f) ++bright;
                ++total;
            }
        }
        if (total <= 0) return false;
        const float avg = static_cast<float>(sum / total);
        const float brightFrac = static_cast<float>(bright) / static_cast<float>(total);
        return avg >= 0.50f || brightFrac >= 0.20f;
    };
    clockOutline = zoneBright(0.25f, 0.22f, 0.75f, 0.58f);
    battOutline  = zoneBright(0.80f, 0.00f, 1.00f, 0.12f);
    hintOutline  = zoneBright(0.30f, 0.82f, 0.70f, 0.96f);
}

// Where the Album is: the SD card's, and emuMMC's own when it runs one (its
// emummc.ini's nintendo_path) -- its screenshots are there, not in
// sdmc:/Nintendo ("the Album doesn't show all your photos").
inline std::vector<std::string> albumFolders() {
    std::vector<std::string> out{"sdmc:/Nintendo/Album"};
    std::ifstream ini("sdmc:/emuMMC/emummc.ini");
    std::string line, nintendo;
    bool enabled = false;
    while (std::getline(ini, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("enabled=", 0) == 0) enabled = line.substr(8) != "0";
        if (line.rfind("nintendo_path=", 0) == 0) nintendo = line.substr(14);
    }
    while (!nintendo.empty() && nintendo.front() == '/') nintendo.erase(0, 1);
    if (enabled && !nintendo.empty()) out.push_back("sdmc:/" + nintendo + "/Album");
    return out;
}

// The newest screenshots in every Album, newest first (its folders are the date:
// year, month, day; the files start with the time). With videos: those too.
inline std::vector<std::string> newestScreenshots(size_t count, bool videos = false) {
    using Named = std::map<std::string, std::vector<std::string>, std::greater<>>;
    auto inside = [videos](const std::vector<std::string>& dirs, bool pictures) { // by name, the newest first
        Named out;
        std::error_code ec;
        for (const std::string& dir : dirs)
            for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
                if (pictures) {
                    std::string ext = e.path().extension().string();
                    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
                    if (!e.is_regular_file(ec) || (ext != ".jpg" && !(videos && ext == ".mp4"))) continue;
                } else if (!e.is_directory(ec)) {
                    continue;
                }
                out[e.path().filename().string()].push_back(e.path().string());
            }
        return out;
    };
    // Album/Extra/<software>/year/month/day: what some software keeps apart.
    std::vector<std::string> roots = albumFolders();
    {
        std::error_code ec;
        for (const std::string& album : albumFolders())
            for (const auto& e : std::filesystem::directory_iterator(album + "/Extra", ec))
                if (e.is_directory(ec)) roots.push_back(e.path().string());
    }
    std::vector<std::string> shots;
    for (const auto& year : inside(roots, false))
        for (const auto& month : inside(year.second, false))
            for (const auto& day : inside(month.second, false))
                for (const auto& shot : inside(day.second, true))
                    for (const std::string& file : shot.second) {
                        if (shots.size() >= count) return shots;
                        shots.push_back(file);
                    }
    return shots;
}

} // namespace switchu::lockpicture
