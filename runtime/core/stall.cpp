#include "core/stall.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>

#include "core/log.h"
#include "kernel/kernel.h"

namespace stall {

struct Slot {
    std::atomic<bool> used{false};
    std::atomic<const char*> thread{nullptr};
    std::atomic<const char*> what{nullptr};
    std::atomic<int64_t> since{0};
    std::mutex lock;  // name and bytes: only marks with a name take it
    char name[96] = {};
    uint64_t bytes = 0;
    // time and count per kind since the last frame; the owner writes, so plain adds on relaxed atomics
    std::atomic<int64_t> spent[size_t(Kind::Count)] = {};
    std::atomic<uint32_t> times[size_t(Kind::Count)] = {};
    std::atomic<int64_t> longest[size_t(Kind::Count)] = {};
};

namespace {

using namespace std::chrono_literals;

constexpr int64_t kSecond = 1000000000;
constexpr int64_t kPause = 1 * kSecond;                       // a pause this long gets a line once it ends
constexpr int64_t kReports[] = {5 * kSecond, 30 * kSecond};  // no frame for this long: what every thread is doing
constexpr int kMaxPauses = 50, kMaxReports = 10;
constexpr const char* kKinds[] = {"files",         "controllers", "waiting for the renderer", "waiting for the GPU",
                                  "new pipelines", "console waits", "the window"};
static_assert(std::size(kKinds) == size_t(Kind::Count));

Slot g_slots[64];
std::atomic<int64_t> g_frame{0};  // when the last frame came
std::atomic<uint64_t> g_frames{0};

int64_t Now() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct Owner {
    Slot* slot = nullptr;
    Owner() {
        for (Slot& s : g_slots)
            if (!s.used.exchange(true)) {
                slot = &s;
                break;
            }
    }
    ~Owner() {
        if (!slot) return;
        slot->what = nullptr;
        slot->thread = nullptr;
        slot->used = false;
    }
};

Slot* Mine() {
    static thread_local Owner owner;
    return owner.slot;  // null past 64 threads: those go unreported
}

void Report(int64_t still) {
    LOGR("stall: no new frame for %.1f s (frame %llu). What each thread is doing:", still / 1e9,
         (unsigned long long)g_frames.load());
    int64_t now = Now();
    for (Slot& s : g_slots) {
        if (!s.used) continue;
        const char* thread = s.thread.load();
        const char* what = s.what.load();
        if (!what) {
            if (thread) LOGR("stall:   %s: running, in no marked step", thread);
            continue;
        }
        char name[sizeof(s.name)];
        uint64_t bytes;
        {
            std::lock_guard lock(s.lock);
            std::snprintf(name, sizeof(name), "%s", s.name);
            bytes = s.bytes;
        }
        char where[160] = "";
        if (name[0]) std::snprintf(where, sizeof(where), " %s, %llu bytes,", name, (unsigned long long)bytes);
        LOGR("stall:   %s: %s%s for %.1f s", thread ? thread : "another thread", what, where, (now - s.since.load()) / 1e9);
    }
    logx::Flush();
    // the title's own place in its code, after the lines above are safely written
    for (auto& t : kernel::Threads())
        if (t->ctx) {
            LOGR("stall:   console thread %X", t->id);
            kernel::LogGuestStack(*t->ctx, 48);
        }
    logx::Flush();
}

void Watch() {
    uint64_t frame = 0;
    size_t next = 0;
    int reports = 0;
    int64_t tick = Now();
    for (;;) {
        std::this_thread::sleep_for(500ms);
        int64_t now = Now();
        // the PC slept, or this process was stopped: no stall of the game's
        bool away = now - tick > 3 * kSecond;
        tick = now;
        if (uint64_t f = g_frames.load(); f != frame || away) {
            frame = f;
            next = 0;
            if (away) g_frame = now;
            continue;
        }
        int64_t still = now - g_frame.load();
        if (next < std::size(kReports) && still >= kReports[next] && reports < kMaxReports) {
            next++;
            reports++;
            Report(still);
        }
    }
}

}  // namespace

Mark::Mark(Kind kind, const char* what, const char* name, uint64_t bytes)
    : slot_(Mine()), what_(nullptr), since_(0), start_(0), kind_(kind), named_(name != nullptr) {
    if (!slot_) return;
    what_ = slot_->what.load(std::memory_order_relaxed);
    since_ = slot_->since.load(std::memory_order_relaxed);
    start_ = Now();
    if (named_) {
        std::lock_guard lock(slot_->lock);
        std::snprintf(slot_->name, sizeof(slot_->name), "%s", name);
        slot_->bytes = bytes;
    }
    slot_->since.store(start_, std::memory_order_relaxed);
    slot_->what.store(what, std::memory_order_release);
}

Mark::~Mark() {
    if (!slot_) return;
    int64_t ns = Now() - start_;
    size_t k = size_t(kind_);
    constexpr auto r = std::memory_order_relaxed;
    slot_->spent[k].store(slot_->spent[k].load(r) + ns, r);
    slot_->times[k].store(slot_->times[k].load(r) + 1, r);
    if (ns > slot_->longest[k].load(r)) slot_->longest[k].store(ns, r);
    if (named_) {
        std::lock_guard lock(slot_->lock);
        slot_->name[0] = 0;
    }
    slot_->since.store(since_, r);
    slot_->what.store(what_, std::memory_order_release);
}

void Name(const char* thread) {
    if (Slot* s = Mine()) s->thread = thread;
}

void Frame() {
    Slot* s = Mine();
    int64_t now = Now(), last = g_frame.exchange(now);
    static int pauses = 0;
    if (!g_frames++) {
        Name("game");
        std::thread(Watch).detach();
    } else if (now - last >= kPause && pauses < kMaxPauses) {
        pauses++;
        std::string split;
        for (size_t k = 0; s && k < size_t(Kind::Count); k++) {
            if (!s->times[k]) continue;
            char part[128];
            std::snprintf(part, sizeof(part), "%s%s %.2f s (%u, longest %.2f s)", split.empty() ? "" : ", ", kKinds[k],
                          s->spent[k] / 1e9, s->times[k].load(), s->longest[k] / 1e9);
            split += part;
        }
        LOGR("stall: the picture stood still for %.2f s, now going on. The game's thread: %s", (now - last) / 1e9,
             split.empty() ? "its own work only" : split.c_str());
        logx::Flush();
    }
    if (!s) return;
    for (size_t k = 0; k < size_t(Kind::Count); k++) {
        s->spent[k].store(0, std::memory_order_relaxed);
        s->times[k].store(0, std::memory_order_relaxed);
        s->longest[k].store(0, std::memory_order_relaxed);
    }
}

}  // namespace stall
