// Linux, RecompLauncher: which folder holds the player's data, the launcher's ({install}/recompdata) or the older one
// beside the program ({install}/usr/bin), where 0.1 and 0.1.1 kept it. 0.1.2 to 0.1.4 copied it over once and then wrote
// a marker; nothing is copied any more, and a copy that never finished left the saves where they were.
//
// The rule: the launcher's folder, unless it has no saves and the older one does. 0.1.4 gave a copied disk its name only
// when every copy was complete, so saves in the launcher's folder are never half ones: a whole copy, or played since.
// The marker decides nothing but whether the player needs to be told about a second set, so losing it hides no saves.
//
// Only looks, never writes.
#pragma once

#ifdef __linux__
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace app {

// a saved game on a console disk: a file with something in it below E/UDATA, other than the pictures and names a title
// puts there at its first start. What can't be looked at counts: no save is passed over by mistake.
inline bool DiskHasSaves(const std::filesystem::path& disk) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path saves = disk / "E/UDATA";
    if (!fs::exists(saves, ec)) return bool(ec);
    fs::recursive_directory_iterator it(saves, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        std::error_code e;
        const std::string name = it->path().filename().string();
        if (name == "TitleMeta.xbx" || name == "TitleImage.xbx" || name == "SaveImage.xbx") continue;
        if (it->is_symlink(e)) return true;
        const bool file = it->is_regular_file(e);
        if (e || (file && (it->file_size(e) > 0 || e))) return true;
    }
    return bool(ec);
}

// settings.toml names another place for the disk (save_folder = "...")
inline bool NamesSaveFolder(const std::filesystem::path& settings) {
    std::ifstream in(settings);
    for (std::string line; std::getline(in, line);) {
        line.erase(std::remove_if(line.begin(), line.end(), [](unsigned char c) { return std::isspace(c); }), line.end());
        const std::string key = "save_folder=";
        if (line.rfind(key, 0) != 0) continue;
        line.erase(0, key.size());
        return line.size() > 2 && (line[0] == '"' || line[0] == '\'') && line[1] != line[0];
    }
    return false;
}

// the main disk (hdd, a second instance's hdd2 to hdd8), a profile's, or a folder the settings name. Not hdd.bak, a copy
// that was cut off (hdd.copying) or automatic backups. twin: another data folder; a disk that is the same one there (a
// link the player made) is no second set.
inline bool HasSaves(const std::filesystem::path& dir, const std::filesystem::path* twin = nullptr) {
    namespace fs = std::filesystem;
    auto same = [&](const fs::path& below) {
        std::error_code e;
        return twin && fs::equivalent(dir / below, *twin / below, e);
    };
    auto disk = [&](const fs::path& below) {
        std::error_code e;
        const fs::path p = dir / below;
        if (same(below)) return false;
        // a link that leads nowhere may be to a drive that is away
        if (fs::is_symlink(fs::symlink_status(p, e)) && !fs::exists(p, e)) return true;
        return DiskHasSaves(p);
    };
    if (disk("hdd")) return true;
    for (char n = '2'; n <= '8'; n++)
        if (disk(std::string("hdd") + n)) return true;
    std::error_code ec;
    if (fs::exists(dir / "profiles", ec) || ec) {
        fs::directory_iterator it(dir / "profiles", ec), end;
        for (; !ec && it != end; it.increment(ec)) {
            const fs::path profile = fs::path("profiles") / it->path().filename();
            if (disk(profile)) return true;
            for (char n = '2'; n <= '8'; n++)
                if (disk(profile / (std::string("hdd") + n))) return true;
        }
        if (ec) return true;
    }
    return NamesSaveFolder(dir / "settings.toml") && !same("settings.toml");
}

struct DataChoice {
    bool launcher;  // else the folder the game uses without a launcher
    enum Tell {
        Nothing,
        OldInUse,     // the saves are in the older folder only, and it stays in use
        Both,         // saves in both, and nothing says that the older ones were copied: the launcher's are used
        OnlyOld,      // saves in the older folder only, but the launcher's is used: the marker, or no writing there
        LauncherOut,  // the launcher's folder can't be used
    } tell;
};

inline DataChoice ChooseData(const std::filesystem::path& program, const std::filesystem::path& launcher) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (fs::equivalent(program, launcher, ec)) return {true, DataChoice::Nothing};
    if (access(launcher.c_str(), R_OK | X_OK) != 0) return {false, DataChoice::LauncherOut};
    const bool marker = fs::exists(launcher / ".copied-from-program-folder", ec);
    const bool old = HasSaves(program, &launcher);
    if (HasSaves(launcher)) return {true, old && !marker ? DataChoice::Both : DataChoice::Nothing};
    if (access(launcher.c_str(), W_OK) != 0) return {false, DataChoice::LauncherOut};
    if (!old) return {true, DataChoice::Nothing};
    if (marker || access(program.c_str(), R_OK | W_OK | X_OK) != 0) return {true, DataChoice::OnlyOld};
    return {false, DataChoice::OldInUse};
}

}  // namespace app
#endif
