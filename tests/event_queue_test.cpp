// Linux: the window thread's events must reach it while the title's thread reads the controllers. A window opens by an
// event the render thread waits on without a time limit (OpenGameWindow), so one lost event stops the game for good.
// Prints how many events were lost and exits 1 for any. From the SDK's folder, with a built SDL3:
//   clang++ -std=c++20 -Iruntime -I<SDL3>/include tests/event_queue_test.cpp runtime/core/input.cpp libSDL3.a -o event_queue_test
#include <SDL3/SDL.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include "app/app.h"
#include "core/input.h"
#include "core/log.h"
#include "core/stall.h"

namespace app {
const GameInfo kGame = {};
}
namespace logx {
void Write(Level, const char*, ...) {}
}
namespace stall {
Mark::Mark(Kind, const char*, const char*, uint64_t) {}
Mark::~Mark() {}
}

int main() {
    constexpr int kEvents = 2000;
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    if (!SDL_Init(SDL_INIT_VIDEO)) return std::printf("SDL: %s\n", SDL_GetError()), 2;
    const Uint32 type = SDL_RegisterEvents(1);
    input::Init();
    std::atomic<bool> stop{false};
    // the title's thread, reading its controllers
    std::thread title([&] {
        while (!stop) {
            input::Poll(0);
            SDL_DelayNS(200000);
        }
    });
    // the render thread, sending one event at a time and giving the window thread 100 ms to take it
    std::atomic<int> taken{0}, lost{0};
    std::thread render([&] {
        for (int i = 0; i < kEvents; i++) {
            const int before = taken;
            SDL_Event e{};
            e.type = type;
            SDL_PushEvent(&e);
            const Uint64 until = SDL_GetTicks() + 100;
            while (taken == before && SDL_GetTicks() < until) SDL_DelayNS(50000);
            if (taken == before) lost++;
        }
        stop = true;
    });
    while (!stop) {
        SDL_Event e;
        if (!SDL_WaitEventTimeout(&e, 20)) continue;
        do {
            if (e.type == type) taken++;
#ifndef _WIN32
            else input::OnDeviceEvent(e);
#endif
        } while (SDL_PollEvent(&e));
    }
    render.join();
    title.join();
    std::printf("%d of %d events lost\n", lost.load(), kEvents);
    return lost ? 1 : 0;
}
