#pragma once
// Which tablets the cycle may withdraw from the stash and reforge, failing closed. Pure (no host calls):
// tests/ReforgeInputsTests.cpp drives it.
// - A tablet in the bag is a reforge INPUT only when this cycle withdrew it after its Sanctified check, or
//   produced it: the host's reading may not show the Sanctified state (the SDK has no such flag; the marker
//   lives in the tooltip and the copied text). A tablet that was in the bag at Start goes back to the stash
//   first (ReturnsToStash) and is checked when it is withdrawn again.
// - A selected keep id the catalog does not know (saved by another plugin version, a hand-edited file) counts
//   as present on every tablet (KeepRuleUnknownPresent).
// - A game patch that renames a mod leaves the saved keep id known to the catalog while the tablet carries a
//   new Id: the kept mod would read as absent. So while a category has keep mods, a tablet with an explicit
//   mod its catalog cannot name stays (UnplacedExplicitMod). When the game data of this version has that
//   exact Id (TabletModIds.generated.h, written by tools/tablet_reforge_game_text/gen.py), it is a mod the
//   keep card does not offer because the game no longer rolls it, found on an old tablet: the tablet just
//   stays. When it has not, the plugin is behind the game and the cycle stops with the mod's Id
//   (TabletModUnknown). The generator and the test LiveAffixesPlaced keep both cases off tablets newly rolled
//   by the game this version was built for.
// - Only the rule the Keep filters card shows applies (KeepRuleAsShown). Tablet Helper's required pool and
//   value ranges, which settings.json can still carry, would keep fewer tablets.
// - An identified tablet read with its uses mod (implicit) but no explicit mod would make every keep mod
//   absent. The explicit list is a value of its own in the game version's memory profile, unverified on a
//   patch day until a profile for the new build is published. So an explicit mod count the rarity cannot have
//   means the mods are unknown (ParseTabletMods): the tablet stays, and the cycle stops
//   (TabletModsUnreadable) because the reader is then wrong for every tablet.
#include "InventoryContents.h"
#include "TabletEligibility.h"
#include "TabletMatch.h"
#include "TabletModIds.generated.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace TabletReforge {
using TabletHelperConfig::TypeConfig;

// How many explicit mods an identified tablet can carry (rarity is the game's enum: 1 Magic, 2 Rare). Any
// other rarity and an unidentified tablet are never reforge tablets (TabletEligibility.h), so no bound
// applies.
inline constexpr size_t kMaxMagicExplicitMods = 2;
inline constexpr size_t kMaxRareExplicitMods = 6;
inline bool ExplicitModCountPlausible(int rarity, bool identified, size_t explicitMods) {
    if (!identified || (rarity != 1 && rarity != 2)) return true;
    return explicitMods >= 1 && explicitMods <= (rarity == 1 ? kMaxMagicExplicitMods : kMaxRareExplicitMods);
}

// One tablet's mods as the cycle trusts them: an explicit mod count it cannot have makes them unknown
// (modsRead false), and it is never a reforge tablet.
inline TabletHelper::ParsedTablet ParseTabletMods(const std::string& path, const std::string& base,
                                                  const PluginSDK::ItemMods& mods) {
    TabletHelper::ParsedTablet parsed = TabletHelper::ParseWithMods(path, base, mods);
    if (!ExplicitModCountPlausible(mods.Rarity, mods.IsIdentified, mods.ExplicitMods.size())) parsed.modsRead = false;
    return parsed;
}

// How many selected keep ids of `rule` the catalog does not know for `category`.
inline size_t UnknownKeepIds(const TypeConfig& rule, const std::string& category) {
    return static_cast<size_t>(std::count_if(rule.selectedBonusIds.begin(), rule.selectedBonusIds.end(),
        [&](const std::string& id) { return TabletHelper::FindBonus(category, id) == nullptr; }));
}

// The keep rule with every unknown selected id counted as present: each pool's threshold (clamped as
// ConfigAccepts clamps it) is lowered by its unknown ids, and a pool they satisfy alone is dropped.
// `satisfied`: they satisfy the whole rule, so the tablet stays.
inline TypeConfig KeepRuleUnknownPresent(const TypeConfig& rule, const std::string& category, bool* satisfied = nullptr) {
    TypeConfig out = rule;
    out.selectedBonusIds.clear();
    out.requiredBonusIds.clear();
    std::vector<std::string> known[2];
    int unknown[2] = {0, 0}, total[2] = {0, 0};
    for (const auto& id : rule.selectedBonusIds) {
        const int pool = TabletHelper::IsRequired(rule, id) ? 0 : 1;
        ++total[pool];
        if (TabletHelper::FindBonus(category, id)) known[pool].push_back(id);
        else ++unknown[pool];
    }
    const int threshold[2] = {rule.minRequiredBonuses, rule.minMatchedBonuses};
    int lowered[2] = {1, 1};
    bool anyPool = false;
    for (int pool = 0; pool < 2; ++pool) {
        if (total[pool] == 0) continue;
        const int need = (std::max)(1, (std::min)(threshold[pool], total[pool]));
        const int left = need - unknown[pool];
        if (left <= 0) continue;   // satisfied by the unknown ids alone
        anyPool = true;
        lowered[pool] = left;
        for (const auto& id : known[pool]) {
            out.selectedBonusIds.push_back(id);
            if (pool == 0) out.requiredBonusIds.push_back(id);
        }
    }
    out.minRequiredBonuses = lowered[0];
    out.minMatchedBonuses = lowered[1];
    if (satisfied) *satisfied = !rule.selectedBonusIds.empty() && !anyPool;
    return out;
}

