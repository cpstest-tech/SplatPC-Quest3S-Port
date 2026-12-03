// Page-protection write tracking (runtime/guest_write_tracker.h) and the
// renderer's write generations on top of it (os/gx2/gx2_write_watch.h).
#include "os/gx2/gx2_write_watch.h"
#include "runtime/guest_write_tracker.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>
#if !defined(_WIN32)
#include <cerrno>
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {
int failures = 0;

void check(bool condition, const char* name) {
    if (condition) return;
    std::printf("FAIL: %s\n", name);
    ++failures;
}

constexpr uint64_t kPage = 4096;

#if !defined(_WIN32)
std::vector<uint32_t> collect(uint8_t* mem, uint64_t first, uint64_t last, bool* tracked = nullptr) {
    std::vector<uint32_t> written;
    const bool ok = rbrew_write_tracker_collect(mem, first, last, written);
    if (tracked) *tracked = ok;
    return written;
}

void tracker_basics(uint8_t* mem) {
    bool tracked = false;
    auto written = collect(mem, 10, 13, &tracked);
    check(tracked && written.size() == 4, "never collected pages count as written");
    check(collect(mem, 10, 13).empty(), "a second collection without writes is clean");

    mem[11 * kPage + 7] = 0x5A; // faults once, page becomes writable
    mem[11 * kPage + 8] = 0xA5; // no second fault
    check(mem[11 * kPage + 7] == 0x5A && mem[11 * kPage + 8] == 0xA5, "the write lands after the fault");
    check(rbrew_write_tracker_pending(mem, 10, 13), "the write is pending");
    written = collect(mem, 10, 13);
    check(written.size() == 1 && written[0] == 11, "only the written page is reported");
    check(!rbrew_write_tracker_pending(mem, 10, 13), "collection clears pending");

    // Reads never fault into the tracker.
    volatile uint8_t sum = 0;
    for (uint64_t page = 10; page <= 13; ++page) sum = uint8_t(sum + mem[page * kPage]);
    (void)sum;
    check(collect(mem, 10, 13).empty(), "reads are not writes");

    // A system call cannot fault on our behalf: the kernel-write hook opens
    // the pages first and they count as written.
    rbrew_guest_kernel_write(mem, uint32_t(12 * kPage + 100), 2 * kPage);
    int fds[2];
    check(pipe(fds) == 0, "pipe");
    const char text[] = "kernel write";
    check(write(fds[1], text, sizeof(text)) == ssize_t(sizeof(text)), "pipe write");
    check(read(fds[0], mem + 12 * kPage + 100, sizeof(text)) == ssize_t(sizeof(text)), "read() into a tracked page");
    close(fds[0]);
    close(fds[1]);
    check(std::memcmp(mem + 12 * kPage + 100, text, sizeof(text)) == 0, "kernel bytes landed");
    written = collect(mem, 10, 14);
    check(written.size() == 3 && written[0] == 12 && written[1] == 13 && written[2] == 14,
          "kernel-written pages and the new page are reported");
}

void tracker_hot_pages(uint8_t* mem) {
    collect(mem, 40, 41);
    bool tracked = true;
    for (int round = 0; round < 300; ++round) { // RBREW_WRITE_TRACK_HOT=250 below
        mem[40 * kPage] = uint8_t(round);
        collect(mem, 40, 41, &tracked);
    }
    check(!tracked, "a page written at every collection becomes untracked");
    mem[40 * kPage] = 1; // writable without a fault
    collect(mem, 41, 41, &tracked);
    check(tracked, "its neighbour stays tracked");
}

void tracker_threads(uint8_t* mem) {
    // Writers race with collections; every write must be reported by the
    // collection that follows it.
    constexpr uint64_t kFirst = 100, kCount = 64;
    collect(mem, kFirst, kFirst + kCount - 1);
    std::atomic<bool> stop{false};
    std::atomic<uint32_t> round{0};
    std::vector<std::thread> writers;
    for (unsigned t = 0; t < 4; ++t)
        writers.emplace_back([&, t] {
            uint32_t x = t * 2654435761u + 1;
            while (!stop.load(std::memory_order_relaxed)) {
                x = x * 1664525u + 1013904223u;
                const uint64_t page = kFirst + (x >> 8) % kCount;
                mem[page * kPage + (x & 4095)] = uint8_t(x >> 24);
            }
        });
    for (int i = 0; i < 200; ++i) { // fewer rounds than the hot threshold
        collect(mem, kFirst, kFirst + kCount - 1);
        round.fetch_add(1);
    }
    stop = true;
    for (auto& w : writers) w.join();
    // After the writers stopped: a write now must still fault and be seen.
    collect(mem, kFirst, kFirst + kCount - 1);
    bool tracked = false;
    auto written = collect(mem, kFirst, kFirst + kCount - 1, &tracked);
    if (tracked) {
        mem[(kFirst + 3) * kPage] = 9;
        written = collect(mem, kFirst, kFirst + kCount - 1);
        check(written.size() == 1 && written[0] == kFirst + 3, "a write after the race is reported");
    }
    check(rbrew_write_tracker_stats().faults > 0, "faults were handled");
}

void tracker_run_budget(uint8_t* mem) {
    // Isolated protected pages each cost kernel mappings: past the budget,
    // new isolated pages stay untracked instead of exhausting the process.
    constexpr uint64_t kBase = 20000;
    bool tracked = true;
    uint64_t refused = 0;
    for (uint64_t i = 0; i < 9000; ++i) {
        collect(mem, kBase + i * 2, kBase + i * 2, &tracked);
        if (!tracked) ++refused;
    }
    check(refused > 0 && refused < 9000, "isolated pages beyond the run budget are refused");
    // Extending an existing run costs nothing and stays tracked.
    collect(mem, kBase + 1, kBase + 1, &tracked);
    check(tracked, "a page joining existing runs is tracked");
    mem[(kBase + 2) * kPage] = 1; // still faults and is handled
    auto written = collect(mem, kBase + 2, kBase + 2, &tracked);
    check(written.size() == 1, "pages inside the budget keep working");
}

void generations(uint8_t* mem) {
    const uint32_t addr = uint32_t(200 * kPage), size = uint32_t(8 * kPage);
    const uint64_t first = gx2_write_generation(mem, addr, size);
    check(first != kGx2WriteUntracked, "large ranges are tracked");
    check(gx2_write_generation(mem, addr, size) == first, "unchanged range keeps its generation");
    mem[addr + 5 * kPage + 1] = 3;
    const uint64_t second = gx2_write_generation(mem, addr, size);
    check(second != kGx2WriteUntracked && second > first, "a guest write raises the generation");
    check(gx2_write_generation(mem, addr, 256) == kGx2WriteUntracked, "small ranges stay untracked");

    Gx2WriteRange ranges[2] = {{addr, size, 0}, {uint32_t(300 * kPage), uint32_t(4 * kPage), 0}};
    gx2_write_generations(mem, ranges, 2);
    check(ranges[0].generation == second, "batched query agrees");
    check(ranges[1].generation != kGx2WriteUntracked, "batched new range tracked");

    // Inside a render batch a collected page is answered from history; a
    // write made by the render thread itself still reaches the next batch.
    gx2_write_watch_begin_batch();
    const uint64_t in_batch = gx2_write_generation(mem, addr, size);
    gx2_write_watch_end_batch();
    mem[addr + 2] = 4;
    gx2_write_watch_begin_batch();
    const uint64_t next_batch = gx2_write_generation(mem, addr, size);
    gx2_write_watch_end_batch();
    check(next_batch > in_batch, "a write between batches is seen");
}
#endif
} // namespace

