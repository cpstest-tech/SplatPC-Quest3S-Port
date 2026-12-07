#pragma once
// Counts draws that repeat a draw of the previous frame (RBREW_DRAW_REUSE_STATS=1).
// Each draw is described by two hashes: its state without per-frame data (program,
// pipeline, target, mesh and texture identity) and that state plus content identity
// (the same uploaded mesh, indices and texture data). A draw repeats when the previous
// frame had a draw with the same hash. This measures how much per-draw state reuse
// could save before it is written (docs/draw-reuse-handoff.md, step 0).
#include <algorithm>
#include <cstdint>
#include <vector>

struct Gx2DrawRepeatTotals {
    uint64_t frames = 0, draws = 0, same_state = 0, same_content = 0;
};

class Gx2DrawRepeats {
public:
    void draw(uint64_t frame, uint64_t state, uint64_t content) {
        if (frame != frame_) next_frame(frame);
        ++totals_.draws;
        totals_.same_state += std::binary_search(previous_state_.begin(), previous_state_.end(), state);
        totals_.same_content += std::binary_search(previous_content_.begin(), previous_content_.end(), content);
        state_.push_back(state);
        content_.push_back(content);
    }
    const Gx2DrawRepeatTotals& totals() const { return totals_; }

private:
    void next_frame(uint64_t frame) {
        // Only consecutive frames compare; a skipped frame starts over.
        const bool consecutive = frame == frame_ + 1;
        frame_ = frame;
        ++totals_.frames;
        previous_state_.swap(state_);
        previous_content_.swap(content_);
        state_.clear();
        content_.clear();
        if (!consecutive) {
            previous_state_.clear();
            previous_content_.clear();
        }
        std::sort(previous_state_.begin(), previous_state_.end());
        std::sort(previous_content_.begin(), previous_content_.end());
    }

    uint64_t frame_ = ~0ull;
    std::vector<uint64_t> state_, content_, previous_state_, previous_content_;
    Gx2DrawRepeatTotals totals_;
};
