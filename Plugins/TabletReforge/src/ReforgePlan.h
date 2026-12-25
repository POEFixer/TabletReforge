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
using TabletHelper::LooksLikeTablet;

struct ReforgeItem {
    uintptr_t address = 0;
    std::string path;
    std::string baseType;
    int rarity = 0, level = 0, x = 0, y = 0;
    bool identified = false, corrupted = false, sanctified = false;
    // As the host reported it: a currency stack that changed is a changed bag.
    int stack = 0;
    // TabletIdentity.h ModsSignature. modsKnown false: the mods were not read (a non-tablet, or a refused
    // read).
    bool modsKnown = false;
    std::string mods;
    bool operator==(const ReforgeItem&) const = default;
};
using ReforgeBatch = std::array<ReforgeItem, 3>;

inline std::string TabletCategory(const ReforgeItem& item) {
    return ClassifyFromText(item.path, item.baseType);
}

// The trios of one visible category and rarity, in bag order; what is left over stays in the bag. Metadata
// paths differ between variants of one category, so they are no grouping key. A bench pass plans once: its
// results never join its own plan.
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
