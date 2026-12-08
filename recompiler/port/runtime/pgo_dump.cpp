#include "pgo_dump.h"
#include "rebrewu/logger.hpp"
#include <cstdio>
#include <cstdlib>

#if defined(RBREW_PGO_GENERATE)
extern "C" int __llvm_profile_write_file(void);
extern "C" void __llvm_profile_set_filename(const char*);

namespace {
uint64_t env_frames(const char* name, uint64_t fallback) {
    const char* v = std::getenv(name);
    return v && *v ? std::strtoull(v, nullptr, 10) : fallback;
}
} // namespace

void rbrew_pgo_frame(uint64_t frame) {
    static const uint64_t once = env_frames("RBREW_PGO_DUMP_FRAMES", 0);
    static const uint64_t every = env_frames("RBREW_PGO_DUMP_EVERY", 3000);
    if (!frame || (once ? frame != once : !every || frame % every)) return;
    static const char* const path = [] {
        const char* p = std::getenv("RBREW_PGO_FILE");
        p = p && *p ? p : "pgo.profraw";
        __llvm_profile_set_filename(p);
        return p;
    }();
    // The runtime appends to an existing file; the counters are cumulative, so only the latest write counts.
    std::remove(path);
    const int status = __llvm_profile_write_file();
    RBREW_LOG_INFO("pgo", "profile written at frame %llu (status %d)\n", (unsigned long long)frame, status);
}
#else
void rbrew_pgo_frame(uint64_t) {}
#endif
