// guest_write_tracker.h - page write tracking for the guest arena on POSIX.
//
// Windows reports CPU writes to the arena through MEM_WRITE_WATCH. Linux and
// Android have no equivalent for anonymous memory, so the renderer used to
// hash or compare guest bytes before every reuse of a cached texture, vertex
// buffer or uniform block. This tracker write-protects only the pages the
// renderer asked about: the first write to such a page faults once, the
// handler makes the page writable again and marks it written, and the next
// collection reports it and protects it again.
//
// Pages that are written at every collection (uniforms, dynamic geometry)
// stop being protected after a few rounds and report "untracked", so callers
// fall back to comparing contents as before instead of paying a fault per
// frame. A page the kernel could not protect is untracked as well.
#pragma once
#include <cstdint>
#include <vector>

// Installs the fault handler for [arena, arena + size). POSIX only; returns
// false (and tracks nothing) on Windows, with a page size other than 4 KiB,
// when RBREW_WRITE_TRACK=0, or when the handler cannot be installed.
bool rbrew_write_tracker_install(uint8_t* arena, uint64_t size);
void rbrew_write_tracker_uninstall();
bool rbrew_write_tracker_active(const uint8_t* mem);

// Appends to `written` the 4 KiB pages of [first, last] written since the
// previous collection (pages never collected count as written), then protects
// every reported page again. Returns false when a page of the range is not
// tracked; `written` is still filled for the tracked pages.
bool rbrew_write_tracker_collect(const uint8_t* mem, uint64_t first, uint64_t last, std::vector<uint32_t>& written);
// A page of [first, last] was written and not collected yet. Changes nothing.
bool rbrew_write_tracker_pending(const uint8_t* mem, uint64_t first, uint64_t last);

// The kernel cannot fault on our behalf: a read()/recv() into a protected
// page fails with EFAULT. Native code calls this before a system call writes
// into guest memory; the pages become writable and count as written.
void rbrew_guest_kernel_write(const uint8_t* mem, uint32_t address, uint64_t size);

struct RbrewWriteTrackerStats {
    uint64_t faults = 0, protected_runs = 0, hot_pages = 0, failed_pages = 0;
};
RbrewWriteTrackerStats rbrew_write_tracker_stats();
