// What the Windows and Linux hosts share: the program's folders, the instance number, UI lock and frame pacing
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>
#include <cwctype>
#include <fstream>
#include <thread>

#include "app/app.h"
#include "core/platform.h"

#ifndef _WIN32
#include <unistd.h>
#endif

namespace app {

#ifdef __linux__
namespace {
// the settings, disks, save backups, logs, texture packs, LUTs and screenshots an earlier start left in from, copied
// (never moved: from keeps them) into the data folder to, once. Each goes to <name>.copying first; only when every copy
// succeeded are they renamed into place, and the marker is written last. A copy that was killed or failed (a full disk)
// leaves no half disk under its real name, and the next start removes the *.copying it left and tries again. false:
// not copied this time.
bool CopyEarlierData(const std::filesystem::path& from, const std::filesystem::path& to) {
    namespace fs = std::filesystem;
    const std::string part = ".copying";
    const fs::path marker = to / ".copied-from-program-folder";
    auto partial = [&](const std::string& s) {
        return s.size() > part.size() && s.compare(s.size() - part.size(), part.size(), part) == 0;
    };
    std::error_code ec;
    if (fs::equivalent(from, to, ec) || fs::exists(marker, ec)) return true;
    std::vector<fs::path> left;  // what an interrupted start left half copied
    for (fs::directory_iterator it(to, ec), end; !ec && it != end; it.increment(ec))
        if (partial(it->path().filename().string())) left.push_back(it->path());
    for (auto& p : left)
        if (!ec) fs::remove_all(p, ec);
    if (ec) return false;
    std::vector<std::string> copied;
    bool ok = true;
    for (fs::directory_iterator it(from, ec), end; ok && !ec && it != end; it.increment(ec)) {
        std::string name = it->path().filename().string();
        bool data = name == kGame.settings || name == "logs" || name == "profiles" || name == "textures" ||
                    name == "luts" || name == "screenshots" || name.rfind("hdd", 0) == 0 ||
                    name.rfind("save backups", 0) == 0;
        if (!data || partial(name)) continue;
        std::error_code e;
        if (fs::exists(to / name, e)) continue;  // renamed into place by a start stopped before the marker
        if (!e) fs::copy(it->path(), to / (name + part), fs::copy_options::recursive, e);
        if (e) ok = false;
        copied.push_back(name);
    }
    if (ec) ok = false;
    for (auto& name : copied) {
        std::error_code e;
        if (ok) fs::rename(to / (name + part), to / name, e);
        if (!ok || e) {
            ok = false;
            fs::remove_all(to / (name + part), e);
        }
    }
    if (!ok) return false;
    std::ofstream out(marker);
    out << from.string() << '\n';
    return bool(out.flush());
}
}  // namespace
#endif

std::filesystem::path DataDir() {
    static const std::filesystem::path dir = [] {
        std::wstring var;
        for (const wchar_t* c = kGame.name; *c; c++) var += wchar_t(std::towupper(*c));
        var += L"_DATA_ROOT";
        std::wstring v = platform::Env(var.c_str());
        if (!v.empty()) {
            std::filesystem::path p(v);
            std::error_code ec;
            std::filesystem::create_directories(p, ec);
            if (p.is_absolute() && std::filesystem::is_directory(p, ec)) return p;
        }
#ifdef __APPLE__
        // RecompLauncher's data folder for the game, as on Linux (nothing earlier to copy: macOS starts here)
        std::wstring launcher = platform::Env(L"RECOMPLAUNCHER_DATA");
        if (!launcher.empty()) {
            std::filesystem::path p(launcher);
            std::error_code ec;
            std::filesystem::create_directories(p, ec);
            if (p.is_absolute() && std::filesystem::is_directory(p, ec)) return p;
        }
        // a portable.txt beside the program, or beside Unchained.app, keeps everything in that folder
        {
            std::filesystem::path home = InAppBundle() ? ExeDir().parent_path().parent_path().parent_path() : ExeDir();
            std::error_code ec;
            if (std::filesystem::is_regular_file(home / "portable.txt", ec)) return home;
        }
        // an .app (signed, and read only when macOS runs it from where it was downloaded), or a folder the program
        // cannot write: ~/Library/Application Support/<name>
        if (InAppBundle() || access(ExeDir().c_str(), W_OK) != 0) {
            std::filesystem::path p =
                std::filesystem::path(platform::Env(L"HOME")) / "Library" / "Application Support" / kGame.name;
            std::error_code ec;
            std::filesystem::create_directories(p, ec);
            if (!ec) return p;
        }
        return ExeDir();
#else
#ifdef __linux__
        // RecompLauncher's data folder for the game ({install}/recompdata), over a portable.txt: an unpacked AppImage's
        // folder is replaced on every update. What an earlier start wrote beside the program is copied there once;
        // until that copy has succeeded the program's folder stays the data folder, as before, so a start never runs on
        // a half-copied disk, or on a new empty one that would hide the old saves from the copy.
        std::wstring launcher = platform::Env(L"RECOMPLAUNCHER_DATA");
        if (!launcher.empty()) {
            std::filesystem::path p(launcher);
            std::error_code ec;
            std::filesystem::create_directories(p, ec);
            if (p.is_absolute() && std::filesystem::is_directory(p, ec) && CopyEarlierData(ExeDir(), p)) return p;
        }
#endif
        // a portable.txt beside the program, or beside the AppImage, keeps everything in that folder
        {
            std::filesystem::path home = ExeDir();
            std::wstring appimage = platform::Env(L"APPIMAGE");
            if (!appimage.empty()) home = std::filesystem::path(appimage).parent_path();
            std::error_code ec;
            if (std::filesystem::is_regular_file(home / "portable.txt", ec)) return home;
        }
#ifndef _WIN32
        // an AppImage, or an installed copy, runs from a folder it cannot write: the player's data goes to
        // $XDG_DATA_HOME/<name> (~/.local/share/<name>)
        if (!platform::Env(L"APPIMAGE").empty() || access(ExeDir().c_str(), W_OK) != 0) {
            std::wstring xdg = platform::Env(L"XDG_DATA_HOME");
            std::filesystem::path base = xdg.empty() ? std::filesystem::path(platform::Env(L"HOME")) / ".local" / "share"
                                                     : std::filesystem::path(xdg);
            std::filesystem::path p = base / kGame.name;
            std::error_code ec;
            std::filesystem::create_directories(p, ec);
            if (!ec) return p;
        }
#endif
        return ExeDir();
#endif
    }();
    return dir;
}

#ifdef __APPLE__
bool InAppBundle() { return ExeDir().filename() == "MacOS" && ExeDir().parent_path().filename() == "Contents"; }

// ~/Library/Caches/<name> beside ~/Library/Application Support/<name>: macOS may clear it, the game rebuilds it
std::filesystem::path CacheDir() {
    static const std::filesystem::path dir = [] {
        std::filesystem::path home(platform::Env(L"HOME"));
        if (DataDir() != home / "Library" / "Application Support" / kGame.name) return DataDir() / "cache";
        return home / "Library" / "Caches" / kGame.name;
    }();
    return dir;
}
std::filesystem::path ResourceDir() { return InAppBundle() ? ExeDir().parent_path() / "Resources" : ExeDir(); }

std::filesystem::path VulkanLoader() {
    const std::filesystem::path places[] = {ExeDir().parent_path() / "Frameworks", ExeDir(), "/opt/homebrew/lib",
                                            "/usr/local/lib"};
    for (const auto& dir : places) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(dir / "libvulkan.1.dylib", ec)) return dir / "libvulkan.1.dylib";
    }
    return {};
}
#else
std::filesystem::path CacheDir() { return DataDir() / "cache"; }
std::filesystem::path ResourceDir() { return ExeDir(); }
#endif

