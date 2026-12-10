// Page-protection write tracking (runtime/guest_write_tracker.h) and the
// renderer's write generations on top of it (os/gx2/gx2_write_watch.h).
#include "os/gx2/gx2_addrs.h"
#include "os/gx2/gx2_display_list.h"
#include "os/gx2/gx2_render.h"
#include "os/gx2/gx2_write_watch.h"
#include "runtime/guest_write_tracker.h"
#include "runtime/rebrewu_runtime.h"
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

void gx2_dl_test_configure_sweeps(bool automatic, uint64_t scan_size);
void gx2_dl_test_sweep_pacing(uint64_t piece_bytes, bool pause_scan, bool background, size_t free_slice);
void gx2_dl_test_sweep_now();
bool gx2_dl_test_recording_alive(uint32_t id);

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

void display_list_sweep_over_64mib() {
    constexpr uint64_t kArenaSize = uint64_t(128) << 20;
    void* p = mmap(nullptr, kArenaSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    check(p != MAP_FAILED, "128 MiB mmap for display-list sweep test");
    if (p == MAP_FAILED) return;
    auto* arena = static_cast<uint8_t*>(p);

    // Unaligned / empty queries fail safely without touching the bitmap.
    std::vector<uint64_t> pages;
    check(!gx2_write_watch_written_pages(arena + 1, kPage, pages), "unaligned written-pages query rejected");
    check(!gx2_write_watch_written_pages(arena, 0, pages), "zero-size written-pages query rejected");

    std::vector<HostFunc> table((ADDR_GX2PatchDisplayList >> 2) + 1);
    CPUState cpu{};
    cpu.mem = arena;
    cpu.guest_memory_size = uint32_t(kArenaSize);
    cpu.dispatch_table = table.data();
    cpu.dispatch_size = uint32_t(table.size());
    gx2_display_list_register(&cpu);
    auto call = [&](uint32_t fn, uint32_t a, uint32_t b = 0, uint32_t c = 0) {
        cpu.r[3] = a;
        cpu.r[4] = b;
        cpu.r[5] = c;
        table[fn >> 2](&cpu);
        return cpu.r[3];
    };

    gx2_dl_test_configure_sweeps(false, kArenaSize);
    gx2_dl_test_sweep_pacing(uint64_t(16) << 20, false, false, 0);

    // Place buffers above 64 MiB so the old 64 MiB fallback could never reach them.
    constexpr uint32_t buf_keep = 0x05000000u; // 80 MiB
    constexpr uint32_t buf_copy = 0x06000000u; // 96 MiB
    constexpr uint32_t buf_drop = 0x07000000u; // 112 MiB
    constexpr uint32_t untouched_page = 1000;

    call(ADDR_GX2BeginDisplayListEx, buf_keep, 4096, 0);
    gx2_dl_record_uniform_words(false, 4, {0x12345678u});
    const uint32_t bytes_keep = call(ADDR_GX2EndDisplayList, buf_keep);
    const uint32_t id_keep = rbrew_read32(arena, buf_keep + 8);
    std::memcpy(arena + buf_copy, arena + buf_keep, 12);
    std::memset(arena + buf_keep, 0, 12);

    call(ADDR_GX2BeginDisplayListEx, buf_drop, 4096, 0);
    gx2_dl_record_uniform_words(false, 5, {0x87654321u});
    (void)call(ADDR_GX2EndDisplayList, buf_drop);
    const uint32_t id_drop = rbrew_read32(arena, buf_drop + 8);
    std::memset(arena + buf_drop, 0, 12);

    check(gx2_write_watch_written_pages(arena, kArenaSize, pages), "pagemap written-pages query succeeded over 64 MiB");
    const uint64_t copy_page = buf_copy / kPage;
    check(((pages[copy_page / 64] >> (copy_page % 64)) & 1ull) != 0, "copied-tag page marked present");
    check(((pages[untouched_page / 64] >> (untouched_page % 64)) & 1ull) == 0, "untouched page stays unmarked");

    const uint64_t inconclusive_before = gx2_dl_maintenance_counts()[7];
    gx2_dl_test_sweep_now();
    check(gx2_dl_maintenance_counts()[7] == inconclusive_before, "sweep over 64 MiB concluded");
    check(gx2_dl_test_recording_alive(id_keep), "copied-tag recording survives first sweep");
    check(gx2_dl_test_recording_alive(id_drop), "unreachable recording survives first sweep");

    gx2_dl_test_sweep_now();
    check(gx2_dl_maintenance_counts()[7] == inconclusive_before, "second sweep over 64 MiB concluded");
    check(gx2_dl_test_recording_alive(id_keep), "copied-tag recording survives second sweep");
    check(!gx2_dl_test_recording_alive(id_drop), "unreachable recording freed after two sweeps");

    gx2_render_set_uniform_words(false, 4, &bytes_keep, 1); // overwrite uniform slot before replay
    gx2_dl_call(&cpu, buf_copy, bytes_keep);
    check(gx2_render_uniform_word(false, 4) == 0x12345678u, "copied-tag recording still replays");

    // A list too long to hash keeps only its baked form: callable through a copied tag, freed once unreachable.
    constexpr uint32_t buf_long = 0x05800000u, buf_long_copy = 0x06800000u;
    call(ADDR_GX2BeginDisplayListEx, buf_long, 65536, 0);
    for (uint32_t i = 0; i < 600; ++i) gx2_dl_record_uniform_words(false, 6, {0x1000u + i});
    const uint32_t bytes_long = call(ADDR_GX2EndDisplayList, buf_long);
    const uint32_t id_long = rbrew_read32(arena, buf_long + 8);
    std::memcpy(arena + buf_long_copy, arena + buf_long, 12);
    std::memset(arena + buf_long, 0, 12);
    gx2_dl_test_sweep_now();
    gx2_dl_test_sweep_now();
    check(gx2_dl_test_recording_alive(id_long), "long recording survives sweeps through a copied tag");
    gx2_dl_call(&cpu, buf_long_copy, bytes_long);
    check(gx2_render_uniform_word(false, 6) == 0x1000u + 599, "long recording replays from its baked form");
    std::memset(arena + buf_long_copy, 0, 12);
    gx2_dl_test_sweep_now(); // still referenced: called since the last sweep
    gx2_dl_test_sweep_now();
    check(gx2_dl_test_recording_alive(id_long), "unreachable long recording survives its first missed sweep");
    gx2_dl_test_sweep_now();
    check(!gx2_dl_test_recording_alive(id_long), "unreachable long recording freed after two missed sweeps");

    gx2_dl_test_configure_sweeps(true, 0);
    gx2_dl_test_sweep_pacing(uint64_t(16) << 20, true, false, 1024);
    munmap(p, kArenaSize);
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
    display_list_sweep_over_64mib();
    const auto stats = rbrew_write_tracker_stats();
    std::printf("write tracker: %d failures, faults=%llu runs=%llu hot=%llu\n", failures,
                (unsigned long long)stats.faults, (unsigned long long)stats.protected_runs,
                (unsigned long long)stats.hot_pages);
    return failures ? 1 : 0;
#endif
}
