#include "hooks/console_language.h"
#include "rebrewu/logger.hpp"

int main() {
    using rbrew_console_language::resolve;
    using rbrew_online_cfg::Values;

    const Values settings{{"console_language", "4"}, {"language", "2"}};
    const Values legacy{{"console_language", ""}, {"language", "2"}};
    if (resolve(settings, "5", false) != "5" || resolve(settings, "", false) != "4" ||
        resolve(settings, "", true) != "4" || resolve(legacy, "", false) != "1" || resolve(legacy, "", true) != "2" ||
        resolve({}, "", false) != "1") {
        RBREW_LOG_ERROR("console_language", "Unexpected language precedence\n");
        return 1;
    }
    return 0;
}
