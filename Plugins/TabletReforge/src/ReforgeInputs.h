#pragma once
// Which tablets the cycle may withdraw from the stash and reforge, failing closed. Pure (no host
// calls): tests/ReforgeInputsTests.cpp drives it.
//
// - A tablet is a reforge tablet when it is eligible (identified Magic or Rare of a known category,
//   not corrupted, not Sanctified by its own texts, its rarity ticked), not excluded this cycle (found
//   Sanctified by its tooltip or copied text, or a result of this cycle), its category ticked, its mods
//   read, with enough uses left and not kept by the category's keep filter.
// - A tablet in the bag is a reforge INPUT only when this cycle withdrew it from the stash after its
//   Sanctified check (or produced it): the host's reading of a bag tablet may not show the Sanctified
//   state (the SDK exposes no such flag; the marker lives in the tooltip and the copied text), so a
//   tablet that was in the bag at Start goes back to the stash first (ReturnsToStash) and is checked
//   like every stash tablet when it is withdrawn again.
// - The keep filter fails closed: a selected mod id the catalog does not know (saved by another
//   plugin version whose list named the mod otherwise, a hand-edited settings file) counts as present
//   on the tablet, so it can only keep tablets in the stash, never let one go (KeepRuleUnknownPresent).
// - It fails closed on the tablet's side too. A game patch that renames a mod (a new Mods.dat Id) leaves
//   the saved id known to the catalog, while the tablet now carries an Id that matches no keep mod: the
//   kept mod would read as absent and the tablet would go. So whenever the category has keep mods
//   selected, every explicit mod of the tablet must be one the category's catalog names
//   (UnplacedExplicitMod: its Id, or that Id without its tier digits, matches a bonus of the category).
//   One that is not keeps the tablet in the stash. When the game data of this plugin version has that
//   exact Id too (TabletModIds.generated.h: every tablet mod of the game, written by
//   tools/tablet_reforge_game_text/gen.py), it is a mod the keep card does not offer: one the game no
//   longer rolls, found on an old tablet (a Standard league stash). The tablet just stays, like a kept
//   one. When the game data does not have it (a patch renamed or added it, an empty Id), the plugin is
//   behind the game: the cycle stops with a line naming it (TabletModUnknown). The generator refuses a
//   prefix or suffix the game still rolls that no catalog names, and tests/ReforgeInputsTests.cpp
//   (LiveAffixesPlaced) places every one the game rolls in its tablet base's category catalog, so on the
//   game this version was built for neither case happens on a new tablet.
// - The keep filter is the rule the Keep filters card shows: at least Minimum matched of the selected
//   mods (KeepRuleAsShown). Tablet Helper's required pool and value ranges, which settings.json can
//   still carry (a copied or hand-edited file), are never applied: either would keep fewer tablets.
// - Right before a stash tablet is hovered, the tablet read again (fresh mods) must still qualify
//   (CheckBeforeHover): a kept reading can name another tablet that held the same memory before.
// - A tablet's mods count as read only when the reading can be right (ParseTabletMods): an identified
//   Magic tablet carries one or two explicit mods (a prefix, a suffix), a Rare one one to six. The
//   host answers every read (valid), and the explicit list is a value of the game version's memory
//   profile of its own (read unchecked on patch day until a profile is published for the new game):
//   a reading with the uses mod (implicit) but no explicit mod would otherwise make every keep mod
//   "absent" and let a tablet the user keeps go. Such a tablet is never withdrawn or reforged, and the
//   cycle stops with a line naming it (TabletModsUnreadable: one such reading means the reader is
//   wrong for every tablet).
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

