#pragma once
// Логика без WinAPI — покрывается юнит-тестами.
#include <string>
#include <nlohmann/json.hpp>

namespace wsplugin {

inline std::string FormatGreeting(const std::string& nick, int server) {
    nlohmann::json j = {
        {"nick", nick.empty() ? "Player" : nick},
        {"server", server},
    };
    return j.dump();
}

} // namespace wsplugin
