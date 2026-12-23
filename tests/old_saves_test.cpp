// app/old_saves.h: which data folder a start under RecompLauncher uses, over what 0.1.2 to 0.1.4 really left behind.
//   clang++ -std=c++20 -Iruntime tests/old_saves_test.cpp          (Linux)
// OLD_SAVES_SMALL_DISK=<empty folder on a small, separate disk>: the full disk for real, instead of a file size limit
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>

#include "app/old_saves.h"

namespace fs = std::filesystem;
using app::KeepOldSaves;

namespace {

int bad = 0;
void Check(const char* what, bool ok) {
    std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
    bad += !ok;
}

// ---- as it was in 0.1.4 (runtime/app/host.cpp), only the settings file's name written out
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
        bool data = name == "settings.toml" || name == "logs" || name == "profiles" || name == "textures" ||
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
// ----

fs::path g_root;
int g_n = 0;

void Put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

struct Install {
    fs::path root = g_root / std::to_string(g_n++), program = root / "usr/bin", launcher = root / "recompdata";
    explicit Install(bool old_saves = true) {
        Put(program / "Unchained", "program");
        fs::create_directories(launcher);
        if (!old_saves) return;
        Put(program / "settings.toml", "a = 1\n");
        Put(program / "hdd/E/UDATA/save.bin", std::string(300000, 's'));
        Put(program / "hdd/E/UDATA/two.bin", std::string(1000, 't'));
        Put(program / "save backups/one/save.bin", "backup");
    }
    bool Keep() const { return KeepOldSaves(program, launcher); }
};

// every name, kind, size, time and content below dir
std::map<std::string, std::string> Picture(const fs::path& dir) {
    std::map<std::string, std::string> all;
    for (auto& e : fs::recursive_directory_iterator(dir)) {
        std::ostringstream o;
        if (e.is_symlink()) o << "link " << fs::read_symlink(e.path()).string();
        else if (e.is_directory()) o << "folder";
        else o << std::ifstream(e.path(), std::ios::binary).rdbuf();
        if (!e.is_symlink()) o << '@' << e.last_write_time().time_since_epoch().count();
        all[e.path().string()] = o.str();
    }
    return all;
}

// in a process of its own: 0.1.4's copy with what make does to it first; its result, or -1 when it was killed
template <class F>
int OldCopy(const fs::path& from, const fs::path& to, F make) {
    std::fflush(stdout);
    pid_t pid = fork();
    if (!pid) {
        make();
        _exit(CopyEarlierData(from, to) ? 1 : 0);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

}  // namespace

int main() {
    char tmp[] = "/tmp/old_saves_XXXXXX";
    g_root = mkdtemp(tmp);
    {
        Install i(false);
        Check("a new player: the launcher's folder", !i.Keep());
        Check("0.1.4 on that", OldCopy(i.program, i.launcher, [] {}) == 1 && !i.Keep());
    }
    {
        Install i;
        Check("saves of 0.1.1, never copied: they stay in use", i.Keep());
        Check("0.1.4 copies them", OldCopy(i.program, i.launcher, [] {}) == 1);
        Check("a complete copy: the launcher's folder", !i.Keep());
    }
    {
        Install i;
        fs::path to = i.launcher;
        const char* small = std::getenv("OLD_SAVES_SMALL_DISK");
        if (small) to = small;
        auto before = Picture(i.program);
        int r = OldCopy(i.program, to, [&] {
            if (small) return;
            signal(SIGXFSZ, SIG_IGN);
            rlimit l{100000, 100000};
            setrlimit(RLIMIT_FSIZE, &l);
        });
        std::printf("    (%s)\n", small ? "a disk that is really full" : "a limit on the size of a file stands in for the full disk");
        Check("full disk: 0.1.4's copy fails", r == 0);
        Check("full disk: the old saves stay in use", KeepOldSaves(i.program, to));
        auto left = Picture(to);
        Check("full disk: the second start decides the same", KeepOldSaves(i.program, to));
        Check("full disk: nothing changed in either folder", Picture(i.program) == before && Picture(to) == left);
    }
    {
        // killed at any point of the copy, the renames at its end included
        int cut = 0, wrong = 0, changed = 0;
        for (int us = 0; us < 3000; us += 20) {
            Install i;
            auto before = Picture(i.program);
            int r = OldCopy(i.program, i.launcher, [us] {
                signal(SIGALRM, SIG_DFL);
                ualarm(useconds_t(us + 1), 0);
            });
            cut += r < 0;
            wrong += i.Keep() == fs::exists(i.launcher / ".copied-from-program-folder");
            changed += Picture(i.program) != before;
            fs::remove_all(i.root);
        }
        std::printf("    (cut off in %d of 150 tries)\n", cut);
        Check("copy cut off: the old saves stay in use unless the copy was complete", cut > 0 && !wrong && !changed);
    }
    {
        // between two renames: the disk is there under its name, the backups and the marker are not
        Install i;
        fs::copy(i.program / "hdd", i.launcher / "hdd", fs::copy_options::recursive);
        fs::copy(i.program / "save backups", i.launcher / "save backups.copying", fs::copy_options::recursive);
        Check("copy cut off between two renames: the old saves stay in use", i.Keep());
    }
    {
        Install i;
        Put(i.launcher / "hdd/E/UDATA/save.bin", "another game");
        Check("saves in both, no complete copy: the old ones stay in use", i.Keep());
        Check("and both are seen", app::HasSaves(i.launcher, i.program));
        Put(i.launcher / ".copied-from-program-folder", "x");
        Check("saves in both after a complete copy: the launcher's", !i.Keep());
    }
    {
        Install i;
        fs::rename(i.program / "hdd", i.launcher / "hdd");
        fs::rename(i.program / "save backups", i.launcher / "save backups");
        Check("moved by hand: the launcher's folder", !i.Keep());
        fs::create_directory_symlink(i.launcher / "hdd", i.program / "hdd");
        Check("moved, with a link left behind: the launcher's folder", !i.Keep());
    }
    {
        Install i;
        fs::rename(i.program / "hdd", i.root / "elsewhere");
        fs::remove_all(i.program / "save backups");
        fs::create_directory_symlink(i.root / "elsewhere", i.program / "hdd");
        Check("the old disk is a link to another place: it stays in use", i.Keep());
        fs::rename(i.root / "elsewhere", i.root / "away");
        Check("a link that leads nowhere just now: it stays in use", i.Keep());
    }
    {
        Install i(false);
        fs::remove_all(i.launcher);
        Put(i.program / "hdd/save.bin", "s");
        fs::create_directory_symlink(i.program, i.launcher);
        Check("both folders are one: the launcher's", !i.Keep());
    }
    {
        Install i(false);
        fs::create_directories(i.program / "hdd");
        Check("an empty old disk is no save", !i.Keep());
        Put(i.program / "hdd.copying/save.bin", "s");
        Check("nor is a copy that was cut off", !i.Keep());
    }
    if (geteuid() == 0) {
        std::printf("NOTCHECKED: folders without permission (running as root)\n");
    } else {
        Install i;
        fs::permissions(i.launcher, fs::perms::owner_read | fs::perms::owner_exec);
        Check("launcher's folder not writable: 0.1.4's copy fails", OldCopy(i.program, i.launcher, [] {}) == 0);
        Check("launcher's folder not writable: the old saves stay in use", i.Keep());
        fs::permissions(i.launcher, fs::perms::owner_all);
        fs::permissions(i.program / "hdd", fs::perms::none);
        Check("the old disk can't be read just now: it stays in use", i.Keep());
        fs::permissions(i.program / "hdd", fs::perms::owner_all);
        fs::permissions(i.program, fs::perms::none);
        Check("nothing beside the program can be seen: the old place stays in use", i.Keep());
        fs::permissions(i.program, fs::perms::owner_all);
    }
    fs::remove_all(g_root);
    std::printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
