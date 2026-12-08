// kernel/memory.cpp on a host with 16 KB pages (Apple Silicon): the guest's 4 KB pages, both physical windows,
// contiguous memory, stacks and the system pool, 20,000 random commits and decommits against a model, and stray
// accesses faulting as on Linux. Run by the macOS CI job:
//   clang++ -std=c++20 -O2 -I sdk/runtime sdk/tools/tests/memory_test.cpp sdk/runtime/kernel/memory.cpp -o memory_test
//   ./memory_test
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
#include <sys/wait.h>
#include <unistd.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include "core/log.h"
#include "kernel/memory.h"

namespace logx {
void Write(Level, const char* fmt, ...) { va_list a; va_start(a, fmt); vfprintf(stderr, fmt, a); va_end(a); fputc('\n', stderr); }
void Flush() {}
}

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int prot(uint32_t va) {  // host protection at a guest address
    mach_vm_address_t a = (mach_vm_address_t)(mem::Base() + va); mach_vm_size_t s = 0;
    vm_region_basic_info_data_64_t info; mach_msg_type_number_t n = VM_REGION_BASIC_INFO_COUNT_64; mach_port_t obj;
    mach_vm_address_t want = a;
    if (mach_vm_region(mach_task_self(), &a, &s, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &n, &obj)) return -1;
    if (a > want) return -2;  // unmapped hole
    return info.protection;
}
static bool rw(uint32_t va) { return (prot(va) & 3) == 3; }
static uint8_t* P(uint32_t va) { return mem::Base() + va; }
// the signal a write to va ends a child process with, 0 when none
static int touch(uint32_t va) {
    pid_t p = fork();
    if (!p) {
        mem::Base()[va] = 1;
        _exit(0);
    }
    int st = 0;
    waitpid(p, &st, 0);
    return WIFSIGNALED(st) ? WTERMSIG(st) : 0;
}