// How many explicit mods (prefixes and suffixes) an identified tablet of `rarity` (the game's enum:
// 1 Magic, 2 Rare) can carry: Magic one or two, Rare one to six. Any other rarity, or an unidentified
// tablet, is never a reforge tablet (TabletEligibility.h): no bound applies.
inline constexpr size_t kMaxMagicExplicitMods = 2;
inline constexpr size_t kMaxRareExplicitMods = 6;
inline bool ExplicitModCountPlausible(int rarity, bool identified, size_t explicitMods) {
    if (!identified || (rarity != 1 && rarity != 2)) return true;
    return explicitMods >= 1 && explicitMods <= (rarity == 1 ? kMaxMagicExplicitMods : kMaxRareExplicitMods);
}

// One tablet's mods as the cycle trusts them (TabletScanner.h ParseWithMods over a read the host
// answered): an explicit mod count the tablet cannot have makes the mods unknown (modsRead false), so
// the keep filter keeps the tablet (KeepFilterKeeps) and it is never a reforge tablet (IsReforgeTablet).
inline TabletHelper::ParsedTablet ParseTabletMods(const std::string& path, const std::string& base,
                                                  const PluginSDK::ItemMods& mods) {
    TabletHelper::ParsedTablet parsed = TabletHelper::ParseWithMods(path, base, mods);
    if (!ExplicitModCountPlausible(mods.Rarity, mods.IsIdentified, mods.ExplicitMods.size())) parsed.modsRead = false;
    return parsed;
}

// The selected keep ids of `rule` the catalog does not know for `category`.
inline size_t UnknownKeepIds(const TypeConfig& rule, const std::string& category) {
    return static_cast<size_t>(std::count_if(rule.selectedBonusIds.begin(), rule.selectedBonusIds.end(),
        [&](const std::string& id) { return TabletHelper::FindBonus(category, id) == nullptr; }));
}

// The keep rule with every unknown selected id counted as present: in each pool (required, optional)
// its threshold (clamped as ConfigAccepts clamps it) is lowered by the pool's unknown ids, and a pool
// they satisfy alone imposes nothing (its ids are dropped). The result's selection is empty when the
// unknown ids satisfy the whole rule (`satisfied` true): the tablet stays.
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

// The first explicit mod of the tablet that no bonus of `category`'s catalog names: its Mods.dat Id as
// read ("" when the host gave none). Matched as the keep filter matches (BonusMatches over the Id and the
// Id without its tier digits), never by the stat key: a renamed mod keeps its stat. nullopt: every
// explicit mod is one the catalog names, so the keep filter can be evaluated.
inline bool ExplicitModPlaced(const std::string& id, const std::vector<TabletHelper::Bonus>& bonuses) {
    std::unordered_set<std::string> keys;
    TabletHelper::AddMatchKey(keys, id);
    return !keys.empty() && std::any_of(bonuses.begin(), bonuses.end(),
        [&](const TabletHelper::Bonus& bonus) { return TabletHelper::BonusMatches(bonus, keys); });
}
inline std::optional<std::string> UnplacedExplicitMod(const TabletHelper::ParsedTablet& parsed, const std::string& category) {
    const auto& bonuses = TabletHelper::GetBonusesFor(category);
    for (const auto& id : parsed.explicitIds)
        if (!ExplicitModPlaced(id, bonuses)) return id;
    return std::nullopt;
}

// The game data of this plugin version has a tablet mod with exactly this Mods.dat Id
// (TabletModIds.generated.h, sorted in byte order).
inline bool GameHasTabletMod(std::string_view id) {
    const auto& ids = GameTextData::kTabletModIds;
    return !id.empty() && std::binary_search(ids.begin(), ids.end(), id);
}

// The first explicit mod of the tablet that neither `category`'s catalog names (UnplacedExplicitMod)
// nor the game data of this version has (GameHasTabletMod): a mod a game patch renamed or added after
// this version, or one read without an Id. nullopt: every unplaced mod is one the game data has (a mod
// the keep card does not offer, which only keeps the tablet: KeepFilterKeeps), or there is none.
inline std::optional<std::string> UnknownExplicitMod(const TabletHelper::ParsedTablet& parsed, const std::string& category) {
    const auto& bonuses = TabletHelper::GetBonusesFor(category);
    for (const auto& id : parsed.explicitIds)
        if (!ExplicitModPlaced(id, bonuses) && !GameHasTabletMod(id)) return id;
    return std::nullopt;
}

