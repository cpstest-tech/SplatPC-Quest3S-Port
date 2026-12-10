#include "guest_write_tracker.h"

#if defined(_WIN32)
bool rbrew_write_tracker_install(uint8_t*, uint64_t) {
    return false;
}
void rbrew_write_tracker_uninstall() {}
bool rbrew_write_tracker_active(const uint8_t*) {
    return false;
}
bool rbrew_write_tracker_collect(const uint8_t*, uint64_t, uint64_t, std::vector<uint32_t>&) {
    return false;
}
bool rbrew_write_tracker_pending(const uint8_t*, uint64_t, uint64_t) {
    return false;
}
void rbrew_guest_kernel_write(const uint8_t*, uint32_t, uint64_t) {}
RbrewWriteTrackerStats rbrew_write_tracker_stats() {
    return {};
}
#else
#include <algorithm>
#include <array>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <memory>
#include <sched.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

namespace {
constexpr uint64_t kPage = 4096;

// Page states. Under s_lock, kArmed pages are read-only and every other page
// is read/write; the fault handler and collections keep that invariant.
enum : uint8_t {
    kUnknown = 0,     // never collected: counts as written
    kArmed = 1,       // protected, not written since the last collection
    kWritten = 2,     // written (faulted) since the last collection
    kUntrackable = 3, // hot or could not be protected: never protected again
};

uintptr_t s_base = 0;
uint64_t s_pages = 0;
std::unique_ptr<std::atomic<uint8_t>[]> s_state;
std::unique_ptr<uint8_t[]> s_streak; // consecutive collections that found the page written
std::atomic<bool> s_active{false};
std::atomic<bool> s_lock{false};
struct sigaction s_previous{};
uint8_t s_hot_streak = 6;

std::atomic<uint64_t> s_faults{0}, s_runs{0}, s_hot{0}, s_failed{0};
struct FaultHistory {
    long tid = 0;
    uintptr_t address = 0;
    unsigned repeats = 0;
};
std::array<FaultHistory, 64> s_fault_history{};

// The fault handler takes this lock too, so it must stay a plain spin lock
// (async-signal-safe). Holders never touch guest memory while holding it.
// A holder that lost its core (a background thread on a small core, in the
// middle of mprotect) is not helped by sched_yield from higher priority
// threads: after a short spin, waiters sleep so that it can run.
void lock() noexcept {
    for (unsigned n = 1; s_lock.exchange(true, std::memory_order_acquire); ++n) {
        if (n < 1024) {
            if (n % 128 == 0) sched_yield();
        } else {
            const timespec pause{0, 20000}; // 20 us; nanosleep is async-signal-safe
            nanosleep(&pause, nullptr);
        }
    }
}
void unlock() noexcept {
    s_lock.store(false, std::memory_order_release);
}

void* page_address(uint64_t page) {
    return reinterpret_cast<void*>(s_base + page * kPage);
}

// Each run of protected pages splits the arena mapping into separate kernel
// mappings, and a process has a limited number (vm.max_map_count, 65530 by
// default) shared with the Vulkan driver and every library. Runs are counted
// and capped well below that; beyond the cap, new pages stay untracked.
constexpr uint64_t kMaxRuns = 8192;
uint64_t s_armed_runs = 0;
bool armed(uint64_t page) {
    return page < s_pages && s_state[page].load(std::memory_order_relaxed) == kArmed;
}
// Caller holds s_lock. Changes the state and keeps s_armed_runs exact.
void set_state(uint64_t page, uint8_t state) {
    const bool was = armed(page), now = state == kArmed;
    if (was != now) {
        const unsigned neighbours = unsigned(page > 0 && armed(page - 1)) + unsigned(armed(page + 1));
        // Arming joins its armed neighbours into one run; disarming splits.
        if (now)
            s_armed_runs = s_armed_runs + 1 - neighbours;
        else
            s_armed_runs = s_armed_runs + neighbours - 1;
    }
    s_state[page].store(state, std::memory_order_relaxed);
}

void forward(int sig, siginfo_t* info, void* context) {
    if (s_previous.sa_flags & SA_SIGINFO) {
        if (s_previous.sa_sigaction) {
            s_previous.sa_sigaction(sig, info, context);
            return;
        }
    } else if (s_previous.sa_handler != SIG_DFL && s_previous.sa_handler != SIG_IGN) {
        s_previous.sa_handler(sig);
        return;
    }
    // Default action: restore it and return; the instruction faults again
    // and the process dies with the normal crash report.
    struct sigaction fallback{};
    fallback.sa_handler = SIG_DFL;
    sigemptyset(&fallback.sa_mask);
    sigaction(sig, &fallback, nullptr);
}

void on_fault(int sig, siginfo_t* info, void* context) {
    const uintptr_t address = reinterpret_cast<uintptr_t>(info->si_addr);
    // Some Android kernels report a write to a read-only, never-populated page
    // as SEGV_MAPERR. The page state below decides whether the fault is ours.
    const bool access_fault = info->si_code == SEGV_ACCERR || info->si_code == SEGV_MAPERR;
    if (s_active.load(std::memory_order_acquire) && access_fault && address >= s_base &&
        (address - s_base) / kPage < s_pages) {
        const uint64_t page = (address - s_base) / kPage;
        lock();
        // Uninstall ran while this fault waited: every page is writable again
        // and s_state may be freed, so retry the instruction without it.
        if (!s_active.load(std::memory_order_relaxed)) {
            unlock();
            return;
        }
        const uint8_t state = s_state[page].load(std::memory_order_relaxed);
        // Only armed pages are protected. Another thread may have opened the
        // page between this fault and the lock (kWritten): it is writable
        // already and the instruction runs again. A fault that repeats on a
        // writable page is not ours (an instruction fetch, a real bug).
        // Per-thread history without TLS (not async-signal-safe in a
        // dlopen'ed library); s_lock guards it.
        const long tid = syscall(SYS_gettid);
        FaultHistory& history = s_fault_history[size_t(tid) % s_fault_history.size()];
        if (history.tid != tid || history.address != address) history = {tid, address, 0};
        const unsigned repeats = history.repeats++;
        bool handled = false;
        if ((state == kArmed || (state == kWritten && repeats < 8)) &&
            mprotect(page_address(page), kPage, PROT_READ | PROT_WRITE) == 0) {
            handled = true;
            if (state == kArmed) {
                set_state(page, kWritten);
                s_faults.fetch_add(1, std::memory_order_relaxed);
                history.repeats = 0; // only repeated faults on writable pages count
            }
        }
        unlock();
        if (handled) return;
    }
    forward(sig, info, context);
}

bool read_settings() {
    const char* value = std::getenv("RBREW_WRITE_TRACK");
    if (value && value[0] == '0') return false;
    if (const char* hot = std::getenv("RBREW_WRITE_TRACK_HOT"); hot && *hot) {
        const long n = std::strtol(hot, nullptr, 10);
        s_hot_streak = uint8_t(n < 1 ? 1 : n > 250 ? 250 : n);
    }
    return true;
}

// Protects [first, first + count) pages that were just marked kArmed.
// Caller holds s_lock.
void protect_run(uint64_t first, uint64_t count, bool& tracked) {
    if (!count) return;
    s_runs.fetch_add(1, std::memory_order_relaxed);
    if (mprotect(page_address(first), count * kPage, PROT_READ) == 0) return;
    // ENOMEM (too many mappings) or anything else: leave the run writable
    // and stop tracking it. mprotect may have changed part of the run.
    mprotect(page_address(first), count * kPage, PROT_READ | PROT_WRITE);
    for (uint64_t page = first; page < first + count; ++page) set_state(page, kUntrackable);
    s_failed.fetch_add(count, std::memory_order_relaxed);
    tracked = false;
}
} // namespace

