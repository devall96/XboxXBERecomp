// The size of a windowed game's window, in the units of the desktop.
//
// The resolution setting is in pixels. A desktop counts in its own units: points on a scaled Wayland desktop or a Mac,
// pixels on X11, whatever the desktop's scale there. density is how many pixels a unit has (SDL_GetWindowPixelDensity).
//
// A new Wayland window has the largest scale of all screens until the desktop has put it on one, so a size worked out
// before that is worked out again when the window's own scale is known. That is over once the window has the focus: a
// window moved to another screen later keeps its size there, as the desktop does it.
#pragma once

#include <cmath>
#include <cstdint>

namespace app {

class WindowFit {
public:
    struct Size {
        int width;
        int height;
    };

    // the size to ask for now; focused: the window is on its screen already, so this is final
    Size Start(uint32_t width, uint32_t height, float density, bool focused) {
        width_ = width;
        height_ = height;
        waiting_ = !focused;
        return For(density);
    }

    // the window takes the whole screen: nothing to work out
    void Stop() { waiting_ = false; }

    // the window's scale may have changed, or it got the focus: true with the size to ask for if it needs another
    bool Changed(float density, bool focused, Size& size) {
        if (!waiting_) return false;
        if (focused) waiting_ = false;
        // a size in whole units makes the density a little off; that is no other scale
        if (!(density > 0) || std::abs(density - density_) <= 0.01f * density) return false;
        size = For(density);
        return true;
    }

private:
    Size For(float density) {
        density_ = density > 0 ? density : 1.0f;
        return {int(width_ / density_ + 0.5f), int(height_ / density_ + 0.5f)};
    }

    uint32_t width_ = 0;
    uint32_t height_ = 0;
    float density_ = 1;
    bool waiting_ = false;
};

}  // namespace app
