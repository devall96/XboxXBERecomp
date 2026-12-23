// app/window_fit.h: a windowed game's window has the pixels that were set, on every mix of screens.
//   clang++ -std=c++20 -Iruntime tests/window_fit_test.cpp
#include <cstdio>

#include "app/window_fit.h"

int main() {
    int bad = 0;
    auto check = [&](const char* what, app::WindowFit::Size s, int w, int h) {
        bool ok = s.width == w && s.height == h;
        std::printf("%s: %s (%dx%d)\n", ok ? "ok" : "FAILED", what, s.width, s.height);
        bad += !ok;
    };
    auto quiet = [&](const char* what, bool asked) {
        std::printf("%s: %s\n", asked ? "FAILED" : "ok", what);
        bad += asked;
    };
    using Fit = app::WindowFit;
    Fit::Size s{};
    {
        Fit f;
        check("every screen at 100%", f.Start(1280, 720, 1.0f, false), 1280, 720);
        quiet("  and the focus changes nothing", f.Changed(1.0f, true, s));
    }
    {
        Fit f;
        check("one screen at 200%", f.Start(1280, 720, 2.0f, false), 640, 360);
        quiet("  and the focus changes nothing", f.Changed(2.0f, true, s));
    }
    {
        Fit f;
        check("100% and 265%, before the window is on a screen", f.Start(1280, 720, 2.65f, false), 483, 272);
        bool asked = f.Changed(1.0f, false, s);
        check("  on the 100% one", asked ? s : Fit::Size{0, 0}, 1280, 720);
        quiet("  and once is enough", f.Changed(1.0f, true, s));
        quiet("  moved to the 265% one later: the desktop's business", f.Changed(2.65f, false, s));
    }
    {
        Fit f;
        f.Start(1280, 720, 2.65f, false);
        quiet("on the 265% one: whole units are no other scale", f.Changed(1280.0f / 483.0f, true, s));
        quiet("  moved to the 100% one later: the desktop's business", f.Changed(1.0f, false, s));
    }
    {
        Fit f;
        f.Start(1280, 720, 2.65f, false);
        bool asked = f.Changed(1.0f, true, s);
        check("the scale comes only with the focus", asked ? s : Fit::Size{0, 0}, 1280, 720);
    }
    {
        Fit f;
        f.Start(1280, 720, 2.65f, false);
        f.Stop();
        quiet("full screen in between", f.Changed(1.0f, false, s));
        check("another size set in the menu, on the 100% screen", f.Start(1920, 1080, 1.0f, true), 1920, 1080);
        quiet("  moved to the 265% one after that", f.Changed(2.65f, false, s));
    }
    {
        Fit f;
        check("no density known", f.Start(1280, 720, 0.0f, false), 1280, 720);
        quiet("  still none", f.Changed(0.0f, false, s));
    }
    std::printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
