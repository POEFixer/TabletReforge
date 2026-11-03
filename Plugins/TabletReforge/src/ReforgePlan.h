#pragma once
#include "TabletTypes.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace TabletReforge {
using TabletHelper::ClassifyFromText;
using TabletHelper::IsRealType;

// A Precursor Tablet: its metadata path lies under Metadata/Items/TowerAugment/ (every client
// language), or, when a host leaves the path empty, its English base type names a tablet ("Breach
// Tablet", "Precursor Tablet"). The plugin's own test: TabletTypes.h stays a byte-identical copy of
// Tablet Helper's (whose LooksLikeTablet wants "precursor tablet" in the base type).
inline bool LooksLikeTablet(std::string_view path, std::string_view baseType) {
    return TabletHelper::ContainsCI(path, "toweraugment") || TabletHelper::ContainsCI(baseType, "tablet");
}

struct ReforgeItem {
    uintptr_t address = 0;
    std::string path;
    std::string baseType;
    int rarity = 0, level = 0, x = 0, y = 0;
    bool identified = false, corrupted = false, sanctified = false;
    // The stack size the host reported: a currency stack that changed is a changed bag.
    int stack = 0;
    // The item's mods as TabletIdentity.h ModsSignature wrote them, when they were read (a tablet
    // whose mods the host answered); modsKnown false: not read (a non-tablet, or a refused read).
    bool modsKnown = false;
    std::string mods;
    bool operator==(const ReforgeItem&) const = default;
};
using ReforgeBatch = std::array<ReforgeItem, 3>;

inline std::string TabletCategory(const ReforgeItem& item) {
    return ClassifyFromText(item.path, item.baseType);
}

// Freeze the initial inventory: results are collected but never put back in the queue.
// The reforge groups tablets by their visible category and rarity. Internal metadata paths
// can differ between variants of the same category, so they are not valid grouping keys.
inline std::vector<ReforgeBatch> PlanReforge(std::vector<ReforgeItem> items) {
    std::sort(items.begin(), items.end(), [](const auto& a, const auto& b) {
        return std::tie(a.y, a.x, a.address) < std::tie(b.y, b.x, b.address);
    });
    std::map<std::pair<std::string, int>, std::vector<ReforgeItem>> groups;
    std::set<uintptr_t> seen;
    for (const auto& item : items) {
        if (!item.address || !seen.insert(item.address).second || item.corrupted || item.sanctified ||
            !item.identified || item.rarity < 1 || item.rarity > 2 ||
            !LooksLikeTablet(item.path, item.baseType)) continue;
        const std::string category = TabletCategory(item);
        if (!IsRealType(category)) continue;
        groups[{category, item.rarity}].push_back(item);
    }
    std::vector<ReforgeBatch> batches;
    for (const auto& [key, group] : groups) {
        (void)key;
        for (size_t i = 0; i + 2 < group.size(); i += 3)
            batches.push_back({group[i], group[i + 1], group[i + 2]});
    }
    return batches;
}
} // namespace TabletReforge
