#pragma once
// Prefetch of renderer state for the next draw (RBREW_DRAW_PREFETCH=<cache lines per entry>).
// Frames repeat: 99% of plaza draws have the state of a draw of the previous frame, in the same order. Each
// draw records the cache entries it reads (mesh, uniform, pipeline, program, texture records); at the start
// of draw i, the entries draw i + 1 read in the previous frame are prefetched. The translation itself is
// unchanged: a wrong guess only costs a wasted prefetch.
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

class Gx2DrawPrefetch {
public:
    static constexpr unsigned kPerDraw = 32;

    // At most `max_lines` 64-byte lines per entry: prefetches issued in one burst stall once the CPU's
    // outstanding misses are full.
    explicit Gx2DrawPrefetch(unsigned max_lines = 2) : max_lines_(max_lines) {}
    struct Draw {
        std::array<const void*, kPerDraw> at;
        std::array<uint8_t, kPerDraw> lines; // 64-byte cache lines from `at`
        uint32_t count = 0;
    };

    // Starts a draw of `frame`; returns the entries the same draw of the previous frame will read next
    // (draw ordinal + 1), or nullptr.
    const Draw* begin_draw(uint64_t frame) {
        if (frame != frame_) {
            frame_ = frame;
            previous_.swap(current_);
            previous_used_ = used_;
            used_ = 0;
        }
        if (used_ == current_.size()) current_.emplace_back();
        current_[used_].count = 0;
        draw_ = &current_[used_];
        const size_t next = used_ + 1;
        ++used_;
        return next < previous_used_ ? &previous_[next] : nullptr;
    }

    void touch(const void* p, size_t bytes = 1) {
        if (!draw_ || draw_->count == kPerDraw) return;
        const size_t lines = (reinterpret_cast<uintptr_t>(p) % 64 + bytes + 63) / 64;
        draw_->at[draw_->count] = p;
        draw_->lines[draw_->count++] = uint8_t(lines < max_lines_ ? lines : max_lines_);
    }

    // Issues the prefetches of one draw's entries.
    static void prefetch(const Draw& d) {
        for (uint32_t i = 0; i < d.count; ++i) {
            const char* line = static_cast<const char*>(d.at[i]);
            for (unsigned n = 0; n < d.lines[i]; ++n) __builtin_prefetch(line + n * 64, 0, 2);
        }
    }

    size_t draws() const { return used_; }

private:
    unsigned max_lines_;
    uint64_t frame_ = ~0ull;
    std::vector<Draw> current_, previous_;
    size_t used_ = 0, previous_used_ = 0;
    Draw* draw_ = nullptr;
};
