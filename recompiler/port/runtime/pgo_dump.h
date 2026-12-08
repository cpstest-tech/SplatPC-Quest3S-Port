#pragma once
// Profile-guided optimization training (RBREW_PGO=generate builds): the benchmark ends the app with a force
// stop, so the instrumented library never reaches its exit-time profile write. RBREW_PGO_FILE=<path> and
// RBREW_PGO_DUMP_FRAMES=<n> write the counters once, at frame n.
#include <cstdint>

void rbrew_pgo_frame(uint64_t frame);
