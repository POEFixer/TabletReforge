#pragma once

// Turning one tablet's modifiers into what the matcher needs: the type, the uses
// left and the set of mod identities with their rolled values. Pure functions
// over PluginSDK data (no host calls), so the tests can drive them directly.

#include "TabletTypes.h"
#include "../../../POEFixer/plugin_sdk/PluginSDK.h"

#include <cmath>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace TabletHelper {

struct ParsedTablet {
    std::string typeKey = TypeKeys::Unknown;
    int usesLeft = 0;
    bool modsRead = false;                              // false: type only (mods off or not read yet)
    std::unordered_set<std::string> matchKeys;          // normalised mod Id / stat key (+ tier-stripped)
    std::unordered_map<std::string, int> matchValues;   // same keys -> rounded first value
    std::vector<std::string> explicitIds;               // each explicit mod's Mods.dat Id as read ("" if none)
};

inline void AddMatchKey(std::unordered_set<std::string>& keys, const std::string& raw) {
    std::string n = NormalizeIdentifier(raw);
    if (n.empty()) return;
    std::string s = StripTrailingDigits(n);
    if (!s.empty() && s != n) keys.insert(std::move(s));
    keys.insert(std::move(n));
}

inline int RoundValue(float v) {
    if (!std::isfinite(v)) return 0;
    const double d = static_cast<double>(v);
    return static_cast<int>(std::lround(d < -1.0e9 ? -1.0e9 : (d > 1.0e9 ? 1.0e9 : d)));
}

inline void AddMatchValue(std::unordered_map<std::string, int>& vals, const std::string& raw, float value) {
    std::string n = NormalizeIdentifier(raw);
    if (n.empty()) return;
    const int iv = RoundValue(value);
    std::string s = StripTrailingDigits(n);
    if (!s.empty() && s != n) vals[std::move(s)] = iv;
    vals[std::move(n)] = iv;
}

// The implicit mod that gives a tablet its uses: its stat is
// tower_add_<mechanic>_to_X_maps, and its Mods.dat Id is TowerAdd<Mechanic>... on
// every tablet but the Conquerors uniques. Either one tells it.
inline bool GivesUses(const PluginSDK::Mod& m) {
    if (ContainsCI(m.Id, "toweradd")) return true;
    const std::string stat = NormalizeIdentifier(m.Name);
    return stat.starts_with("toweradd") && stat.ends_with("toxmaps");
}

// Type from the metadata path and the base type alone (no mods read).
inline ParsedTablet ParseTypeOnly(const std::string& path, const std::string& baseType) {
    ParsedTablet p;
    p.typeKey = ClassifyFromText(path, baseType);
    return p;
}

// Parse of a successful mod read: `mods.Valid` must be true.
inline ParsedTablet ParseWithMods(const std::string& path, const std::string& baseType,
                                  const PluginSDK::ItemMods& mods) {
    ParsedTablet p = ParseTypeOnly(path, baseType);
    p.modsRead = true;

    // Uses left = sum of the first value of the "adds N uses" implicit mods. Only the
    // implicit bucket counts: a unique tablet repeats the stat among its explicit mods.
    for (const auto& m : mods.ImplicitMods) {
        if (!GivesUses(m)) continue;
        const int v = RoundValue(m.Value0);
        if (v > 0 && v < 1000) p.usesLeft += v;
    }

    std::string implicitText;  // for the classification fallback
    auto addGroup = [&](const std::vector<PluginSDK::Mod>& g, bool implicit) {
        for (const auto& m : g) {
            AddMatchKey(p.matchKeys, m.Name);
            AddMatchKey(p.matchKeys, m.Id);
            AddMatchValue(p.matchValues, m.Name, m.Value0);
            AddMatchValue(p.matchValues, m.Id, m.Value0);
            if (implicit) {
                implicitText += ToLowerCopy(m.Id);
                implicitText += ' ';
                implicitText += ToLowerCopy(m.StatKey);
                implicitText += ' ';
            }
        }
    };
    addGroup(mods.ImplicitMods, true);
    addGroup(mods.ExplicitMods, false);
    for (const auto& m : mods.ExplicitMods) p.explicitIds.push_back(m.Id);
    addGroup(mods.EnchantMods, false);
    addGroup(mods.HellscapeMods, false);
    addGroup(mods.CrucibleMods, false);

    if (p.typeKey == std::string_view(TypeKeys::Unknown)) p.typeKey = ClassifyFromModText(implicitText);
    return p;
}

}  // namespace TabletHelper
