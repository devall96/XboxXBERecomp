// app/old_saves.h: which data folder a start under RecompLauncher uses: every row of the table, then what 0.1.2 to 0.1.4
// really left behind. Each case is asked twice (a second start), and must leave every file as it was.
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
using app::DataChoice;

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

const char* Name(DataChoice c) {
    static const char* const tell[] = {"nothing to tell", "old in use", "both", "only old", "launcher out", "read only"};
    static std::string s;
    s = std::string(c.launcher ? "launcher's folder, " : "program's folder, ") + tell[c.tell];
    return s.c_str();
}

struct Install {
    fs::path root = g_root / ("Spiele \xc3\xa9 " + std::to_string(g_n++)), program = root / "usr/bin",
             launcher = root / "recompdata";
    explicit Install(bool old_saves = true) {
        Put(program / "Unchained", "program");
        fs::create_directories(launcher);
        if (old_saves) Saves(program);
    }
    static void Saves(const fs::path& dir) {
        Put(dir / "settings.toml", "a = 1\nsave_folder = \"\"\n");
        Put(dir / "hdd/E/UDATA/45530011/TitleMeta.xbx", "title");
        Put(dir / "hdd/E/UDATA/45530011/42A1/game00.dat", std::string(300000, 's'));
        Put(dir / "hdd/E/UDATA/45530011/42A1/game01.dat", std::string(1000, 't'));
        Put(dir / "save backups/one/game00.dat", "backup");
    }
    // what a start makes without anything being saved
    static void NoSaves(const fs::path& dir) {
        Put(dir / "hdd/E/UDATA/45530011/TitleMeta.xbx", "title");
        Put(dir / "hdd/E/UDATA/45530011/TitleImage.xbx", "picture");
        fs::create_directories(dir / "hdd/E/UDATA/45530011/42A1");
        fs::create_directories(dir / "hdd/X");
    }
    void Marker() const { Put(launcher / ".copied-from-program-folder", "x"); }
    void Is(const char* what, bool uses_launcher, DataChoice::Tell tell) const {
        DataChoice a = app::ChooseData(program, launcher), b = app::ChooseData(program, launcher);
        bool ok = a.launcher == uses_launcher && a.tell == tell && b.launcher == a.launcher && b.tell == a.tell;
        Check(what, ok);
        if (!ok) std::printf("    got: %s\n", Name(a));
    }
};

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
    const bool L = true, P = false;  // the launcher's folder, the program's
    // ---- the table: launcher's saves, older saves, marker
    enum { None, Here, Unread };
    struct Row {
        int launcher, old;
        bool marker, uses_launcher;
        DataChoice::Tell tell;
    };
    const Row rows[] = {
        {None, None, false, L, DataChoice::Nothing},   {None, None, true, L, DataChoice::Nothing},
        {None, Here, false, P, DataChoice::OldInUse},  {None, Here, true, L, DataChoice::OnlyOld},
        {None, Unread, false, P, DataChoice::OldInUse}, {None, Unread, true, L, DataChoice::OnlyOld},
        {Here, None, false, L, DataChoice::Nothing},   {Here, None, true, L, DataChoice::Nothing},
        {Here, Here, false, L, DataChoice::Both},      {Here, Here, true, L, DataChoice::Nothing},
        {Here, Unread, false, L, DataChoice::Both},    {Here, Unread, true, L, DataChoice::Nothing},
        {Unread, None, false, L, DataChoice::ReadOnly}, {Unread, None, true, L, DataChoice::ReadOnly},
        {Unread, Here, false, L, DataChoice::ReadOnly}, {Unread, Here, true, L, DataChoice::ReadOnly},
        {Unread, Unread, false, L, DataChoice::ReadOnly}, {Unread, Unread, true, L, DataChoice::ReadOnly},
    };
    const bool root = geteuid() == 0;
    if (root) std::printf("NOTCHECKED: folders without permission (running as root)\n");
    for (const Row& r : rows)
        for (int made = 0; made < 2; made++) {  // no disk at all, or one with nothing saved on it
            if (root && (r.launcher == Unread || r.old == Unread)) continue;
            Install i(false);
            auto fill = [&](const fs::path& dir, int state) {
                if (state == None && made) Install::NoSaves(dir);
                if (state != None) Install::Saves(dir);
            };
            fill(i.launcher, r.launcher);
            fill(i.program, r.old);
            if (r.marker) i.Marker();
            auto before = Picture(i.root);
            auto shut = [&](const fs::path& dir, int state, fs::perms p) {
                if (state == Unread) fs::permissions(dir / "hdd", p);
            };
            shut(i.launcher, r.launcher, fs::perms::none);
            shut(i.program, r.old, fs::perms::none);
            const char* word[] = {"none", "there", "can't be read"};
            std::string what = std::string("launcher's: ") + word[r.launcher] + ", older: " + word[r.old] +
                               ", marker: " + (r.marker ? "yes" : "no") + (made ? " (empty disks)" : "");
            i.Is(what.c_str(), r.uses_launcher, r.tell);
            shut(i.launcher, r.launcher, fs::perms::owner_all);
            shut(i.program, r.old, fs::perms::owner_all);
            Check("  and nothing changed", Picture(i.root) == before);
        }
    if (!root) {
        for (bool old : {false, true}) {
            Install i(old);
            fs::permissions(i.launcher, fs::perms::none);
            i.Is("the launcher's folder can't be opened", P, DataChoice::LauncherOut);
            fs::permissions(i.launcher, fs::perms::owner_read | fs::perms::owner_exec);
            Check("0.1.4 on one that can't be written", OldCopy(i.program, i.launcher, [] {}) == 0);
            i.Is("the launcher's folder can't be written and has no saves", P, DataChoice::LauncherOut);
            fs::permissions(i.launcher, fs::perms::owner_all);
            Install::Saves(i.launcher);
            fs::permissions(i.launcher, fs::perms::owner_read | fs::perms::owner_exec);
            i.Is("it can't be written but has saves", L, DataChoice::ReadOnly);
            fs::permissions(i.launcher, fs::perms::owner_all);
            fs::permissions(i.launcher / "hdd", fs::perms::owner_read | fs::perms::owner_exec);
            i.Is("only its hdd can't be written", L, DataChoice::ReadOnly);
            fs::permissions(i.launcher / "hdd", fs::perms::owner_all);
            fs::permissions(i.launcher, fs::perms::owner_all);
        }
        Install i;
        fs::permissions(i.program, fs::perms::owner_read | fs::perms::owner_exec);
        i.Is("older saves in a folder that can't be written", L, DataChoice::OnlyOld);
        fs::permissions(i.program, fs::perms::owner_all);
    }
    {
        Install i;
        fs::remove_all(i.launcher);
        fs::create_directory_symlink(i.root / "away", i.launcher);
        i.Is("the launcher's folder is a link to a drive that is away", P, DataChoice::LauncherOut);
    }
    // ---- what 0.1.4 leaves behind
    {
        Install i;
        Check("0.1.4 copies the saves", OldCopy(i.program, i.launcher, [] {}) == 1);
        bool same = true;
        for (const char* f : {"settings.toml", "hdd/E/UDATA/45530011/42A1/game00.dat", "save backups/one/game00.dat"}) {
            std::ostringstream a, b;
            a << std::ifstream(i.program / f, std::ios::binary).rdbuf();
            b << std::ifstream(i.launcher / f, std::ios::binary).rdbuf();
            same = same && a.str().size() && a.str() == b.str();
        }
        Check("  whole", same);
        i.Is("a complete copy", L, DataChoice::Nothing);
        fs::remove(i.launcher / ".copied-from-program-folder");
        i.Is("restored after a reinstall without the marker: the newer ones win", L, DataChoice::Both);
    }
    {
        Install i;
        fs::path to = i.launcher;
        const char* small = std::getenv("OLD_SAVES_SMALL_DISK");
        if (small) to = i.launcher = small;
        auto before = Picture(i.program);
        int r = OldCopy(i.program, to, [&] {
            if (small) return;
            signal(SIGXFSZ, SIG_IGN);
            rlimit l{100000, 100000};
            setrlimit(RLIMIT_FSIZE, &l);
        });
        std::printf("    (%s)\n", small ? "a disk that is really full" : "a limit on the size of a file stands in for the full disk");
        Check("full disk: 0.1.4's copy fails", r == 0);
        auto left = Picture(to);
        i.Is("full disk: the older saves stay in use", P, DataChoice::OldInUse);
        Check("full disk: nothing changed in either folder", Picture(i.program) == before && Picture(to) == left);
    }
    {
        // killed in the middle of the big file
        Install i;
        auto before = Picture(i.program);
        int r = OldCopy(i.program, i.launcher, [] {
            signal(SIGXFSZ, SIG_DFL);
            rlimit l{100000, 100000};
            setrlimit(RLIMIT_FSIZE, &l);
        });
        Check("0.1.4 killed halfway through the copy", r == -1);
        i.Is("  the older saves stay in use", P, DataChoice::OldInUse);
        Check("  and are unchanged", Picture(i.program) == before);
    }
    {
        // killed at any point: saves under their real name in the launcher's folder are always whole ones
        int cut = 0, wrong = 0, changed = 0;
        for (int us = 0; us < 3000; us += 20) {
            Install i;
            auto before = Picture(i.program);
            cut += OldCopy(i.program, i.launcher, [us] {
                signal(SIGALRM, SIG_DFL);
                ualarm(useconds_t(us + 1), 0);
            }) < 0;
            auto size = [&](const char* f) {
                std::error_code e;
                return fs::file_size(i.launcher / "hdd/E/UDATA/45530011/42A1" / f, e) + (e ? 1 : 0);
            };
            if (app::ChooseData(i.program, i.launcher).launcher) wrong += size("game00.dat") != 300000 || size("game01.dat") != 1000;
            changed += Picture(i.program) != before;
            fs::remove_all(i.root);
        }
        std::printf("    (cut off in %d of 150 tries)\n", cut);
        Check("cut off anywhere: the launcher's folder is used only with whole saves in it", !wrong && !changed);
    }
    {
        // a 0.1.4 backup put back into a new install; and an older set that came back beside it
        Install i(false);
        Install::Saves(i.launcher);
        i.Is("a 0.1.4 backup put back into a new install", L, DataChoice::Nothing);
        Install::NoSaves(i.program);
        i.Is("one start without the launcher, nothing saved", L, DataChoice::Nothing);
        Install::Saves(i.program);
        i.Is("one start without the launcher, saved there", L, DataChoice::Both);
    }
    {
        Install i;
        Check("0.1.4 copies them", OldCopy(i.program, i.launcher, [] {}) == 1);
        Put(i.launcher / ".copied-from-program-folder", "");
        i.Is("the marker is empty (no room for it): 0.1.4 played on in the older folder", L, DataChoice::Both);
    }
    {
        // stopped between two renames: hdd has its name, the profiles do not
        Install i;
        Put(i.program / "profiles/Kim/E/UDATA/45530011/42A1/game00.dat", "k");
        fs::copy(i.program / "hdd", i.launcher / "hdd", fs::copy_options::recursive);
        fs::copy(i.program / "profiles", i.launcher / "profiles.copying", fs::copy_options::recursive);
        i.Is("a set renamed only in part: the older, whole one", P, DataChoice::Both);
        i.Marker();
        i.Is("  with the marker: the launcher's", L, DataChoice::Nothing);
    }
    {
        Install i;
        Check("0.1.4 copies them", OldCopy(i.program, i.launcher, [] {}) == 1);
        Put(i.program / app::kPlayedBeside, "launcher out");
        i.Is("played beside the program while the launcher's folder was away", L, DataChoice::Both);
    }
    // ---- moved by hand, links, leftovers
    {
        Install i;
        fs::rename(i.program / "hdd", i.launcher / "hdd");
        i.Is("only hdd moved by hand, the backups left behind", L, DataChoice::Nothing);
        fs::copy(i.launcher / "hdd", i.program / "hdd.bak", fs::copy_options::recursive);
        fs::copy(i.launcher / "hdd", i.program / "hdd.copying", fs::copy_options::recursive);
        i.Is("an hdd.bak or hdd.copying is no save", L, DataChoice::Nothing);
        fs::create_directory_symlink(i.launcher / "hdd", i.program / "hdd");
        i.Is("moved, with a link left behind", L, DataChoice::Nothing);
    }
    {
        Install i;
        fs::rename(i.program / "hdd", i.root / "elsewhere");
        fs::create_directory_symlink(i.root / "elsewhere", i.program / "hdd");
        i.Is("the older disk is a link to another place", P, DataChoice::OldInUse);
        fs::rename(i.root / "elsewhere", i.root / "away");
        i.Is("a link that leads nowhere just now", P, DataChoice::OldInUse);
    }
    {
        Install i(false);
        fs::remove_all(i.launcher);
        Install::Saves(i.program);
        fs::create_directory_symlink(i.program, i.launcher);
        i.Is("both folders are one", L, DataChoice::Nothing);
    }
    // ---- other places for a disk
    for (const char* disk : {"hdd2", "hdd8", "profiles/Kim", "profiles/Kim/hdd3"}) {
        Install i(false);
        Put(i.program / disk / "E/UDATA/45530011/42A1/game00.dat", "s");
        i.Is(disk, P, DataChoice::OldInUse);
    }
    for (const char* line : {"save_folder = \"/mnt/saves\"", "  save_folder='mine' # here"}) {
        Install i(false);
        Put(i.program / "settings.toml", std::string("fps = 60\n") + line + "\n");
        i.Is("older settings that name a save folder", P, DataChoice::OldInUse);
        Put(i.launcher / "settings.toml", std::string(line) + "\n");
        i.Is("  and the launcher's too", L, DataChoice::Both);
    }
    for (const char* line : {"save_folder = \"\"", "save_folder = '' # none", "# save_folder = \"x\"", "save_folder_x = \"y\""}) {
        Install i(false);
        Put(i.program / "settings.toml", std::string(line) + "\n");
        i.Is("settings that name none", L, DataChoice::Nothing);
    }
    {
        Install i(false);
        Put(i.launcher / "hdd/E/UDATA/45530011/42A1/game00.dat", "");
        Put(i.program / "hdd/E/UDATA/45530011/42A1/game00.dat", "s");
        i.Is("an empty file is no save (a copy a power cut emptied)", P, DataChoice::OldInUse);
    }
    fs::remove_all(g_root);
    std::printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
