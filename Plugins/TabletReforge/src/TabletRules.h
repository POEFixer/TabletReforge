#pragma once

// One tablet type's rule (bonuses, uses left, roll limits) and its JSON form.
// Tablet Helper and Tablet Reforge keep identical copies of this file: change both.
//
// Reading never throws and every key is read on its own with a type check: one
// damaged value keeps its default instead of aborting the rest of the file.

#include "TabletBonusCatalog.h"
#include "TabletTypes.h"
#include "../lib/nlohmann/json.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

namespace TabletHelperConfig {

inline constexpr int kMinUsesMax      = 10;    // ceiling of "Minimum uses left"
inline constexpr int kMinMatchedMax   = 8;     // ceiling of the bonus-count thresholds
inline constexpr int kValueFieldLimit = 9999;  // sanity bound of a stored min/max value

// Per-bonus value threshold. 0 on a side means "no limit" there; both 0 = off.
struct ValueRange {
    int min = 0;
    int max = 0;

    bool operator==(const ValueRange&) const = default;
};

// One tablet type's (or the "All types" block's) highlight rule.
struct TypeConfig {
    std::string key;          // TabletHelper::TypeKeys::* (JSON identity, ASCII; TypeNameKey names it)
    bool  enabled = true;
    float color[4] = {0.0f, 0.749f, 1.0f, 1.0f};
    int   minUsesLeft = 0;
    int   minMatchedBonuses = 1;   // threshold of the OPTIONAL pool
    int   minRequiredBonuses = 1;  // threshold of the REQUIRED pool
    std::vector<std::string> selectedBonusIds;  // empty = highlight every tablet of the type
    // Subset of selectedBonusIds forming the required pool. A tablet matches with
    // >= minRequiredBonuses of these AND >= minMatchedBonuses of the rest; each
    // threshold is clamped to its pool size.
    std::vector<std::string> requiredBonusIds;
    std::unordered_map<std::string, ValueRange> valueFilters;  // keyed by bonus Id

    bool operator==(const TypeConfig&) const = default;
};

inline std::vector<TypeConfig> DefaultTypes() {
    using namespace TabletHelper;
    auto make = [](const char* key, float r, float g, float b, bool enabled) {
        TypeConfig t;
        t.key = key;
        t.enabled = enabled;
        t.color[0] = r; t.color[1] = g; t.color[2] = b; t.color[3] = 1.0f;
        return t;
    };
    // Distinct colours so the out-of-the-box "every tablet by type" view reads at
    // a glance. "All types" is opt-in so it does not blanket-match every tablet
    // before the player gives it a filter.
    return {
        make(TypeKeys::Irradiated, 0.85f, 0.85f, 0.85f, true),
        make(TypeKeys::Breach,     0.65f, 0.30f, 0.90f, true),
        make(TypeKeys::Delirium,   0.20f, 0.80f, 0.80f, true),
        make(TypeKeys::Expedition, 0.95f, 0.55f, 0.15f, true),
        make(TypeKeys::Abyss,      0.80f, 0.15f, 0.15f, true),
        make(TypeKeys::Ritual,     0.95f, 0.35f, 0.20f, true),
        make(TypeKeys::Overseer,   0.95f, 0.80f, 0.20f, true),
        make(TypeKeys::Temple,     0.30f, 0.80f, 0.30f, true),
        make(TypeKeys::Global,     0.00f, 0.749f, 1.00f, false),
    };
}

namespace detail {

inline bool ReadBool(const nlohmann::json& j, const char* key, bool fallback) {
    const auto it = j.find(key);
    return (it != j.end() && it->is_boolean()) ? it->get<bool>() : fallback;
}
inline int ReadInt(const nlohmann::json& j, const char* key, int fallback, int lo, int hi) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_number()) return fallback;
    const double v = it->get<double>();
    if (!std::isfinite(v)) return fallback;
    return std::clamp(static_cast<int>(std::lround(std::clamp(v, -1.0e9, 1.0e9))), lo, hi);
}
// A list of bonus ids, each as the catalog names it today (CurrentBonusId).
inline void ReadIdList(const nlohmann::json& e, const char* key, std::vector<std::string>& out) {
    const auto it = e.find(key);
    if (it == e.end() || !it->is_array()) return;
    out.clear();
    for (const auto& id : *it) {
        if (!id.is_string()) continue;
        std::string s = id.get<std::string>();
        if (s.empty() || s.size() > 128) continue;
        s = TabletHelper::CurrentBonusId(s);
        if (s.empty()) continue;
        if (std::find(out.begin(), out.end(), s) == out.end()) out.push_back(std::move(s));
    }
}

