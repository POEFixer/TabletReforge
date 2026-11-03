#pragma once
#include "ReforgePlan.h"

#include <string>
#include <vector>

namespace TabletReforge {
// The same item as far as the bag can tell. POEFixer can rebuild item objects while rescanning:
// runtime addresses and grid coordinates are transient; base/path, the item properties and the
// stack size are stable, and so are the mods (compared when both readings have them: a reading the
// host refused this scan is not taken as a change).
inline bool SameTabletProperties(const ReforgeItem& a, const ReforgeItem& b) {
    return a.path == b.path && a.baseType == b.baseType && a.rarity == b.rarity &&
        a.level == b.level && a.identified == b.identified &&
        a.corrupted == b.corrupted && a.sanctified == b.sanctified && a.stack == b.stack &&
        (!a.modsKnown || !b.modsKnown || a.mods == b.mods);
}

// The same tablet, proven: the same properties and both readings carry the same mods. What a
// withdrawal or a bench transfer must receive or lose (never merely a tablet of the same kind).
inline bool SameIdentity(const ReforgeItem& a, const ReforgeItem& b) {
    return a.modsKnown && b.modsKnown && SameTabletProperties(a, b);
}

// One tablet's identity apart from where it lies: what the cycle remembers of a tablet it found
// Sanctified or produced itself, so the same tablet is recognized at another address (moved between
// the bag and the stash). Empty when its mods were not read: such an item is never remembered and
// never matches a remembered one.
inline std::string Fingerprint(const ReforgeItem& item) {
    if (!item.modsKnown) return {};
    std::string out;
    out.reserve(item.path.size() + item.baseType.size() + item.mods.size() + 32);
    out += item.path; out += '\x1f';
    out += item.baseType; out += '\x1f';
    out += std::to_string(item.rarity); out += '\x1f';
    out += std::to_string(item.level); out += '\x1f';
    out += item.identified ? '1' : '0';
    out += item.corrupted ? '1' : '0';
    out += '\x1f';
    out += std::to_string(item.stack); out += '\x1f';
    out += item.mods;
    return out;
}

inline bool SameBagContents(const std::map<uintptr_t, ReforgeItem>& a,
                            const std::map<uintptr_t, ReforgeItem>& b) {
    if (a.size() != b.size()) return false;
    bool sameAddresses = true;
    for (const auto& [address, item] : a) {
        const auto found = b.find(address);
        if (found == b.end() || !SameTabletProperties(item, found->second)) {
            sameAddresses = false; break;
        }
    }
    if (sameAddresses) return true;
    std::vector<const ReforgeItem*> unmatched;
    unmatched.reserve(b.size());
    for (const auto& [address, item] : b) { (void)address; unmatched.push_back(&item); }
    for (const auto& [address, item] : a) {
        (void)address;
        const auto found = std::find_if(unmatched.begin(), unmatched.end(),
            [&](const ReforgeItem* other) { return SameTabletProperties(item, *other); });
        if (found == unmatched.end()) return false;
        unmatched.erase(found);
    }
    return unmatched.empty();
}

// The tablets one cycle never uses as a reforge input, recognized by Fingerprint wherever they lie:
// the ones found Sanctified by any source (path, base type or mod marker, the hovered tooltip, the
// copied item text), whose marker the bag's own reading may not show, and the results the cycle
// produced (a result the game returned identified would otherwise be reforged again in the same
// cycle). A tablet whose mods were not read cannot be remembered; the cycle never chooses such a
// tablet anyway (ReforgeCandidate needs its mods).
class CycleExclusions {
public:
    bool AddSanctified(const ReforgeItem& item) { return Add(sanctified_, item); }
    bool AddResult(const ReforgeItem& item) { return Add(results_, item); }
    bool IsSanctified(const ReforgeItem& item) const { return Has(sanctified_, item); }
    bool IsResult(const ReforgeItem& item) const { return Has(results_, item); }
    bool Excluded(const ReforgeItem& item) const { return IsSanctified(item) || IsResult(item); }
    void Clear() { sanctified_.clear(); results_.clear(); }
    size_t SanctifiedCount() const { return sanctified_.size(); }
    size_t ResultCount() const { return results_.size(); }

private:
    static bool Add(std::vector<std::string>& set, const ReforgeItem& item) {
        std::string print = Fingerprint(item);
        if (print.empty()) return false;
        if (std::find(set.begin(), set.end(), print) == set.end()) set.push_back(std::move(print));
        return true;
    }
    static bool Has(const std::vector<std::string>& set, const ReforgeItem& item) {
        const std::string print = Fingerprint(item);
        return !print.empty() && std::find(set.begin(), set.end(), print) != set.end();
    }
    std::vector<std::string> sanctified_, results_;
};

// The reading can tell `item` from every tablet like it: no tablet of the reading with the same
// properties lacks its mods. A reading that cannot is no evidence of which of them moved.
inline bool ReadingCanProve(const std::map<uintptr_t, ReforgeItem>& bag, const ReforgeItem& item) {
    return std::none_of(bag.begin(), bag.end(), [&](const auto& entry) {
        return !entry.second.modsKnown && LooksLikeTablet(entry.second.path, entry.second.baseType) &&
            SameTabletProperties(entry.second, item);
    });
}
} // namespace TabletReforge
