#pragma once
// Profile-guided optimization training (RBREW_PGO=generate builds). A force stop never reaches the
// instrumented library's exit-time write, so the counters are written while the game runs:
// - RBREW_PGO_DUMP_FRAMES=<n>: once, at frame n (scripts/quest-pgo-train.sh);
// - otherwise every RBREW_PGO_DUMP_EVERY frames (default 3000), so a session played from the headset menu
//   leaves its whole profile behind.
// The file is RBREW_PGO_FILE, or pgo.profraw in the working directory (the app's files on Android).
#include <cstdint>

void rbrew_pgo_frame(uint64_t frame);
