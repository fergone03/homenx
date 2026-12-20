#pragma once
#include <switchu/lock_picture.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

// Wallpaper sets: sdmc:/config/SwitchU/fondos/<set>/{720,1080}/*.jpg. fondos_modo.txt names
// the set ("onepiece", "pokemon") or "aleatorio": a set at random each time the console locks.
// The lock screen, HOME, Settings and the user picker all take their pictures from that one
// set. No fondos_modo.txt: off, everything as before.
namespace switchu::fondos {

inline constexpr const char* kRoot = "sdmc:/config/SwitchU/fondos";
inline constexpr const char* kModePath = "sdmc:/config/SwitchU/fondos_modo.txt";
inline constexpr const char* kCurrentPath = "sdmc:/config/SwitchU/fondos_actual.txt";
inline constexpr const char* kRandom = "aleatorio";

inline std::string readLine(const char* path) {
    std::string s;
    std::getline(std::ifstream(path), s);
    while (!s.empty() && (s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
}

inline std::string mode() { return readLine(kModePath); }
inline std::string current() { return mode().empty() ? std::string() : readLine(kCurrentPath); }

inline void setMode(const std::string& m) {
    std::error_code ec;
    std::filesystem::create_directories("sdmc:/config/SwitchU", ec);
    std::ofstream(kModePath, std::ios::trunc) << m;
}

// The sets there are (folders under kRoot), by name.
inline std::vector<std::string> sets() {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(kRoot, ec))
        if (e.is_directory(ec)) out.push_back(e.path().filename().string());
    std::sort(out.begin(), out.end());
    return out;
}

// A set's pictures at one size ("720" or "1080"), by name.
inline std::vector<std::string> pictures(const std::string& set, const char* size) {
    std::vector<std::string> out;
    if (set.empty()) return out;
    const std::string dir = std::string(kRoot) + "/" + set + "/" + size;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        std::string ext = e.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
        if (e.is_regular_file(ec) && (ext == ".jpg" || ext == ".jpeg" || ext == ".png"))
            out.push_back(dir + "/" + e.path().filename().string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

// One of them, other than avoid when there are more.
inline std::string pick(const std::vector<std::string>& from, std::uint64_t seed, const std::string& avoid = {}) {
    std::vector<std::string> v = from;
    if (v.size() > 1) v.erase(std::remove(v.begin(), v.end(), avoid), v.end());
    return v.empty() ? std::string() : v[(seed ^ (seed >> 17)) % v.size()];
}

inline void writeList(const char* path, const std::vector<std::string>& lines) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    std::ofstream out(path, std::ios::trunc);
    for (const auto& line : lines) out << line << '\n';
}

// At each lock: the set for this time, and both looks' picture lists pointed at it
// (lock_pictures.txt, SwitchU's and CardsNX's home_wallpapers.txt). "" when off.
inline std::string apply(std::uint64_t seed) {
    const std::string m = mode();
    if (m.empty()) return {};
    const auto all = sets();
    std::string set = m;
    if (m == kRandom) {
        if (all.empty()) return {};
        set = all[(seed ^ (seed >> 23)) % all.size()];
    }
    const auto big = pictures(set, "1080"), small = pictures(set, "720");
    if (big.empty() || small.empty()) return {};
    lockpicture::savePlaylist(big);
    lockpicture::setRotation(true);
    writeList("sdmc:/config/SwitchU/home_wallpapers.txt", big);
    writeList("sdmc:/config/CardsNX/home_wallpapers.txt", small);
    std::ofstream(kCurrentPath, std::ios::trunc) << set;
    return set;
}

} // namespace switchu::fondos
