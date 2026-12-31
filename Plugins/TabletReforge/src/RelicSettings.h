#pragma once
// The relic mode's part of config/settings.json: {"kinds": {"1x2": true, ...}, "keep": [filter ids],
// "min_matched": 1}. Reading never throws; a value of another type keeps its default.
// tests/RelicReforgeTests.cpp drives it.
#include "RelicReforge.h"
#include "../lib/nlohmann/json.hpp"

namespace TabletReforge {
inline constexpr size_t kMaxKeepIds = 256;
// Stands for a keep entry that cannot be read: an id no version knows, so it counts as present on every relic
// until the player removes it. A damaged list never frees a relic he meant to keep.
inline constexpr const char* kUnreadableKeepId = "?";

inline RelicRules RelicRulesFromJson(const nlohmann::json& json) {
    RelicRules rules;
    if (!json.is_object()) return rules;
    if (const auto kinds = json.find("kinds"); kinds != json.end() && kinds->is_object())
        for (size_t i = 0; i < kRelicBases.size(); ++i) {
            const auto kind = kinds->find(RelicBaseKey(i));
            if (kind != kinds->end() && kind->is_boolean()) rules.kinds[i] = kind->get<bool>() && BenchTakesBase(i);
        }
    const auto addKeep = [&](std::string id) {
        if (id.empty() || id.size() > 128 || rules.keep.size() >= kMaxKeepIds) id = kUnreadableKeepId;
        if (std::find(rules.keep.begin(), rules.keep.end(), id) == rules.keep.end()) rules.keep.push_back(std::move(id));
    };
    if (const auto keep = json.find("keep"); keep != json.end()) {
        if (!keep->is_array()) addKeep({});
        else for (const auto& id : *keep) addKeep(id.is_string() ? id.get<std::string>() : std::string());
    }
    if (const auto matched = json.find("min_matched"); matched != json.end() && matched->is_number_integer())
        rules.minMatched = static_cast<int>(std::clamp<int64_t>(matched->get<int64_t>(), 1, kMaxRelicAffixes));
    return rules;
}

inline nlohmann::json RelicRulesToJson(const RelicRules& rules) {
    nlohmann::json kinds = nlohmann::json::object();
    for (size_t i = 0; i < kRelicBases.size(); ++i)
        if (BenchTakesBase(i)) kinds[RelicBaseKey(i)] = rules.kinds[i];
    return {{"kinds", std::move(kinds)}, {"keep", rules.keep}, {"min_matched", rules.minMatched}};
}
} // namespace TabletReforge
