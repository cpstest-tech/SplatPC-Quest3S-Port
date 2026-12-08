#include "pgo_dump.h"
#include "rebrewu/logger.hpp"
#include <cstdlib>

#if defined(RBREW_PGO_GENERATE)
extern "C" int __llvm_profile_write_file(void);
extern "C" void __llvm_profile_set_filename(const char*);

void rbrew_pgo_frame(uint64_t frame) {
    static const char* const path = std::getenv("RBREW_PGO_FILE");
    static const uint64_t at = [] {
        const char* v = std::getenv("RBREW_PGO_DUMP_FRAMES");
        return v ? std::strtoull(v, nullptr, 10) : 0ull;
    }();
    if (!path || !at || frame != at) return;
    __llvm_profile_set_filename(path);
    const int status = __llvm_profile_write_file();
    RBREW_LOG_INFO("pgo", "profile written to %s at frame %llu (status %d)\n", path, (unsigned long long)frame, status);
}
#else
void rbrew_pgo_frame(uint64_t) {}
#endif