int main() {
#if defined(_WIN32)
    std::printf("write tracker: Windows uses write watch, nothing to test\n");
    return 0;
#else
    const uint64_t size = uint64_t(1) << 30; // 1 GiB of address space, lazily backed
    void* p = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) {
        std::printf("FAIL: mmap\n");
        return 1;
    }
    auto* mem = static_cast<uint8_t*>(p);
    setenv("RBREW_WRITE_TRACK_HOT", "250", 1);
    check(!rbrew_write_tracker_active(mem), "inactive before install");
    check(gx2_write_generation(mem, 0, uint32_t(64 * kPage)) == kGx2WriteUntracked, "unregistered arena untracked");
    if (!rbrew_write_tracker_install(mem, size)) {
        std::printf("FAIL: install\n");
        return 1;
    }
    check(rbrew_write_tracker_active(mem), "active after install");
    tracker_basics(mem);
    tracker_hot_pages(mem);
    tracker_threads(mem);
    generations(mem);
    tracker_run_budget(mem); // last: fills the run budget
    rbrew_write_tracker_uninstall();
    mem[11 * kPage] = 1; // writable again without a handler
    munmap(p, size);
    const auto stats = rbrew_write_tracker_stats();
    std::printf("write tracker: %d failures, faults=%llu runs=%llu hot=%llu\n", failures,
                (unsigned long long)stats.faults, (unsigned long long)stats.protected_runs,
                (unsigned long long)stats.hot_pages);
    return failures ? 1 : 0;
#endif
}
