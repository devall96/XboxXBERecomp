// gpu/hud_place.h: a menu page stays in one piece in the middle, the HUD's pieces go to their edges.
//   clang++ -std=c++20 -Iruntime tests/hud_place_test.cpp
#include <cstdio>

#include "gpu/hud_place.h"

namespace {

int bad = 0;
constexpr float kW = 640, kH = 448;
using gpu::HudPlace;

void Check(const char* what, bool ok) {
    std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
    bad += !ok;
}

// the draws of a test, in shares of the screen as Whiplash's 2D programs give them
struct Screen {
    HudPlace p;
    bool sheets = true;
    unsigned edge = 100;
    void Put(float lo, float hi, float top, float bottom, bool picture = true, bool depth = false, bool frame = true) {
        p.Choose({lo, hi, top, bottom, depth, picture, frame}, kW, kH, edge, sheets);
    }
    bool Still() const { return p.placed && p.side == 0 && p.vside == 0 && p.dx == 0 && p.dy == 0; }
};

// the save list's window as the game draws it: corners, sides and rows, each a draw of its own
bool SaveListWhole(Screen& s) {
    const float x[][2] = {{0.1585f, 0.174125f}, {0.174125f, 0.649875f}, {0.649875f, 0.6655f}, {0.1625f, 0.178125f},
                          {0.178125f, 0.295875f}, {0.295875f, 0.3115f}, {0.645875f, 0.6615f}, {0.0925f, 0.108125f}};
    bool whole = true;
    for (float y = 0.1f; y < 0.9f; y += 0.1f)
        for (const auto& r : x) {
            s.Put(r[0], r[1], y, y + 0.03f);
            whole = whole && s.Still();
        }
    return whole;
}

}  // namespace

int main() {
    {
        Screen s;
        Check("without its sheet the save list comes apart (the fault)", !SaveListWhole(s));
    }
    for (unsigned edge : {0u, 50u, 100u}) {
        Screen s;
        s.edge = edge;
        s.Put(0, 1, 0, 1);
        Check("the sheet covers the full width", s.p.placed && s.p.side == 2);
        Check("the save list after it is in one piece", SaveListWhole(s));
        s.Put(0, 1, 0, 1);
        Check("the scanlines over it still cover the full width", s.p.side == 2);
        s.p.EndFrame();
        s.Put(0.05f, 0.2f, 0.05f, 0.1f);
        Check("the next frame's health box is back at its edge", s.p.side == -1 && s.p.vside == -1);
        Check("  as far out as hud_edge says", s.p.dx == std::min(32.0f * edge / 100, 0.05f * kW - 6));
    }
    {
        Screen s;
        s.Put(0.05f, 0.2f, 0.05f, 0.1f);
        s.Put(0.06f, 0.1f, 0.06f, 0.09f);
        Check("a number in the health box goes with it", s.p.side == -1 && s.p.dx == 0.05f * kW - 6);
        s.Put(0.8f, 0.95f, 0.85f, 0.95f);
        Check("a counter bottom right goes there", s.p.side == 1 && s.p.vside == 1);
        s.Put(0.4f, 0.6f, 0.45f, 0.5f);
        Check("a word in the middle stays", s.Still());
    }
    {
        Screen s;
        const float border[][4] = {{0.05f, 0.065625f, 0.05f, 0.07f}, {0.933375f, 0.949f, 0.05f, 0.07f},
                                   {0.065625f, 0.933375f, 0.05f, 0.06f}, {0.05f, 0.065625f, 0.93f, 0.95f},
                                   {0.01875f, 0.05f, 0.49f, 0.51f}, {0.95f, 0.98125f, 0.49f, 0.51f}};
        for (int frame = 0; frame < 3; frame++) {
            s.Put(0.05f, 0.2f, 0.05f, 0.1f);
            Check("a health box under the page is at its edge", s.p.side == -1 && s.p.dx > 0);
            s.Put(0, 1, 0, 1, false);  // the plain sheet that darkens the game
            bool still = true;
            for (const auto& b : border) {
                s.Put(0, 1, 0, 1, false, false, false);  // another texture is cleared in between: the border is still one
                s.Put(b[0], b[1], b[2], b[3]);
                still = still && s.Still();
            }
            s.Put(0.165f, 0.165f, 0.3f, 0.35f, false, true);  // a line between two boxes, which writes depth
            still = still && s.Still();
            if (frame) Check("the terminal's border and the page's lines are in place", still);
            s.Put(0, 1, 0, 1);
            Check("and so is the page", SaveListWhole(s));
            s.Put(0, 1, 0, 1);
            s.p.EndFrame();
        }
        s.Put(0.05f, 0.2f, 0.05f, 0.1f);
        s.p.EndFrame();
        s.Put(border[0][0], border[0][1], border[0][2], border[0][3]);
        Check("with the page closed a piece in the border's place goes to its edge", s.p.side == -1);
    }
    auto hud_after = [](const char* what, auto draw, bool sheets = true) {
        Screen s;
        s.sheets = sheets;
        draw(s);
        s.Put(0.05f, 0.2f, 0.05f, 0.1f);
        Check(what, s.p.side == -1 && s.p.vside == -1);
    };
    hud_after("a fade (one plain colour) is no menu", [](Screen& s) { s.Put(0, 1, 0, 1, false); });
    hud_after("a picture over the whole of another texture is no menu",
              [](Screen& s) { s.Put(0, 1, 0, 1, true, false, false); });
    hud_after("a sheet that writes depth is no menu", [](Screen& s) { s.Put(0, 1, 0, 1, true, true); });
    hud_after("bars over part of the height are no menu", [](Screen& s) { s.Put(0, 1, 0, 0.1f); });
    hud_after("a big thing in the world is no menu", [](Screen& s) { s.Put(-223, 1615, -400, 900); });
    hud_after("a game without menu sheets is left as it was", [](Screen& s) { s.Put(0, 1, 0, 1); }, false);
    {
        Screen s;
        s.Put(0, 1, 0, 1);
        s.Put(-36, 36, -5, 5);
        Check("the map's world positions are no piece of the page", !s.p.placed);
    }
    std::printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
