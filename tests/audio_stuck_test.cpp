// audio/stuck.h: a device that takes no sound leaves the mix running at its rate, one that works is left alone.
//   clang++ -std=c++20 -Iruntime tests/audio_stuck_test.cpp
#include <cstdio>

#include "audio/stuck.h"

using namespace std::chrono_literals;

int main() {
    audio::Stuck::Clock::time_point t{};
    int bad = 0;
    auto check = [&](bool ok, const char* what, int n) {
        std::printf("%s: %s (%d)\n", ok ? "ok" : "FAILED", what, n);
        bad += !ok;
    };
    audio::Stuck s;
    auto run = [&](std::chrono::milliseconds time, bool plays) {
        static uint64_t played = 0;
        int due = 0;
        for (auto end = t + time; t < end; t += 2ms) {
            if (plays) played++;
            due += s.Due(played, t);
        }
        return due;
    };
    int n = run(5s, true);
    check(n == 0 && !s.Now(), "a working device: no block unheard", n);
    n = run(11s, false);
    check(n >= 990 && n <= 1010 && s.Now(), "stuck for 11 s: 10 s of blocks", n);
    t += 1h;
    n = run(1s, false);
    check(n >= 90 && n <= 125, "after an hour asleep: no burst", n);
    n = run(1s, true);
    check(n == 0 && !s.Now(), "it works again", n);
    std::puts(bad ? "FAILED" : "OK");
    return bad ? 1 : 0;
}