int main() {
    CHECK(mem::Init());
    uint8_t* b = mem::Base();
    printf("base %p, vm_page_size %lu\n", (void*)b, (unsigned long)vm_page_size);
    CHECK((uintptr_t(b) & 0xFFFFFFFF) == 0);

    // physical memory: both windows, the same bytes
    P(0x80000000 + 0x123450)[0] = 0x5A;
    CHECK(P(0xF0000000 + 0x123450)[0] == 0x5A);
    P(0xF3FFFFFF)[0] = 0xA5;
    CHECK(P(0x83FFFFFF)[0] == 0xA5);
    CHECK(!rw(0x7FFFC000) && !rw(0x84000000) && !rw(0xEFFFC000));
    CHECK(mem::IsCommitted(0x80000000) && mem::IsCommitted(0xF3FFFFFF) && !mem::IsCommitted(0x84000000));

    // NtAllocateVirtualMemory: reserve 1 MB, commit 3 pages from an unaligned address in the middle
    uint32_t base = 0, size = 0x100000;
    CHECK(mem::AllocateVirtual(base, size, mem::kMemReserve, 4) == 0);
    CHECK(base && (base & 0xFFFF) == 0 && size == 0x100000);
    CHECK(!rw(base) && !mem::IsCommitted(base));
    uint32_t cb = base + 0x5100, cs = 0x2000;  // 0x5000..0x8000: guest pages 5,6,7 (host pages 1 of 0x4000..0x8000 and 0x8000?)
    CHECK(mem::AllocateVirtual(cb, cs, mem::kMemCommit, 4) == 0);
    CHECK(cb == base + 0x5000 && cs == 0x3000);
    CHECK(mem::IsCommitted(base + 0x5000) && mem::IsCommitted(base + 0x7000) && !mem::IsCommitted(base + 0x4000) &&
          !mem::IsCommitted(base + 0x8000));
    CHECK(rw(base + 0x4000) && rw(base + 0x7000) && !rw(base + 0x8000) && !rw(base + 0x0000));
    mem::RegionInfo ri;
    CHECK(mem::QueryVirtual(base + 0x6000, ri) && ri.base == base + 0x6000 && ri.size == 0x2000 && ri.state == mem::kMemCommit);
    CHECK(mem::QueryVirtual(base, ri) && ri.state == mem::kMemReserve && ri.size == 0x5000);

    // decommit one guest page of a host page that keeps others: zeroed, host page stays
    memset(P(base + 0x5000), 0x11, 0x3000);
    uint32_t db = base + 0x6000, ds = 0x1000;
    CHECK(mem::FreeVirtual(db, ds, mem::kMemDecommit) == 0);
    CHECK(!mem::IsCommitted(base + 0x6000) && mem::IsCommitted(base + 0x5000) && mem::IsCommitted(base + 0x7000));
    CHECK(rw(base + 0x4000));
    CHECK(P(base + 0x5000)[0xFFF] == 0x11 && P(base + 0x7000)[0] == 0x11);
    CHECK(P(base + 0x6000)[0] == 0 && P(base + 0x6000)[0xFFF] == 0);
    // recommit it: zero, neighbours unchanged
    cb = base + 0x6000, cs = 0x1000;
    CHECK(mem::AllocateVirtual(cb, cs, mem::kMemCommit, 4) == 0);
    CHECK(P(base + 0x6000)[0x800] == 0 && P(base + 0x5000)[0] == 0x11);

    // decommit the rest: host page dropped, recommit reads zero
    db = base + 0x5000, ds = 0x3000;
    CHECK(mem::FreeVirtual(db, ds, mem::kMemDecommit) == 0);
    CHECK(!rw(base + 0x4000) && !mem::IsCommitted(base + 0x5000));
    cb = base + 0x7000, cs = 0x1000;
    CHECK(mem::AllocateVirtual(cb, cs, mem::kMemCommit, 4) == 0);
    CHECK(rw(base + 0x4000) && P(base + 0x7000)[0] == 0 && P(base + 0x5000)[0] == 0);

    // release: all of it goes, and the range can be reserved again
    uint32_t rb = base, rs = 0;
    CHECK(mem::FreeVirtual(rb, rs, mem::kMemRelease) == 0 && rb == base && rs == 0x100000);
    CHECK(!rw(base + 0x4000) && !mem::IsCommitted(base + 0x7000));
    uint32_t again = base, asz = 0x10000;
    CHECK(mem::AllocateVirtual(again, asz, mem::kMemReserve | mem::kMemCommit, 4) == 0 && again == base);
    CHECK(P(base + 0x7000)[0] == 0 && P(base)[0] == 0);
    P(base + 0xFFFF)[0] = 1;
    rb = base, rs = 0;
    CHECK(mem::FreeVirtual(rb, rs, mem::kMemRelease) == 0);

    // MmAllocateContiguousMemory: physical, zeroed, never decommitted
    uint32_t c = mem::AllocContiguous(0x3000, 0, 0xFFFFFFFF, 0x1000);
    CHECK(c >= 0x80000000 && c < 0x84000000 && mem::IsCommitted(c) && P(c)[0x2FFF] == 0);
    memset(P(c), 0x77, 0x3000);
    CHECK(P(c - 0x80000000 + 0xF0000000)[0x1234] == 0x77);
    mem::FreeContiguous(c);
    CHECK(rw(c) && mem::IsCommitted(c));
    uint32_t c2 = mem::AllocContiguous(0x3000, 0, 0xFFFFFFFF, 0x1000);
    CHECK(c2 == c && P(c2)[0] == 0);  // zeroed again on allocation

    // stacks: guard below stays without access, the top page is writable
    uint32_t top = mem::AllocStack(0x4000);
    CHECK(top && rw(top - 4) && mem::IsCommitted(top - 0x4000) && !mem::IsCommitted(top - 0x10000 - 1) && !rw(top - 0x10000 - 4));
    P(top - 4)[0] = 9;
    mem::FreeStack(top);
    CHECK(!rw(top - 4));

    // system pool: small allocations share host pages
    uint32_t s1 = mem::AllocSystem(24), s2 = mem::AllocSystem(5000);
    CHECK(s1 && s2 && P(s1)[0] == 0 && P(s2)[4999] == 0 && rw(s1) && rw(s2));

    // random model: commit / decommit 4 KB runs in a 1 MB area, check contents, map and host access
    uint32_t mb = 0, ms = 0x100000;
    CHECK(mem::AllocateVirtual(mb, ms, mem::kMemReserve, 4) == 0);
    std::vector<int> model(256, -1);  // -1 decommitted, else fill byte
    std::mt19937 rng(482);
    int ops = 0;
    for (int i = 0; i < 20000; i++) {
        uint32_t p = rng() % 256, n = 1 + rng() % 9;
        if (p + n > 256) n = 256 - p;
        uint32_t a = mb + p * 0x1000, sz = n * 0x1000 - (rng() % 2 ? 0x10 : 0), x = a + (rng() % 2 ? 0x20 : 0);
        if (x != a) sz = n * 0x1000 - 0x20;  // stays inside the n pages
        if (rng() % 2) {
            CHECK(mem::AllocateVirtual(x, sz, mem::kMemCommit, 4) == 0);
            for (uint32_t k = p; k < p + n; k++) if (model[k] < 0) model[k] = 0;
        } else {
            CHECK(mem::FreeVirtual(x, sz, mem::kMemDecommit) == 0);
            for (uint32_t k = p; k < p + n; k++) model[k] = -1;
        }
        // write a new fill into a random committed page
        uint32_t w = rng() % 256;
        if (model[w] >= 0) { model[w] = 1 + rng() % 250; memset(P(mb + w * 0x1000), model[w], 0x1000); }
        ops++;
        if (i % 500 == 0 || i == 19999)
            for (uint32_t k = 0; k < 256; k++) {
                uint32_t va = mb + k * 0x1000;
                bool com = model[k] >= 0;
                if (mem::IsCommitted(va) != com) { CHECK(mem::IsCommitted(va) == com); fprintf(stderr, " page %u op %d\n", k, i); }
                if (com) {
                    if (!rw(va)) { CHECK(rw(va)); continue; }
                    uint8_t* q = P(va);
                    if (q[0] != model[k] || q[0xFFF] != model[k]) { CHECK(q[0] == model[k]); fprintf(stderr, " page %u op %d got %u want %d\n", k, i, q[0], model[k]); }
                }
                // a host page none of whose guest pages is committed has no access
                uint32_t h = k & ~3u;
                bool any = model[h] >= 0 || model[h + 1] >= 0 || model[h + 2] >= 0 || model[h + 3] >= 0;
                if (!any && rw(va)) { CHECK(!"host page without committed guest pages is accessible"); fprintf(stderr, " page %u op %d\n", k, i); }
            }
    }
    printf("random ops: %d\n", ops);

    // stray writes: a committed page takes them, a host page with no committed guest page faults (SIGBUS on macOS)
    uint32_t fb = 0, fs = 0x10000;
    CHECK(mem::AllocateVirtual(fb, fs, mem::kMemReserve, 4) == 0);
    uint32_t fc = fb + 0x4000, fcs = 0x1000;
    CHECK(mem::AllocateVirtual(fc, fcs, mem::kMemCommit, 4) == 0);
    CHECK(touch(fb + 0x4000) == 0);
    CHECK(touch(fb + 0x8000) != 0);
    uint32_t fd = fb + 0x4000, fds = 0x1000;
    CHECK(mem::FreeVirtual(fd, fds, mem::kMemDecommit) == 0);
    CHECK(touch(fb + 0x4000) != 0);
    auto st = mem::Query();
    printf("stats: total %u avail %u virt %u contig %u sys %u\n", st.total_pages, st.available_pages, st.virtual_committed,
           st.contiguous_used, st.system_used);
    printf(fails ? "FAILED: %d\n" : "ALL PASSED\n", fails);
    return fails != 0;
}
