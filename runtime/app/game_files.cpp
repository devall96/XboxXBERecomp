// The game in assets: its files, or a disc image (.iso) with this executable's xbe on it. The xbe must be the one
// this executable was recompiled from; another release's would run its own data under this code.
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>

#include "core/platform.h"
#include <cstring>
#include <cwctype>
#include <fstream>
#include <string_view>

#include "app/app.h"
#include "core/log.h"
#include "image_symbols.h"
#include "kernel/crypto.h"
#include "kernel/disc.h"

extern const char kImageSha1[];  // the xbe recompiled into this executable, written by CMake

namespace app {

namespace {

namespace fs = std::filesystem;

// assets beside the exe or in any folder above it (the build output)
fs::path FindAssets() {
    std::error_code ec0;
    if (DataDir() != ExeDir() && fs::is_directory(DataDir() / "assets", ec0)) return DataDir() / "assets";
    auto dir = ExeDir();
    std::error_code ec;
    for (int i = 0; i < 6; i++) {
        if (fs::is_directory(dir / "assets", ec)) return dir / "assets";
        if (!dir.has_parent_path() || dir.parent_path() == dir) break;
        dir = dir.parent_path();
    }
    return {};
}

// the xbe this executable was recompiled from, or another release of it with its own config
bool Runs(const std::string& sha) {
    if (sha == kImageSha1) return true;
    for (auto& [xbe, release] : kGame.releases)
        if (std::string_view(xbe) == IMAGE_XBE && sha == release) return true;
    return false;
}

bool ReadHostFile(const fs::path& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return true;
}

// why FindGame last failed, and whether it may show a dialog
int g_game_error = 0;
std::wstring g_game_error_text;
bool g_quiet = false;

// why the game can't start: told the player, and kept for GameErrorText
void Tell(const std::wstring& text, int error) {
    g_game_error = error;
    g_game_error_text = text;
    if (!g_quiet) platform::Message(kGame.short_title, text, true);
}

}  // namespace

fs::path GameArg() {
    std::wstring arg = platform::ArgString(L"--game");
    if (arg.empty()) return {};
    std::error_code ec;
    fs::path p = fs::absolute(fs::path(arg), ec);
    return ec ? fs::path(arg) : p;
}

int GameError() { return g_game_error ? g_game_error : kExitNoGame; }
std::wstring GameErrorText() { return g_game_error_text; }
void QuietGameErrors() { g_quiet = true; }

std::string Sha1(const std::vector<uint8_t>& data) {
    alignas(8) uint8_t ctx[128];
    uint8_t digest[20];
    crypto::ShaInit(ctx);
    crypto::ShaUpdate(ctx, data.data(), data.size());
    crypto::ShaFinal(ctx, digest);
    std::string hex;
    for (uint8_t b : digest) {
        hex += "0123456789abcdef"[b >> 4];
        hex += "0123456789abcdef"[b & 15];
    }
    return hex;
}

bool FindGame(GameFiles& game) {
    g_game_error = 0;
    g_game_error_text.clear();
    std::vector<fs::path> isos;
    std::error_code ec;
    fs::path given = GameArg(), assets;
    bool folder = true;  // the folder's own files are a copy too; not for a disc image given by --game
    if (!given.empty()) {
        if (fs::is_directory(given, ec)) {
            assets = given;
        } else if (fs::is_regular_file(given, ec)) {
            assets = given.parent_path();
            isos.push_back(given);
            folder = false;
        } else {
            LOGE("game: --game %s does not exist", given.string().c_str());
            Tell(L"The game was not found at " + given.wstring() + L".", kExitNoGame);
            return false;
        }
    } else {
        assets = FindAssets();
    }
    if (!assets.empty() && isos.empty())
        for (auto& e : fs::directory_iterator(assets, ec)) {
            std::wstring ext = e.path().extension().wstring();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
            if (ext == L".iso" && e.is_regular_file(ec)) isos.push_back(e.path());
        }
    std::sort(isos.begin(), isos.end());

    // the first copy with this xbe wins, the extracted files before any image; another release is kept to offer
    GameFiles other;
    std::unique_ptr<kernel::Disc> other_disc;
    fs::path other_name;
    auto consider = [&](const fs::path& name, std::vector<uint8_t> xbe, std::unique_ptr<kernel::Disc> disc) {
        std::string sha = Sha1(xbe);
        bool match = Runs(sha);
        LOGR("Game: %s in %s, sha1 %s%s", IMAGE_XBE, name.string().c_str(), sha.c_str(), match ? "" : ", another release");
        if (!match) {
            // a release's xbe a known tool patched (extract-xiso's media check): run it as the release
            std::vector<uint8_t> undone = xbe;
            const char* tool = UndoXbeFixes(undone, kGame.xbe_fixes);
            if (tool && Runs(Sha1(undone))) {
                LOGR("Game: %s in %s is the release with %s, set back", IMAGE_XBE, name.string().c_str(), tool);
                xbe = std::move(undone);
                match = true;
            }
        }
        if (match) {
            game = {assets, std::move(xbe)};
            kernel::MountDisc(std::move(disc));
            return true;
        }
        if (other_name.empty()) {
            other = {assets, std::move(xbe)};
            other_disc = std::move(disc);
            other_name = name;
        }
        return false;
    };

    std::vector<uint8_t> xbe;
    if (folder && !assets.empty() && ReadHostFile(assets / IMAGE_XBE, xbe) && consider(assets, std::move(xbe), nullptr)) return true;
    for (const fs::path& iso : isos) {
        auto disc = std::make_unique<kernel::Disc>();
        std::string error;
        if (!disc->Open(iso, error)) {
            LOGW("game: %s: %s", iso.string().c_str(), error.c_str());
            continue;
        }
        if (!disc->Load(IMAGE_XBE, xbe)) {
            LOGW("game: %s has no %s", iso.string().c_str(), IMAGE_XBE);
            continue;
        }
        if (consider(iso, std::move(xbe), std::move(disc))) return true;
    }

    if (other_name.empty()) {
        Tell(kGame.missing, kExitNoGame);
        return false;
    }
    if (kGame.one_release) {
        // only the release this build was made from: name it and what was found, and stop
        std::string found = Sha1(other.xbe);
        std::wstring text = other_name.filename().wstring() + L" is a different release of the game.\n\n" +
                            (kGame.release_name ? std::wstring(kGame.release_name) + L"\n\n" : std::wstring()) +
                            L"Expected " + std::wstring(IMAGE_XBE, IMAGE_XBE + std::strlen(IMAGE_XBE)) + L" SHA-1 " +
                            std::wstring(kImageSha1, kImageSha1 + std::strlen(kImageSha1)) + L"\nFound    " +
                            std::wstring(found.begin(), found.end());
        LOGE("game: %s is another release (sha1 %s), refused", other_name.string().c_str(), found.c_str());
        Tell(text, kExitOtherRelease);
        return false;
    }
    std::wstring text = other_name.filename().wstring() +
                        L" is a different release of the game than this build was made from, and will most likely "
                        L"crash.\n\nStart it anyway?";
    if (g_quiet || !platform::AskYesNo(kGame.short_title, text)) {
        g_game_error = kExitOtherRelease;
        g_game_error_text = text;
        return false;
    }
    game = std::move(other);
    kernel::MountDisc(std::move(other_disc));
    return true;
}

}  // namespace app