// The keep rule as the Keep filters card shows it: every selected mod in one pool with its Minimum
// matched, no required pool and no value range (the card neither shows nor edits them).
inline TypeConfig KeepRuleAsShown(const TypeConfig& rule) {
    TypeConfig shown = rule;
    shown.requiredBonusIds.clear();
    shown.minRequiredBonuses = 1;
    shown.valueFilters.clear();
    return shown;
}

// The tablet stays in the stash by its category's keep filter: it carries enough of the selected mods
// (unknown ids counted as present), or its mods cannot be told (not read, none read, or one the
// catalog cannot name: UnplacedExplicitMod).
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

// The cycle may withdraw this tablet from the stash (ReadPage, its current category), or reforge it
// once it is a reforge input in the bag (IsReforgeInput).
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

// A tablet the cycle would look at (eligible, not excluded, its category ticked) whose mods the host
// read but that cannot be right (ParseTabletMods refused them: item.modsKnown, parsed->modsRead false).
// It stays in the stash whatever happens; the cycle stops on it, since the reader is then wrong for
// every tablet (a game version whose profile is not right yet).
inline bool TabletModsUnreadable(const ReforgeItem& item, const TabletHelper::ParsedTablet* parsed, uint8_t rarityMask,
                                 const std::vector<TypeConfig>& rules, const CycleExclusions& exclusions) {
    if (!item.modsKnown || !parsed || parsed->modsRead) return false;
    if (!EligibleTablet(item, rarityMask) || exclusions.Excluded(item)) return false;
    const std::string category = TabletCategory(item);
    const auto rule = std::find_if(rules.begin(), rules.end(), [&](const TypeConfig& t) { return t.key == category; });
    return rule != rules.end() && rule->enabled;
}

// A tablet the cycle would look at (eligible, not excluded, its category ticked) whose mods were read
// right, while its category has keep mods selected, and one of its explicit mods is neither one the
// category's catalog names nor one the game data of this version has (UnknownExplicitMod: a game patch
// renamed or added it). The keep filter cannot be evaluated: the tablet stays in the stash
// (KeepFilterKeeps), and the cycle stops on it with that mod's Id (the plugin is behind the game for
// every tablet carrying it). A mod the game data has but the catalog does not name (one no longer
// rolled, on an old tablet) only keeps the tablet: no stop. nullopt: no stop.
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

// ReadPage's last check before it hovers a stash tablet, on the tablet read again right then (fresh
// mods). The kept reading chose it; the fresh one must agree: Wait while the fresh read is refused (no
// input is sent), Skip when the tablet is excluded, of another category than the page's or no longer a
// reforge tablet (its keep filter keeps it, too few uses, ...): it stays in the stash. ModsUnreadable:
// its mods read cannot be right (TabletModsUnreadable); ModUnknown: a mod of it neither the catalog nor
// the game data of this version has while its category keeps mods (TabletModUnknown). Either way it
// stays and the cycle stops.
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

// A bag tablet the bench may take: withdrawn by this cycle after its Sanctified check, or produced by
// it (sessionInput), and still a reforge tablet.
inline bool IsReforgeInput(bool sessionInput, const ReforgeItem& item, const TabletHelper::ParsedTablet* parsed,
                           uint8_t rarityMask, const std::vector<TypeConfig>& rules, const CycleExclusions& exclusions) {
    return sessionInput && IsReforgeTablet(item, parsed, rarityMask, rules, exclusions);
}

// A bag tablet that goes back to the stash (before the scan, or to free space): every tablet that is
// not a reforge input of this cycle (at Start: every tablet of the bag).
inline bool ReturnsToStash(bool looksLikeTablet, bool reforgeInput) { return looksLikeTablet && !reforgeInput; }

} // namespace TabletReforge