inline TypeConfig* FindTypeIn(std::vector<TypeConfig>& types, const std::string& key) {
    for (auto& t : types)
        if (t.key == key) return &t;
    return nullptr;
}

}  // namespace detail

// Overlays saved per-type values (matched by key) onto a fresh DefaultTypes()
// list: the type list and its order stay canonical, only the
// editable fields come from JSON, each clamped to its control bounds.
inline void ApplyTypeOverrides(std::vector<TypeConfig>& types, const nlohmann::json& arr) {
    if (!arr.is_array()) return;
    for (const auto& e : arr) {
        if (!e.is_object()) continue;
        const auto keyIt = e.find("key");
        if (keyIt == e.end() || !keyIt->is_string()) continue;
        TypeConfig* t = detail::FindTypeIn(types, keyIt->get<std::string>());
        if (!t) continue;
        t->enabled = detail::ReadBool(e, "enabled", t->enabled);
        t->minUsesLeft = detail::ReadInt(e, "min_uses_left", t->minUsesLeft, 0, kMinUsesMax);
        t->minMatchedBonuses = detail::ReadInt(e, "min_matched_bonuses", t->minMatchedBonuses, 1, kMinMatchedMax);
        t->minRequiredBonuses = detail::ReadInt(e, "min_required_bonuses", t->minRequiredBonuses, 1, kMinMatchedMax);
        if (const auto c = e.find("color"); c != e.end() && c->is_array()) {
            for (int i = 0; i < 4 && i < static_cast<int>(c->size()); ++i) {
                const auto& v = (*c)[static_cast<size_t>(i)];
                if (!v.is_number()) continue;
                const double d = v.get<double>();
                if (std::isfinite(d)) t->color[i] = static_cast<float>(std::clamp(d, 0.0, 1.0));
            }
        }
        detail::ReadIdList(e, "selected_bonus_ids", t->selectedBonusIds);
        if (e.contains("required_bonus_ids")) {
            std::vector<std::string> req;
            detail::ReadIdList(e, "required_bonus_ids", req);
            // A required bonus must also be a selected one.
            t->requiredBonusIds.clear();
            for (auto& id : req)
                if (std::find(t->selectedBonusIds.begin(), t->selectedBonusIds.end(), id) != t->selectedBonusIds.end())
                    t->requiredBonusIds.push_back(std::move(id));
        }
        if (const auto vf = e.find("value_filters"); vf != e.end() && vf->is_object()) {
            t->valueFilters.clear();
            for (auto it = vf->begin(); it != vf->end(); ++it) {
                const auto& v = it.value();
                if (!v.is_array() || v.size() < 2 || it.key().empty() || it.key().size() > 128) continue;
                ValueRange r;
                if (v[0].is_number_integer()) r.min = std::clamp(v[0].get<int>(), -kValueFieldLimit, kValueFieldLimit);
                if (v[1].is_number_integer()) r.max = std::clamp(v[1].get<int>(), -kValueFieldLimit, kValueFieldLimit);
                if (r.min == 0 && r.max == 0) continue;
                const std::string id = TabletHelper::CurrentBonusId(it.key());
                if (id == it.key()) t->valueFilters[id] = r;
                else if (!id.empty()) t->valueFilters.try_emplace(id, r);  // the id's own entry wins
            }
        }
    }
}

inline nlohmann::json SerializeTypes(const std::vector<TypeConfig>& types) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& t : types) {
        nlohmann::json e;
        e["key"] = t.key;
        e["enabled"] = t.enabled;
        e["color"] = {t.color[0], t.color[1], t.color[2], t.color[3]};
        e["min_uses_left"] = t.minUsesLeft;
        e["min_matched_bonuses"] = t.minMatchedBonuses;
        e["min_required_bonuses"] = t.minRequiredBonuses;
        e["selected_bonus_ids"] = t.selectedBonusIds;
        e["required_bonus_ids"] = t.requiredBonusIds;
        nlohmann::json vf = nlohmann::json::object();
        for (const auto& kv : t.valueFilters)
            if (kv.second.min != 0 || kv.second.max != 0) vf[kv.first] = {kv.second.min, kv.second.max};
        e["value_filters"] = std::move(vf);
        arr.push_back(std::move(e));
    }
    return arr;
}

}  // namespace TabletHelperConfig
