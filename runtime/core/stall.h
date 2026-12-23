// Reports a picture that stands still. Code that can block says what it is about to do (Mark); when no frame has come
// for a while, a watcher thread writes each marked thread's step to the log, and the first frame after a pause writes
// where the time went. Nothing here changes what the marked code does.
#pragma once
#include <cstdint>

namespace stall {

enum class Kind : uint8_t { File, Pads, Renderer, Gpu, Pipeline, Wait, Window, Count };

// what the calling thread does until the end of the scope. what must be a literal; name (a console path, never a host
// one) is copied and may be null
class Mark {
public:
    Mark(Kind kind, const char* what, const char* name = nullptr, uint64_t bytes = 0);
    ~Mark();
    Mark(const Mark&) = delete;
    Mark& operator=(const Mark&) = delete;

private:
    struct Slot* slot_;
    const char* what_;  // the step around this one, back at the end of the scope
    int64_t since_;
    int64_t start_;
    Kind kind_;
    bool named_;
};

void Name(const char* thread);  // the calling thread in the report, a literal
void Frame();                   // the title's thread, after each frame it hands over; the first starts the watcher

}  // namespace stall