// A bonus of the catalog names this Mods.dat Id. Matched as the keep filter matches (the Id, and the Id
// without its tier digits), never by the stat key: a renamed mod keeps its stat.
inline bool ExplicitModPlaced(const std::string& id, const std::vector<TabletHelper::Bonus>& bonuses) {
    std::unordered_set<std::string> keys;
    TabletHelper::AddMatchKey(keys, id);
    return !keys.empty() && std::any_of(bonuses.begin(), bonuses.end(),
        [&](const TabletHelper::Bonus& bonus) { return TabletHelper::BonusMatches(bonus, keys); });
}
// The first explicit mod no bonus of `category`'s catalog names, by its Id as read ("" when the host gave
// none).
inline std::optional<std::string> UnplacedExplicitMod(const TabletHelper::ParsedTablet& parsed, const std::string& category) {
    const auto& bonuses = TabletHelper::GetBonusesFor(category);
    for (const auto& id : parsed.explicitIds)
        if (!ExplicitModPlaced(id, bonuses)) return id;
    return std::nullopt;
}

// The game data of this version has a tablet mod with exactly this Id (the generated list is sorted in byte
// order).
inline bool GameHasTabletMod(std::string_view id) {
    const auto& ids = GameTextData::kTabletModIds;
    return !id.empty() && std::binary_search(ids.begin(), ids.end(), id);
}

// The first explicit mod that neither `category`'s catalog names nor the game data of this version has: a mod
// a later game patch renamed or added, or one read without an Id.
inline std::optional<std::string> UnknownExplicitMod(const TabletHelper::ParsedTablet& parsed, const std::string& category) {
    const auto& bonuses = TabletHelper::GetBonusesFor(category);
    for (const auto& id : parsed.explicitIds)
        if (!ExplicitModPlaced(id, bonuses) && !GameHasTabletMod(id)) return id;
    return std::nullopt;
}

// The keep rule as the Keep filters card shows it: every selected mod in one pool with its Minimum matched.
inline TypeConfig KeepRuleAsShown(const TypeConfig& rule) {
    TypeConfig shown = rule;
    shown.requiredBonusIds.clear();
    shown.minRequiredBonuses = 1;
    shown.valueFilters.clear();
    return shown;
}

// The tablet stays in the stash by its category's keep filter: it carries enough of the selected mods, or its
// mods cannot be told (none read, or one the catalog cannot name).
inline bool KeepFilterKeeps(const TypeConfig& rule, const TabletHelper::ParsedTablet& parsed, const std::string& category) {
    if (rule.selectedBonusIds.empty()) return false;
    if (!parsed.modsRead || parsed.matchKeys.empty()) return true;
    if (UnplacedExplicitMod(parsed, category)) return true;
    bool satisfied = false;
    TypeConfig adjusted = KeepRuleUnknownPresent(KeepRuleAsShown(rule), category, &satisfied);
    if (satisfied) return true;
    adjusted.minUsesLeft = 0;
    return TabletHelper::ConfigAccepts(adjusted, parsed, true, category, nullptr);
}

// The cycle may withdraw this tablet from the stash, or reforge it once it is a reforge input in the bag
// (IsReforgeInput).
inline bool IsReforgeTablet(const ReforgeItem& item, const TabletHelper::ParsedTablet* parsed, uint8_t rarityMask,
                            const std::vector<TypeConfig>& rules, const CycleExclusions& exclusions) {
    if (!EligibleTablet(item, rarityMask) || exclusions.Excluded(item)) return false;
    const std::string category = TabletCategory(item);
    const auto rule = std::find_if(rules.begin(), rules.end(), [&](const TypeConfig& t) { return t.key == category; });
    if (rule == rules.end() || !rule->enabled) return false;
    if (!parsed || !parsed->modsRead) return false;   // fail closed: the uses and mods are unknown
    if (rule->minUsesLeft > 0 && parsed->usesLeft < rule->minUsesLeft) return false;
    return !KeepFilterKeeps(*rule, *parsed, category);
}

