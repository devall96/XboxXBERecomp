// A signal belongs to the thread that waited for it first, as on the console: one that comes straight back for the
// same event, or a reset right after the set, does not take it away. No game files needed.
//   clang++ -std=c++20 -Iruntime -Iruntime/core tests/wait_order_test.cpp runtime/kernel/objects.cpp -lpthread
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include "core/log.h"
#include "core/stall.h"
#include "kernel/kernel.h"

// what objects.cpp needs of the runtime, for threads that are no console threads
namespace logx {
void Write(Level, const char*, ...) {}
}  // namespace logx
namespace stall {
Mark::Mark(Kind kind, const char*, const char*, uint64_t)
    : slot_(nullptr), what_(nullptr), since_(0), start_(0), kind_(kind), named_(false) {}
Mark::~Mark() {}
}  // namespace stall
namespace kernel {
uint8_t* g_base = nullptr;
Thread* Current() { return nullptr; }
ThreadRef CurrentRef() { return nullptr; }
void SuspendPoint() {}
bool RunApcs(Thread&) { return false; }
void QueueApc(Thread&, uint32_t, uint32_t, uint32_t, uint32_t) {}
void LogGuestStack(X86Context&, int) {}
uint32_t CallGuest(X86Context&, uint32_t, const uint32_t*, size_t) { return 0; }
void StartHostThread(const char*, std::function<void(X86Context&)>) {}
}  // namespace kernel

using namespace kernel;
using namespace std::chrono_literals;

namespace {

constexpr int kRounds = 300;
constexpr int64_t kLimit = -10000 * 40;  // 40 ms, in the kernel's relative 100 ns

ObjectRef Event(bool manual) {
    auto e = std::make_shared<Object>(ObjType::Event);
    e->notification = manual;
    return e;
}

void UntilWaiting(Object& o) {
    for (;;) {
        {
            std::lock_guard lock(DispatchLock());
            if (!o.waiters.empty()) return;
        }
        std::this_thread::yield();
    }
}

// a thread blocks on the event; after the set this thread at once does `after`. How often the blocked one got nothing
template <class After>
int Missed(bool manual, After after) {
    int missed = 0;
    for (int i = 0; i < kRounds; i++) {
        ObjectRef e = Event(manual);
        uint32_t got = 0;
        std::thread waiter([&] { got = Wait({e}, false, kLimit, false); });
        UntilWaiting(*e);
        SetEvent(*e);
        after(e);
        waiter.join();
        if (got != 0) missed++;
    }
    return missed;
}

}  // namespace

int main() {
    int taken = Missed(false, [](const ObjectRef& e) { Wait({e}, false, 0, false); });
    std::printf("the setter comes straight back for the event: the waiter lost it %d of %d times\n", taken, kRounds);
    int reset = Missed(true, [](const ObjectRef& e) { ResetEvent(*e); });
    std::printf("the event is reset right after the set:       the waiter lost it %d of %d times\n", reset, kRounds);
    std::printf(taken || reset ? "FAILED\n" : "OK\n");
    std::fflush(stdout);
    std::_Exit(taken || reset ? 1 : 0);
}
