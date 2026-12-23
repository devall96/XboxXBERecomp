// A disc image read that fails is tried again on the file opened anew, the game's own for a while; one that keeps
// failing says so, and doesn't make every later read wait.
// Linux and macOS (it stands in for pread), no game files needed: it makes its own tiny image.
//   clang++ -std=c++20 -Iruntime tests/disc_read_test.cpp runtime/kernel/disc.cpp
#include <cerrno>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>
#include <vector>

#include "core/log.h"
#include "kernel/disc.h"

using Clock = std::chrono::steady_clock;
static int g_fail = 0;  // reads to fail
static Clock::time_point g_away;  // and all until then
static int g_errors = 0, g_reports = 0;

extern "C" ssize_t pread(int fd, void* out, size_t n, off_t at) {
    if (g_fail > 0) {
        g_fail--;
        errno = EIO;
        return -1;
    }
    if (Clock::now() < g_away) {
        errno = EIO;
        return -1;
    }
    if (lseek(fd, at, SEEK_SET) < 0) return -1;
    return read(fd, out, n);
}
extern "C" ssize_t pread64(int fd, void* out, size_t n, off_t at) { return pread(fd, out, n, at); }

namespace logx {
void Write(Level level, const char* format, ...) {
    if (level == Level::Error) g_errors++;
    if (level == Level::Report) g_reports++;
    va_list a;
    va_start(a, format);
    std::vprintf(format, a);
    va_end(a);
    std::puts("");
}
void Flush() {}
}  // namespace logx

int main() {
    constexpr uint32_t kSector = 2048, kRoot = 33, kFile = 34, kSize = 5000;
    std::vector<uint8_t> image((kFile + 3) * kSector, 0);
    auto put = [&](size_t at, uint32_t v, size_t n) { std::memcpy(&image[at], &v, n); };
    uint8_t* volume = &image[32 * kSector];
    std::memcpy(volume, "MICROSOFT*XBOX*MEDIA", 20);
    std::memcpy(volume + 0x7EC, "MICROSOFT*XBOX*MEDIA", 20);
    put(32 * kSector + 0x14, kRoot, 4);
    put(32 * kSector + 0x18, kSector, 4);
    std::memset(&image[kRoot * kSector], 0xFF, kSector);
    put(kRoot * kSector, 0, 4);
    put(kRoot * kSector + 4, kFile, 4);
    put(kRoot * kSector + 8, kSize, 4);
    image[kRoot * kSector + 0xC] = 0;
    image[kRoot * kSector + 0xD] = 5;
    std::memcpy(&image[kRoot * kSector + 0xE], "a.dat", 5);
    for (uint32_t i = 0; i < kSize; i++) image[kFile * kSector + i] = uint8_t(i * 7 + 1);
    auto path = std::filesystem::temp_directory_path() / ("disc_read_test_" + std::to_string(getpid()) + ".iso");
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<char*>(image.data()), std::streamsize(image.size()));

    int bad = 0;
    auto check = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
        bad += !ok;
    };
    {
        kernel::Disc disc;
        std::string why;
        check(disc.Open(path, why), "the image opens");
        const auto* e = disc.Find("A.DAT");
        check(e && e->size == kSize, "its file is found");
        std::vector<uint8_t> got(kSize);
        auto whole = [&] { return std::memcmp(got.data(), &image[kFile * kSector], kSize) == 0; };
        if (e) {
            check(disc.Read(*e, 0, got.data(), kSize) == kSize && whole() && !g_errors && !g_reports, "a read that works");
            std::fill(got.begin(), got.end(), 0);
            g_fail = 1;
            check(disc.Read(*e, 0, got.data(), kSize) == kSize && whole(), "a read that fails once still gives the data");
            check(g_errors == 0, "  and is no error in the log");
            auto ms = [](Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); };
            auto away = [](int n) { g_away = Clock::now() + std::chrono::milliseconds(n); };
            disc.patience_ms = 3000;
            std::fill(got.begin(), got.end(), 0);
            away(700);
            auto t = Clock::now();
            check(disc.Read(*e, 0, got.data(), kSize) == kSize && whole() && ms(t) >= 700 && ms(t) < 2500 && !g_errors,
                  "an image that is away for a while: the read waits and gives the data");
            std::vector<uint8_t> xbe;
            away(700);
            t = Clock::now();
            check(!disc.Load("a.dat", xbe) && ms(t) < 400, "a whole file for the setup does not wait");
            g_away = {};
            g_errors = 0;
            disc.patience_ms = 500;
            away(60000);
            t = Clock::now();
            check(disc.Read(*e, 0, got.data(), kSize) == 0 && ms(t) >= 500 && ms(t) < 2000 && g_errors == 1,
                  "one that stays away ends the wait and is in the log");
            t = Clock::now();
            check(disc.Read(*e, 0, got.data(), kSize) == 0 && ms(t) < 400, "the next read does not wait again");
            g_away = {};
            check(disc.Read(*e, 0, got.data(), kSize) == kSize && whole(), "back again it reads at once");
            away(200);
            check(disc.Read(*e, 0, got.data(), kSize) == kSize && whole(), "and a later outage is waited for as before");
            disc.patience_ms = 3000;
            std::filesystem::resize_file(path, uint64_t(kFile) * kSector + 100);
            t = Clock::now();
            check(disc.Read(*e, 0, got.data(), kSize) == 100 && ms(t) < 400, "an image cut short is no outage");
        }
    }
    std::filesystem::remove(path);
    std::puts(bad ? "FAILED" : "OK");
    return bad ? 1 : 0;
}
