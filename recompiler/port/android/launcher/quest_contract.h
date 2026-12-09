#pragma once

#include <cstdint>

struct CPUState;

struct RbrewQuestGameInfo {
    uint32_t size;
    uint32_t revision;
    uint32_t region;
    char abi[65];
    char codegen_id[65];
    uint32_t entry;
    void (*register_game)(CPUState*);
    void (*initialize_data)(uint8_t*);
};

inline constexpr uint32_t kRbrewQuestRegion = 4;
inline constexpr uint32_t kRbrewQuestRevision = 288;
