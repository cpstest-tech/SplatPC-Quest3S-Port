#pragma once

#include "../runtime/online_identity.h"
#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>

inline std::u16string rbrew_offline_mii_name(std::istream& input) {
    constexpr std::string_view key = "player_name=";
    for (std::string line; std::getline(input, line);) {
        if (line.starts_with(key)) return rbrew_online::mii_name(line.substr(key.size()), u"default");
    }
    return u"default";
}

inline std::u16string rbrew_offline_mii_name() {
    for (const char* key : {"RBREW_PLAYER_NAME", "RBREW_MII_NAME"}) {
        if (const char* name = std::getenv(key); name && *name) return rbrew_online::mii_name(name, u"default");
    }
    std::ifstream input("settings.ini");
    return rbrew_offline_mii_name(input);
}
