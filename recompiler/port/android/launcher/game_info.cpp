#include "quest_contract.h"
#include "Gambit.h"

void Gambit_game_register(CPUState*);
void Gambit_data_init(uint8_t*);

extern "C" [[gnu::visibility("default")]] const RbrewQuestGameInfo* rbrew_game_info() {
    static constexpr RbrewQuestGameInfo info{
        sizeof(RbrewQuestGameInfo), kRbrewQuestRevision,
        kRbrewQuestRegion,          RBREW_QUEST_ABI,
        RBREW_QUEST_CODEGEN,        rebrewu_generated::Gambit_entry_point,
        Gambit_game_register,       Gambit_data_init,
    };
    return &info;
}
