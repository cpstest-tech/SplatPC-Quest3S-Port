#pragma once

#include "../runtime/online_settings.h"
#include <array>
#include <string>
#include <string_view>

namespace rbrew_console_language {

inline constexpr std::array kEuropeanIds{1, 2, 3, 4, 5, 8, 9, 10};
inline constexpr std::array kEuropeanLabels{
    "English", "French", "German", "Italian", "Spanish", "Dutch", "Portuguese", "Russian",
};

inline std::string resolve(const rbrew_online_cfg::Values& settings, std::string_view override, bool online) {
    if (!override.empty()) return std::string(override);
    if (const auto option = settings.find("console_language"); option != settings.end() && !option->second.empty())
        return option->second;
    if (online)
        if (const auto legacy = settings.find("language"); legacy != settings.end() && !legacy->second.empty())
            return legacy->second;
    return "1";
}

inline std::string load(bool online) {
    if (const char* override = std::getenv("RBREW_CONSOLE_LANGUAGE"); override && *override) return override;
    std::ifstream file(rbrew_online_cfg::settings_path());
    return resolve(rbrew_online_cfg::parse(file), {}, online);
}

} // namespace rbrew_console_language