// A tablet the cycle would look at (eligible, not excluded, its category ticked) whose mods the host read but
// ParseTabletMods refused (modsKnown true, modsRead false). The cycle stops on it.
inline bool TabletModsUnreadable(const ReforgeItem& item, const TabletHelper::ParsedTablet* parsed, uint8_t rarityMask,
                                 const std::vector<TypeConfig>& rules, const CycleExclusions& exclusions) {
    if (!item.modsKnown || !parsed || parsed->modsRead) return false;
    if (!EligibleTablet(item, rarityMask) || exclusions.Excluded(item)) return false;
    const std::string category = TabletCategory(item);
    const auto rule = std::find_if(rules.begin(), rules.end(), [&](const TypeConfig& t) { return t.key == category; });
    return rule != rules.end() && rule->enabled;
}

// The Id of the mod that stops the cycle, nullopt for none: on a tablet the cycle would look at, its mods
// read right and its category keeping mods, a mod that neither the catalog nor the game data knows
// (UnknownExplicitMod). The keep filter cannot be evaluated for any tablet carrying it. A mod only the game
// data knows keeps the tablet without a stop.
inline std::optional<std::string> TabletModUnknown(const ReforgeItem& item, const TabletHelper::ParsedTablet* parsed,
                                                   uint8_t rarityMask, const std::vector<TypeConfig>& rules,
                                                   const CycleExclusions& exclusions) {
    if (!item.modsKnown || !parsed || !parsed->modsRead) return std::nullopt;
    if (!EligibleTablet(item, rarityMask) || exclusions.Excluded(item)) return std::nullopt;
    const std::string category = TabletCategory(item);
    const auto rule = std::find_if(rules.begin(), rules.end(), [&](const TypeConfig& t) { return t.key == category; });
    if (rule == rules.end() || !rule->enabled || rule->selectedBonusIds.empty()) return std::nullopt;
    return UnknownExplicitMod(*parsed, category);
}

// ReadPage's last check before it hovers a stash tablet, on the tablet read again right then: the kept
// reading that chose it can be another tablet's that held the same memory. Wait: the fresh read was refused.
// Skip: the tablet stays in the stash. ModsUnreadable, ModUnknown: it stays and the cycle stops.
enum class HoverCheck { Hover, Wait, Skip, ModsUnreadable, ModUnknown };
inline HoverCheck CheckBeforeHover(const ReforgeItem& fresh, const TabletHelper::ParsedTablet* parsed,
                                   const std::string& pageCategory, uint8_t rarityMask,
                                   const std::vector<TypeConfig>& rules, const CycleExclusions& exclusions) {
    if (!fresh.modsKnown) return HoverCheck::Wait;
    if (exclusions.Excluded(fresh) || TabletCategory(fresh) != pageCategory) return HoverCheck::Skip;
    if (TabletModsUnreadable(fresh, parsed, rarityMask, rules, exclusions)) return HoverCheck::ModsUnreadable;
    if (TabletModUnknown(fresh, parsed, rarityMask, rules, exclusions)) return HoverCheck::ModUnknown;
    if (!IsReforgeTablet(fresh, parsed, rarityMask, rules, exclusions)) return HoverCheck::Skip;
    return HoverCheck::Hover;
}

// A bag tablet the bench may take. sessionInput: this cycle withdrew it after its Sanctified check, or
// produced it.
inline bool IsReforgeInput(bool sessionInput, const ReforgeItem& item, const TabletHelper::ParsedTablet* parsed,
                           uint8_t rarityMask, const std::vector<TypeConfig>& rules, const CycleExclusions& exclusions) {
    return sessionInput && IsReforgeTablet(item, parsed, rarityMask, rules, exclusions);
}

// Where one reading of the bag holds a tablet the bench pass planned (nullptr: nowhere): at its address, else
// in its cell, else anywhere (the host can rebuild an item at another address). The cycle's exclusions are
// not asked again: they know a tablet by its mods alone, so a result that rolled exactly like a tablet still
// planned would take that one out of the plan. Away from its address a tablet is known only by its mods: a
// reading without them is not it.
inline const ReforgeItem* FindPlannedTablet(const std::map<uintptr_t, ReforgeItem>& bag, const ReforgeItem& planned) {
    const auto at = bag.find(planned.address);
    if (at != bag.end() && SameTabletProperties(at->second, planned)) return &at->second;
    const ReforgeItem* found = nullptr;
    for (const auto& [address, item] : bag) {
        (void)address;
        if (!SameIdentity(item, planned)) continue;
        if (item.x == planned.x && item.y == planned.y) return &item;
        if (!found) found = &item;
    }
    return found;
}

// A bag tablet that goes back to the stash: every one that is no reforge input of this cycle (at Start: all
// of them).
inline bool ReturnsToStash(bool looksLikeTablet, bool reforgeInput) { return looksLikeTablet && !reforgeInput; }

} // namespace TabletReforge
