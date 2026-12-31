#pragma once
// The relic mode ("relics in the bag"): which relics may be used, which three go together, and when the
// bench's Reforge button may be pressed. Pure rules, failing closed: a relic is used only when everything
// about it was read and is known. tests/RelicReforgeTests.cpp drives them, tests/relic_mutations.py breaks
// them one at a time.
//
// What the game itself says (its code and memory, client 1.0.0.2; the same code stands once in the client of
// 2026-12-30):
// - The bench is two inventories of the character: the input, 6x4 cells shown as three slots of 2x4, and the
//   output, 2x4. So a relic wider than two cells (Tapestry, Incense) has no slot.
// - After every change of the input the client judges the three items itself: three identified items of one
//   base and one rarity, none corrupted, and an empty output. The result switches the Reforge button on or
//   off (kButtonEnabledBit), and a press is sent only while the button is on.
#include "InventoryContents.h"
#include "RelicMods.generated.h"
#include "TabletIdentity.h"   // PluginSDK.h

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace TabletReforge {
using RelicData::kRelicBases;
using RelicData::kRelicFilters;
using RelicData::kRelicMods;

enum class CycleKind { Tablets, BagRelics };
// What follows a pass of the bench without another trio. A relic run never touches the stash.
enum class PassEnd { ReturnToStash, Finish };
inline PassEnd EndOfPass(CycleKind kind) { return kind == CycleKind::Tablets ? PassEnd::ReturnToStash : PassEnd::Finish; }

// The first host a plugin can tell apart that reports a mirrored item (InventoryService::HasAllModValues).
inline constexpr int kRelicHostVersion = 438;

// The bench's inventories, by the client's own ids (it numbers its inventories in the order of the table
// Inventories, leaving some rows out: rows ThreeToOneInput and ThreeToOneOutput). Read in client snapshots of
// 0.5.5 and 1.0. When a patch moves the rows, the generator refuses (relics.py BENCH_ROWS): read the ids again.
inline constexpr int kBenchInputInventoryId = 72, kBenchOutputInventoryId = 70;
inline constexpr int kBenchInputWidth = 6, kBenchInputHeight = 4;
inline constexpr int kBenchSlotWidth = 2, kBenchSlotHeight = 4;   // one input slot, and the whole output
// UiElement::Flags: the element is enabled (tools/plugin_private_offsets checks the bit against the game).
inline constexpr uint32_t kButtonEnabledBit = 0x0D;

inline bool EqualsAsciiCI(std::string_view a, std::string_view b) {
    return a.size() == b.size() && TabletHelper::ToLowerCopy(a) == TabletHelper::ToLowerCopy(b);
}
// Any item of the relic folder, the ones this mode never uses included.
inline bool LooksLikeRelic(std::string_view path) { return TabletHelper::ContainsCI(path, "metadata/items/relics/"); }
// The index into kRelicBases, -1 for anything else. By the whole path: the names are localized, and three
// other relics share one name.
inline int RelicBaseIndex(std::string_view path) {
    for (size_t i = 0; i < kRelicBases.size(); ++i)
        if (EqualsAsciiCI(path, kRelicBases[i].path)) return static_cast<int>(i);
    return -1;
}
inline bool BenchTakesBase(size_t base) {
    return base < kRelicBases.size() && kRelicBases[base].width <= kBenchSlotWidth &&
        kRelicBases[base].height <= kBenchSlotHeight;
}
// The settings' name of a base: its size, "1x2".
inline std::string RelicBaseKey(size_t base) {
    return std::to_string(kRelicBases[base].width) + "x" + std::to_string(kRelicBases[base].height);
}

// The filter a relic modifier belongs to, by its Mods Id; -1: this version's game data does not have it.
inline int RelicFilterOfMod(std::string_view modId) {
    const auto at = std::lower_bound(kRelicMods.begin(), kRelicMods.end(), modId,
        [](const RelicData::RelicMod& mod, std::string_view id) { return mod.id < id; });
    return at != kRelicMods.end() && at->id == modId ? static_cast<int>(at->filter) : -1;
}
inline int RelicFilterIndex(std::string_view filterId) {
    for (size_t i = 0; i < kRelicFilters.size(); ++i)
        if (kRelicFilters[i].id == filterId) return static_cast<int>(i);
    return -1;
}

// What the player chose. A new install uses no kind.
struct RelicRules {
    std::array<bool, kRelicBases.size()> kinds{};
    std::vector<std::string> keep;   // filter ids; one this version does not know counts as present
    int minMatched = 1;              // how many of them keep a relic (1..kMaxRelicAffixes)
    bool operator==(const RelicRules&) const = default;
};
inline constexpr int kMaxRelicAffixes = 2;   // a Magic relic: one prefix, one suffix
inline bool AnyRelicKind(const RelicRules& rules) {
    for (size_t i = 0; i < rules.kinds.size(); ++i) if (rules.kinds[i] && BenchTakesBase(i)) return true;
    return false;
}

// What a mods read says of a relic beyond ReforgeItem.
struct RelicReading {
    bool read = false;       // the host read the mods
    bool mirrored = false;
    std::vector<std::string> affixes;   // the explicit mods' Mods Ids
    size_t otherMods = 0;    // implicit, enchanted, ...: an ordinary relic has none
};
inline RelicReading ReadRelic(const PluginSDK::ItemMods& mods) {
    RelicReading out;
    out.read = mods.Valid;
    out.mirrored = mods.IsMirrored;
    for (const auto& mod : mods.ExplicitMods) out.affixes.push_back(mod.Id);
    out.otherMods = mods.ImplicitMods.size() + mods.EnchantMods.size() + mods.HellscapeMods.size() +
        mods.CrucibleMods.size();
    return out;
}

// Use: the relic may be reforged. Everything else keeps it, by the first reason that holds.
enum class RelicUse {
    Use, NotARelic, TooWide, KindOff, Unreadable, Unidentified, NotMagic, Corrupted, Mirrored, Sanctified,
    UnknownMod, Filtered, Excluded
};
inline bool KeptByRelicFilter(const RelicRules& rules, const std::vector<std::string>& affixes) {
    if (rules.keep.empty()) return false;
    int matched = 0;
    for (const auto& wanted : rules.keep) {
        const int filter = RelicFilterIndex(wanted);
        if (filter < 0 || std::any_of(affixes.begin(), affixes.end(),
                [&](const std::string& id) { return RelicFilterOfMod(id) == filter; })) ++matched;
    }
    return matched >= std::clamp(rules.minMatched, 1, (std::min)(kMaxRelicAffixes, static_cast<int>(rules.keep.size())));
}
inline RelicUse JudgeRelic(const ReforgeItem& item, const RelicReading* reading, const RelicRules& rules,
                           const CycleExclusions& exclusions) {
    const int base = RelicBaseIndex(item.path);
    if (!item.address || base < 0) return RelicUse::NotARelic;
    if (!BenchTakesBase(static_cast<size_t>(base))) return RelicUse::TooWide;
    if (!rules.kinds[static_cast<size_t>(base)]) return RelicUse::KindOff;
    if (!item.modsKnown || !reading || !reading->read) return RelicUse::Unreadable;
    if (!item.identified) return RelicUse::Unidentified;
    if (item.rarity != 1) return RelicUse::NotMagic;
    if (item.corrupted) return RelicUse::Corrupted;
    if (reading->mirrored) return RelicUse::Mirrored;
    if (item.sanctified) return RelicUse::Sanctified;
    // An identified Magic relic shows one prefix, one suffix, or both. Anything else was not read right.
    if (reading->affixes.empty() || reading->affixes.size() > kMaxRelicAffixes) return RelicUse::Unreadable;
    int prefixes = 0;
    for (const auto& id : reading->affixes) {
        const int filter = RelicFilterOfMod(id);
        if (filter < 0) return RelicUse::UnknownMod;
        if (kRelicFilters[static_cast<size_t>(filter)].prefix) ++prefixes;
    }
    if (reading->otherMods != 0) return RelicUse::UnknownMod;
    if (reading->affixes.size() == 2 && prefixes != 1) return RelicUse::Unreadable;
    if (KeptByRelicFilter(rules, reading->affixes)) return RelicUse::Filtered;
    if (exclusions.Excluded(item)) return RelicUse::Excluded;
    return RelicUse::Use;
}

// The bag's relics as Start judged them, for the status line.
struct RelicTally {
    int usable = 0, filtered = 0, unidentified = 0, unknownMod = 0, unreadable = 0, other = 0;
    void Count(RelicUse use) {
        switch (use) {
            case RelicUse::Use: ++usable; break;
            case RelicUse::Filtered: ++filtered; break;
            case RelicUse::Unidentified: ++unidentified; break;
            case RelicUse::UnknownMod: ++unknownMod; break;
            case RelicUse::Unreadable: ++unreadable; break;
            case RelicUse::NotARelic: break;
            default: ++other; break;
        }
    }
};

// The trios among relics that may all be used: three of the same base and rarity, in bag order. What is left
// over stays in the bag.
inline std::vector<ReforgeBatch> PlanRelics(std::vector<ReforgeItem> items) {
    std::sort(items.begin(), items.end(), [](const auto& a, const auto& b) {
        return std::tie(a.y, a.x, a.address) < std::tie(b.y, b.x, b.address);
    });
    std::map<std::pair<int, int>, std::vector<ReforgeItem>> groups;
    std::set<uintptr_t> seen;
    for (const auto& item : items) {
        const int base = RelicBaseIndex(item.path);
        if (base < 0 || !item.address || !seen.insert(item.address).second) continue;
        groups[{base, item.rarity}].push_back(item);
    }
    std::vector<ReforgeBatch> trios;
    for (const auto& entry : groups)
        for (size_t i = 0; i + 2 < entry.second.size(); i += 3)
            trios.push_back({entry.second[i], entry.second[i + 1], entry.second[i + 2]});
    return trios;
}

// The item the bench gave back for `trio`: a relic of the same base, still Magic and not corrupted.
inline bool IsRelicResult(const ReforgeItem& result, const ReforgeBatch& trio) {
    return RelicBaseIndex(result.path) >= 0 && RelicBaseIndex(result.path) == RelicBaseIndex(trio[0].path) &&
        result.rarity == trio[0].rarity && !result.corrupted;
}

// Whether the bag has room for an item of w x h cells: asked before the press, which cannot be undone.
struct BagRect { int x = 0, y = 0, w = 0, h = 0; };
inline bool BagHasRoom(int columns, int rows, const std::vector<BagRect>& items, int w, int h) {
    if (columns <= 0 || rows <= 0 || columns > 64 || rows > 64 || w <= 0 || h <= 0) return false;
    std::vector<bool> taken(static_cast<size_t>(columns * rows), false);
    for (const auto& item : items)
        for (int y = (std::max)(item.y, 0); y < (std::min)(item.y + (std::max)(item.h, 1), rows); ++y)
            for (int x = (std::max)(item.x, 0); x < (std::min)(item.x + (std::max)(item.w, 1), columns); ++x)
                taken[static_cast<size_t>(y * columns + x)] = true;
    for (int y = 0; y + h <= rows; ++y)
        for (int x = 0; x + w <= columns; ++x) {
            bool free = true;
            for (int row = y; free && row < y + h; ++row)
                for (int column = x; free && column < x + w; ++column)
                    free = !taken[static_cast<size_t>(row * columns + column)];
            if (free) return true;
        }
    return false;
}

// ---- the bench ----

// Off / On: the Reforge button as the client switched it. Unknown: not read, or not shown.
enum class ButtonState { Unknown, Off, On };
inline ButtonState ReadButtonState(bool valid, bool visible, uint32_t flags) {
    if (!valid || !visible) return ButtonState::Unknown;
    return (flags >> kButtonEnabledBit) & 1u ? ButtonState::On : ButtonState::Off;
}

// One bench inventory as the host read it. Unknown: no reading, or not of the bench's size (then a patch
// moved the ids, and it is another inventory).
enum class BenchContents { Unknown, Empty, Trio, Other };
inline BenchContents JudgeBenchContents(bool ready, bool benchSized, const std::vector<ReforgeItem>& items,
                                        const ReforgeBatch* trio) {
    if (!ready || !benchSized) return BenchContents::Unknown;
    if (items.empty()) return BenchContents::Empty;
    if (!trio || items.size() != trio->size()) return BenchContents::Other;
    std::vector<const ReforgeItem*> left;
    for (const auto& item : items) left.push_back(&item);
    for (const auto& planned : *trio) {
        const auto same = std::find_if(left.begin(), left.end(),
            [&](const ReforgeItem* item) { return SameIdentity(*item, planned); });
        if (same == left.end()) return BenchContents::Other;
        left.erase(same);
    }
    return BenchContents::Trio;
}

inline constexpr int kBenchReadMs = 1500;     // how long a bench inventory that never answers is waited for
inline constexpr int kBenchSettleMs = 2500;   // how long the bench gets to show the state asked for

// Before a trio's first relic moves: the bench must be empty and its button off. A button that is on with
// nothing in the bench would later prove nothing (a game patch moved its state).
enum class TrioStart { Wait, Go, Occupied, ButtonUnknown };
inline TrioStart DecideTrioStart(ButtonState button, BenchContents input, BenchContents output, int64_t waitedMs) {
    const auto holds = [](BenchContents contents) { return contents == BenchContents::Trio || contents == BenchContents::Other; };
    const bool unread = input == BenchContents::Unknown || output == BenchContents::Unknown;
    if (holds(input) || holds(output) || (button == ButtonState::On && unread))
        return waitedMs < kBenchSettleMs ? TrioStart::Wait : TrioStart::Occupied;
    if (button != ButtonState::Off) return waitedMs < kBenchSettleMs ? TrioStart::Wait : TrioStart::ButtonUnknown;
    return unread && waitedMs < kBenchReadMs ? TrioStart::Wait : TrioStart::Go;
}

// With the three relics out of the bag: Press only once the client switched its button on (it was off with
// the bench empty) and the bench holds exactly the three planned relics. An input inventory that cannot be
// read does not forbid the press: the bag lost exactly these three, and the button says the bench took them.
enum class PressDecision { Wait, Press, Refused, WrongContents, ButtonUnknown };
inline PressDecision DecidePress(bool offWhenEmpty, ButtonState button, BenchContents input, int64_t waitedMs) {
    if (!offWhenEmpty) return PressDecision::ButtonUnknown;
    const bool holdsTrio = input == BenchContents::Trio ||
        (input == BenchContents::Unknown && waitedMs >= kBenchReadMs);
    if (button == ButtonState::On && holdsTrio) return PressDecision::Press;
    if (waitedMs < kBenchSettleMs) return PressDecision::Wait;
    if (input == BenchContents::Other || input == BenchContents::Empty) return PressDecision::WrongContents;
    return button == ButtonState::Off ? PressDecision::Refused : PressDecision::ButtonUnknown;
}
} // namespace TabletReforge
