#pragma once

#include <nlohmann/json.hpp>

#include <array>
#include <set>
#include <string>
#include <string_view>

namespace automation::detail {

struct InvalidJson {};

inline nlohmann::json ParseJson(std::string_view message) {
    std::array<std::set<std::string>, 17> keys;
    auto callback = [&](int depth, nlohmann::json::parse_event_t event, nlohmann::json& value) {
        if (depth < 0 || depth >= static_cast<int>(keys.size())) throw InvalidJson{};
        if (event == nlohmann::json::parse_event_t::object_start) keys[depth].clear();
        if (event == nlohmann::json::parse_event_t::key &&
            (depth == 0 || !keys[depth - 1].insert(value.get<std::string>()).second)) {
            throw InvalidJson{};
        }
        return true;
    };
    auto parsed = nlohmann::json::parse(message.begin(), message.end(), callback, false);
    if (parsed.is_discarded()) throw InvalidJson{};
    return parsed;
}

inline bool ExactFields(const nlohmann::json& value,
                        std::initializer_list<std::string_view> names) {
    if (!value.is_object() || value.size() != names.size()) return false;
    for (const auto name : names) {
        if (!value.contains(std::string(name))) return false;
    }
    return true;
}

} // namespace automation::detail