std::filesystem::path ExeDir() { return platform::ExePath().parent_path(); }

int Instance() {
    static const int n = std::max(0, std::min(8, platform::ArgInt(L"--instance", 0)));
    return n;
}

std::recursive_mutex& UiLock() {
    static std::recursive_mutex m;
    return m;
}

namespace {
const auto g_start = std::chrono::steady_clock::now();  // the program's start, the keys' time base
}

void StartScriptedKeys(void (*press)(uint32_t vk)) {
    const char* text = std::getenv("XBE_KEYS");
    if (!text || !*text) return;
    std::vector<std::pair<double, uint32_t>> keys;
    std::string all = text;
    for (size_t pos = 0; pos < all.size();) {
        size_t comma = all.find(',', pos);
        std::string item = all.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
        size_t colon = item.find(':');
        if (colon != std::string::npos)
            keys.push_back({std::atof(item.substr(0, colon).c_str()), uint32_t(std::atoi(item.c_str() + colon + 1))});
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    std::sort(keys.begin(), keys.end());
    std::thread([keys, press] {
        for (const auto& [at, vk] : keys) {
            std::this_thread::sleep_until(g_start + std::chrono::duration<double>(at));
            press(vk);
        }
    }).detach();
}

void Pace() {
    using clock = std::chrono::steady_clock;
    static clock::time_point next = clock::now();
    uint32_t cap = Get().fps_cap;
    if (cap == kFpsCapRefresh) cap = RefreshRate();
    // VRR: under the refresh rate, so frames stay inside the display's variable range instead of meeting its ceiling
    // (not on macOS: a game's window gets no variable refresh there, and 57 at 60 Hz repeats a frame every 20)
#ifndef __APPLE__
    constexpr uint32_t kVrrMargin = 3;
    if (Get().vsync_mode == VSync::Vrr) {
        uint32_t hz = RefreshRate();
        if (hz > kVrrMargin * 10 && (!cap || cap > hz - kVrrMargin)) cap = hz - kVrrMargin;
    }
#endif
    // VSync On or Adaptive with a cap at (or over) the refresh rate: the refresh paces the frames. A timer at the
    // rounded rate (144 against a 143.9 or 144.1 Hz screen) drifts against it and every few seconds misses a refresh,
    // a held frame on On and a tear on Adaptive
    // (macOS: VRR is On there, see above)
#ifdef __APPLE__
    if (cap && (Get().vsync_mode == VSync::On || Get().vsync_mode == VSync::Adaptive ||
                Get().vsync_mode == VSync::Vrr)) {
#else
    if (cap && (Get().vsync_mode == VSync::On || Get().vsync_mode == VSync::Adaptive)) {
#endif
        uint32_t hz = RefreshRate();
        if (hz && cap + 1 >= hz) cap = 0;
    }
    auto now = clock::now();
    if (!cap) {
        next = now;
        return;
    }
    auto period = std::chrono::nanoseconds(1000000000ull / cap);
    next += period;
    if (next < now - period) next = now;
    while (clock::now() + std::chrono::milliseconds(2) < next) platform::SleepMs(1);
    while (clock::now() < next) std::this_thread::yield();
}

}  // namespace app
