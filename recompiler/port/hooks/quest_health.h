#pragma once

#ifdef RBREW_QUEST_RUNTIME
#include <cstdlib>
#include <fstream>

inline void rbrew_quest_mark_runtime_ready() {
    static bool written = false;
    if (written) return;
    if (const char* path = std::getenv("RBREW_QUEST_HEALTH_FILE"); path && *path) {
        std::ofstream out(path);
        out << "ready\n";
        out.close();
        written = bool(out);
    } else {
        written = true;
    }
}
#endif
