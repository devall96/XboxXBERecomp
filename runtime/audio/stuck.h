#pragma once
// A device that takes no more sound without saying it failed (a driver, a wireless headset or a display's speakers
// going away) leaves the output's queue full. The mix must go on at its rate all the same: a title's streams end
// only as they are mixed, and one that waits for them (the XDK's video player) would stand still for good.
#include <chrono>
#include <cstdint>

namespace audio {

class Stuck {
public:
    using Clock = std::chrono::steady_clock;

    // each pass over the queue, with what it holds; true when a block is due that no one will hear
    bool Due(uint64_t queued, Clock::time_point now) {
        if (queued != queued_ || !started_) {
            started_ = true;
            queued_ = queued;
            next_ = now + kPatience;
            stuck_ = false;
            return false;
        }
        if (now < next_) return false;
        stuck_ = true;
        next_ += kBlock;
        if (now - next_ > kBehind) next_ = now;  // after the PC slept, no hours of sound at once
        return true;
    }
    bool Now() const { return stuck_; }

private:
    static constexpr auto kPatience = std::chrono::seconds(1);
    static constexpr auto kBlock = std::chrono::milliseconds(10);  // the outputs' kFrames
    static constexpr auto kBehind = std::chrono::milliseconds(200);

    uint64_t queued_ = 0;
    Clock::time_point next_{};
    bool started_ = false;
    bool stuck_ = false;
};

}  // namespace audio
