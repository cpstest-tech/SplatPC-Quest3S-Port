// gx2_write_watch.h - page-precise detection of CPU writes to guest memory.
//
// The native guest arena is reserved with Windows write watch (main.cpp), or
// registered with the page-protection tracker on Linux and Android.
// The renderer caches decoded textures and vertex buffers; instead of hashing
// or re-uploading guest bytes after every broad GX2Invalidate, it asks which
// pages the CPU (guest code, file reads, native HLE) wrote since it last
// looked. Writes collected while answering one range are kept in a per-page
// generation table, so pages shared with another cached resource stay dirty
// for it as well.
#pragma once
#include <cstdint>
#include <vector>

// Answer for arenas without write watch (tests, other platforms): callers
// must compare contents instead.
constexpr uint64_t kGx2WriteUntracked = ~0ull;

struct Gx2WriteRange {
    uint32_t address = 0, size = 0;
    uint64_t generation = 0;
};

// Query before reading the bytes. A write that lands during the read appears
// in the next query. Batched queries retain input order and page history.
// Windows watches the arena with MEM_WRITE_WATCH; Linux and Android use the
// page-protection tracker (runtime/guest_write_tracker.h) for large ranges.
uint64_t gx2_write_generation(const uint8_t* mem, uint32_t addr, uint32_t size);
void gx2_write_generations(const uint8_t* mem, Gx2WriteRange* ranges, uint32_t count);
// Same query, tracking ranges smaller than the default threshold (e.g. read-only shader code).
void gx2_write_generations_tracked(const uint8_t* mem, Gx2WriteRange* ranges, uint32_t count);
uint64_t gx2_write_query_count(); // diagnostic: actual platform write-watch calls
// Render thread, before running a batch it took from the queue: pages already
// collected during this batch are answered from history, without asking the
// OS again (every command in the batch was queued before it started). Only
// the calling thread reuses; other callers query every time.
void gx2_write_watch_begin_batch();
void gx2_write_watch_end_batch();
uint64_t gx2_write_watch_batch_id();
struct Gx2WriteWatchStats {
    uint64_t ranges = 0, queries = 0, reused = 0, range_hits = 0;
};
Gx2WriteWatchStats gx2_write_watch_stats();
// Pages of [mem, mem + size) written at least once since the arena was
// reserved: pages the OS still reports written plus pages this module already
// collected. One bit per 4 KiB page (bit i = page i). Does not reset
// anything. False when the range has no write watch (tests, other platforms).
bool gx2_write_watch_written_pages(const uint8_t* mem, uint64_t size, std::vector<uint64_t>& pages);
// Diagnostic: the OS still reports a write to [addr, addr + size) that no
// query has collected yet. Resets nothing.
bool gx2_write_watch_pending(const uint8_t* mem, uint32_t addr, uint32_t size);
