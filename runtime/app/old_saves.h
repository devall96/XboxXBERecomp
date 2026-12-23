// Linux, RecompLauncher: 0.1.2 to 0.1.4 copied what older versions had left beside the program into the launcher's data
// folder, once, and wrote a marker when the copy was complete. Nothing is copied any more. A player whose copy never
// finished (a full disk), or who never ran one of those versions, still has the saves beside the program: the game goes on
// using that place then, as those versions did, instead of starting without saves in the launcher's folder.
//
// Only looks, never writes. The launcher's updates leave files the game wrote where they are.
#pragma once

#include <algorithm>
#include <filesystem>
#include <string>
#include <system_error>

namespace app {

// a console disk, save backups or profiles in dir. twin: the other data folder; an entry that is the same folder there (a
// link the player made) is no second copy. Whatever can't be looked at counts as saves: nothing is hidden by mistake.
inline bool HasSaves(const std::filesystem::path& dir, const std::filesystem::path& twin) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists(dir, ec)) return bool(ec);
    fs::directory_iterator it(dir, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        std::string name = it->path().filename().string();
        const std::string part = ".copying";  // a copy that was cut off
        if (name.size() > part.size() && name.compare(name.size() - part.size(), part.size(), part) == 0) continue;
        if (name.rfind("hdd", 0) != 0 && name.rfind("save backups", 0) != 0 && name != "profiles") continue;
        std::error_code e;
        if (fs::equivalent(it->path(), twin / name, e)) continue;
        bool link = fs::is_symlink(it->symlink_status(e));
        if (!link && !fs::is_directory(it->path(), e)) continue;
        // an empty folder holds nothing to lose; a link that leads nowhere may be to a drive that is away
        if (fs::is_empty(it->path(), e) && !e) continue;
        return true;
    }
    return bool(ec);
}

// true: the saves beside the program are the player's current ones, launcher is not to be used
inline bool KeepOldSaves(const std::filesystem::path& program, const std::filesystem::path& launcher) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (fs::equivalent(program, launcher, ec) || fs::exists(launcher / ".copied-from-program-folder", ec)) return false;
    return HasSaves(program, launcher);
}

}  // namespace app
