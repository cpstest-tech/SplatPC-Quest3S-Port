// Draw repeat counter (os/gx2/gx2_draw_repeats.h): draws matched against the previous frame.
#include "os/gx2/gx2_draw_repeats.h"
#include <cstdio>
#include <stdexcept>

static void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

static void first_frame_has_no_repeats() {
    Gx2DrawRepeats r;
    r.draw(10, 1, 11);
    r.draw(10, 1, 11);
    check(r.totals().frames == 1 && r.totals().draws == 2, "one frame, two draws");
    check(r.totals().same_state == 0 && r.totals().same_content == 0, "nothing to compare with");
}

static void matches_previous_frame() {
    Gx2DrawRepeats r;
    r.draw(1, 1, 11);
    r.draw(1, 2, 12);
    r.draw(1, 3, 13);
    // Frame 2: state 1 unchanged, state 2 with new content, state 4 new, state 1 drawn twice.
    r.draw(2, 1, 11);
    r.draw(2, 2, 99);
    r.draw(2, 4, 14);
    r.draw(2, 1, 11);
    check(r.totals().frames == 2 && r.totals().draws == 7, "draw count");
    check(r.totals().same_state == 3, "same state: 1, 2, 1");
    check(r.totals().same_content == 2, "same content: 1 twice");
}

static void only_previous_frame_counts() {
    Gx2DrawRepeats r;
    r.draw(1, 5, 55);
    r.draw(2, 6, 66);
    r.draw(3, 5, 55);
    check(r.totals().same_state == 0, "two frames back does not count");
}

static void skipped_frame_starts_over() {
    Gx2DrawRepeats r;
    r.draw(1, 5, 55);
    r.draw(3, 5, 55);
    check(r.totals().same_state == 0, "frame 2 missing");
    r.draw(4, 5, 55);
    check(r.totals().same_state == 1 && r.totals().same_content == 1, "frames 3 and 4 compare");
}

int main() {
    try {
        first_frame_has_no_repeats();
        matches_previous_frame();
        only_previous_frame_counts();
        skipped_frame_starts_over();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "draw repeats: %s\n", e.what());
        return 1;
    }
    std::printf("draw repeats: ok\n");
    return 0;
}