bool rbrew_write_tracker_install(uint8_t* arena, uint64_t size) {
    if (s_active.load() || !arena || !size || sysconf(_SC_PAGESIZE) != long(kPage) || !read_settings()) return false;
    if (reinterpret_cast<uintptr_t>(arena) % kPage) return false;
    s_pages = size / kPage;
    s_state = std::make_unique<std::atomic<uint8_t>[]>(s_pages);
    s_streak = std::make_unique<uint8_t[]>(s_pages);
    s_base = reinterpret_cast<uintptr_t>(arena);
    struct sigaction action{};
    action.sa_sigaction = on_fault;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGSEGV, &action, &s_previous) != 0) {
        s_state.reset();
        s_streak.reset();
        s_base = 0;
        s_pages = 0;
        return false;
    }
    s_active.store(true, std::memory_order_release);
    return true;
}

void rbrew_write_tracker_uninstall() {
    if (!s_active.load()) return;
    lock();
    s_active.store(false, std::memory_order_release);
    // Unprotect every armed page before the arena can be released or reused.
    for (uint64_t page = 0; page < s_pages;) {
        if (s_state[page].load(std::memory_order_relaxed) != kArmed) {
            ++page;
            continue;
        }
        uint64_t end = page;
        while (end < s_pages && s_state[end].load(std::memory_order_relaxed) == kArmed) ++end;
        mprotect(page_address(page), (end - page) * kPage, PROT_READ | PROT_WRITE);
        page = end;
    }
    s_armed_runs = 0;
    unlock();
    sigaction(SIGSEGV, &s_previous, nullptr);
    s_state.reset();
    s_streak.reset();
    s_base = 0;
    s_pages = 0;
}

