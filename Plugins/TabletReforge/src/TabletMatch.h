#pragma once

// Whether a tablet meets one rule, and which of the rule's bonuses it carries.
// Tablet Helper and Tablet Reforge keep identical copies of this file: change both.
//
// A rule accepts the tablet when the tablet has enough uses left and either the
// rule selects no bonuses or enough of its selected bonuses are present, each
// inside its roll limit. A tablet whose modifiers have not been read yet meets
// only a rule without filters: the read may withdraw a match.

#include "TabletBonusCatalog.h"
#include "TabletRules.h"
#include "TabletScanner.h"
#include "TabletTypes.h"

#include <string>
#include <utility>
#include <vector>

namespace TabletHelper {

inline bool HasFilters(const TabletHelperConfig::TypeConfig& c) {
    return c.minUsesLeft > 0 || !c.selectedBonusIds.empty();
}

inline bool IsRequired(const TabletHelperConfig::TypeConfig& c, const std::string& id) {
    for (const auto& r : c.requiredBonusIds)
        if (r == id) return true;
    return false;
}

// The rolled value lies inside the bonus's limit. True without a limit; false when the
// tablet has no value for the bonus.
inline bool BonusValueOk(const TabletHelperConfig::TypeConfig& c, const Bonus& b, const ParsedTablet& t) {
    const auto fit = c.valueFilters.find(b.Id);
    if (fit == c.valueFilters.end()) return true;
    const auto& r = fit->second;
    if (r.min == 0 && r.max == 0) return true;

    auto vit = t.matchValues.find(b.NormId);
    if (vit == t.matchValues.end() && !b.NormIdStripped.empty()) vit = t.matchValues.find(b.NormIdStripped);
    if (vit == t.matchValues.end()) return false;
    const int val = vit->second;
    if (r.min != 0 && val < r.min) return false;
    if (r.max != 0 && val > r.max) return false;
    return true;
}

inline bool ConfigAccepts(const TabletHelperConfig::TypeConfig& c, const ParsedTablet& t, bool readMods,
                          const std::string& bonusScope, std::vector<const Bonus*>* matchedOut) {
    if (!readMods) return true;               // type-only mode: filters are ignored
    if (!t.modsRead) return !HasFilters(c);   // not read yet: only a filter-free rule can answer
    if (t.usesLeft < c.minUsesLeft) return false;
    if (c.selectedBonusIds.empty()) return true;

    // Required and optional pools; an empty pool imposes no condition.
    std::vector<const Bonus*> reqMatched, optMatched;
    int reqTotal = 0, optTotal = 0;
    for (const auto& id : c.selectedBonusIds) {
        const bool req = IsRequired(c, id);
        (req ? reqTotal : optTotal) += 1;
        const Bonus* b = FindBonus(bonusScope, id);
        if (b && BonusMatches(*b, t.matchKeys) && BonusValueOk(c, *b, t)) (req ? reqMatched : optMatched).push_back(b);
    }
    // Each threshold is clamped to its pool, so a stale threshold cannot make a rule
    // impossible. An id the list does not have still counts in its pool and is never
    // matched: a caller that loads rules deals with those first.
    auto enough = [](int have, int total, int want) {
        if (total <= 0) return true;
        int need = want > total ? total : want;
        if (need < 1) need = 1;
        return have >= need;
    };
    if (!enough(static_cast<int>(reqMatched.size()), reqTotal, c.minRequiredBonuses)) return false;
    if (!enough(static_cast<int>(optMatched.size()), optTotal, c.minMatchedBonuses)) return false;

    if (matchedOut) {
        reqMatched.insert(reqMatched.end(), optMatched.begin(), optMatched.end());
        *matchedOut = std::move(reqMatched);
    }
    return true;
}

}  // namespace TabletHelper
