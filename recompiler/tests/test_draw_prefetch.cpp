// Next-draw prefetch list (os/gx2/gx2_draw_prefetch.h): draw i gets what draw i + 1 read in the previous frame.
#include "os/gx2/gx2_draw_prefetch.h"
#include <cstdio>
#include <stdexcept>

static void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

int main() {
    try {
        int a = 0, b = 0, c = 0, d = 0;
        Gx2DrawPrefetch p(8);
        check(p.begin_draw(1) == nullptr, "first frame has nothing to prefetch");
        p.touch(&a);
        p.touch(&b);
        check(p.begin_draw(1) == nullptr, "still the first frame");
        p.touch(&c);
        check(p.draws() == 2, "two draws");

        // Frame 2, draw 0: prefetch what draw 1 read in frame 1.
        const auto* next = p.begin_draw(2);
        check(next && next->count == 1 && next->at[0] == &c, "draw 1 of frame 1");
        p.touch(&d);
        check(p.begin_draw(2) == nullptr, "frame 1 had no draw 2");

        // Frame 3 sees frame 2 only (two draws, the second without touches).
        next = p.begin_draw(3);
        check(next && next->count == 0, "draw 1 of frame 2 read nothing");
        check(p.begin_draw(3) == nullptr && p.begin_draw(3) == nullptr, "frame 2 had two draws");

        // A frame with more draws than the previous one, and the touch limit.
        p.begin_draw(4);
        for (unsigned i = 0; i < Gx2DrawPrefetch::kPerDraw + 5; ++i) p.touch(&a);
        p.begin_draw(4);
        next = p.begin_draw(5);
        check(next && next->count == 0, "draw 1 of frame 4");
        p.begin_draw(5);
        p.begin_draw(5);
        p.begin_draw(6);
        check(p.draws() == 1, "new frame starts at draw 0");
        // Line counts: a range starting mid-line covers the next line too; at most 8 lines.
        alignas(64) static char buffer[1024];
        p.begin_draw(7);
        p.touch(buffer, 64);
        p.touch(buffer + 60, 8);
        p.touch(buffer, 1024);
        p.begin_draw(8);
        p.begin_draw(8);
        next = p.begin_draw(9);
        check(next && next->count == 0, "draw 1 of frame 8 read nothing");
        Gx2DrawPrefetch q(8);
        q.begin_draw(1);
        q.begin_draw(1);
        q.touch(buffer, 64);
        q.touch(buffer + 60, 8);
        q.touch(buffer, 1024);
        next = q.begin_draw(2);
        check(next && next->count == 3, "three ranges");
        check(next->lines[0] == 1 && next->lines[1] == 2 && next->lines[2] == 8, "line counts");
        Gx2DrawPrefetch::prefetch(*next);

        Gx2DrawPrefetch capped(2);
        capped.begin_draw(1);
        capped.begin_draw(1);
        capped.touch(buffer, 1024);
        next = capped.begin_draw(2);
        check(next && next->lines[0] == 2, "capped at two lines");
        (void)b;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "draw prefetch: %s\n", e.what());
        return 1;
    }
    std::printf("draw prefetch: ok\n");
    return 0;
}