bool rbrew_write_tracker_active(const uint8_t* mem) {
    return mem && s_active.load(std::memory_order_acquire) && reinterpret_cast<uintptr_t>(mem) == s_base;
}

bool rbrew_write_tracker_collect(const uint8_t* mem, uint64_t first, uint64_t last, std::vector<uint32_t>& written) {
    if (!rbrew_write_tracker_active(mem) || first > last || last >= s_pages) return false;
    bool tracked = true;
    lock();
    uint64_t run = 0, run_count = 0;
    for (uint64_t page = first; page <= last; ++page) {
        const uint8_t state = s_state[page].load(std::memory_order_relaxed);
        bool arm = false;
        if (state == kArmed) {
            s_streak[page] = 0;
        } else if (state == kUntrackable) {
            tracked = false;
        } else {
            written.push_back(uint32_t(page));
            if (state == kWritten && ++s_streak[page] >= s_hot_streak) {
                set_state(page, kUntrackable);
                s_hot.fetch_add(1, std::memory_order_relaxed);
                tracked = false;
            } else if (s_armed_runs >= kMaxRuns && !armed(page - 1) && !armed(page + 1)) {
                // A new run would pass the mapping budget.
                set_state(page, kUntrackable);
                s_failed.fetch_add(1, std::memory_order_relaxed);
                tracked = false;
            } else {
                set_state(page, kArmed);
                arm = true;
            }
        }
        if (arm) {
            if (!run_count) run = page;
            ++run_count;
        } else {
            protect_run(run, run_count, tracked);
            run_count = 0;
        }
    }
    protect_run(run, run_count, tracked);
    unlock();
    return tracked;
}

bool rbrew_write_tracker_pending(const uint8_t* mem, uint64_t first, uint64_t last) {
    if (!rbrew_write_tracker_active(mem) || first > last || last >= s_pages) return false;
    for (uint64_t page = first; page <= last; ++page)
        if (s_state[page].load(std::memory_order_relaxed) == kWritten) return true;
    return false;
}

void rbrew_guest_kernel_write(const uint8_t* mem, uint32_t address, uint64_t size) {
    if (!size || !rbrew_write_tracker_active(mem)) return;
    const uint64_t first = address / kPage;
    const uint64_t last = std::min<uint64_t>((uint64_t(address) + size - 1) / kPage, s_pages - 1);
    if (first > last) return;
    lock();
    for (uint64_t page = first; page <= last; ++page) {
        if (s_state[page].load(std::memory_order_relaxed) != kArmed) continue;
        uint64_t end = page;
        while (end <= last && s_state[end].load(std::memory_order_relaxed) == kArmed) {
            set_state(end, kWritten);
            ++end;
        }
        mprotect(page_address(page), (end - page) * kPage, PROT_READ | PROT_WRITE);
        page = end;
    }
    unlock();
}

RbrewWriteTrackerStats rbrew_write_tracker_stats() {
    return {s_faults.load(), s_runs.load(), s_hot.load(), s_failed.load()};
}
#endif
