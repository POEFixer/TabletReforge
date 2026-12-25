#pragma once

// Precursor Tablet bonus catalog.
// A bonus maps a stable internal mod Id (e.g. "TowerBreachBossChance") to the
// lang/en.json keys of its label and category. Matching is by internal mod
// identity only, never by tooltip text: several bonuses share wording.
//
// Label keys are built here: "bonus_<Id>", or "bonus_<Id>_<type>" where a type
// words a common bonus its own way (lang/dynamic_prefixes.txt lists "bonus_", and
// the plugin's tests check that every key built exists in lang/en.json). The
// labels follow the in-game tooltip text of each client language. Every id is a
// mod of the current game version (tools/tablet_reforge_game_text/gen.py refuses
// one that is not); an older id in saved rules is renamed or dropped (CurrentBonusId).
//
// Per-type list = that type's specific bonuses + the shared common bonuses,
// de-duplicated by Id (first wins, so a type may override a common label) and
// ordered by category, then Id. Global = the union across every type.

#include "TabletTypes.h"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace TabletHelper {

struct Bonus {
    std::string Id;
    std::string LabelKey;          // lang/en.json key of the label ("bonus_<Id>")
    const char* CategoryKey = "";  // lang/en.json key of the category (static string)
    int CategoryRank = 0;          // the categories' display order
    std::string NormId;          // NormalizeIdentifier(Id)
    std::string NormIdStripped;  // StripTrailingDigits(NormId)
};

// A bonus is present on a tablet if its normalized Id (or the trailing-digit-
// stripped form, to collapse tier variants) is in the tablet's mod key set.
inline bool BonusMatches(const Bonus& b,
                         const std::unordered_set<std::string>& keys) {
    if (keys.find(b.NormId) != keys.end()) return true;
    if (!b.NormIdStripped.empty() && b.NormIdStripped != b.NormId
        && keys.find(b.NormIdStripped) != keys.end())
        return true;
    return false;
}

namespace detail {

enum Category { kCommon = 0, kMechanic = 1, kUnique = 2 };

inline const char* CategoryKey(Category c) {
    switch (c) {
    case kCommon:   return Key("category_common");
    case kMechanic: return Key("category_mechanic");
    case kUnique:   return Key("category_unique");
    }
    return Key("category_common");
}

// A bonus labelled "bonus_<id>", or "bonus_<id>_<labelSuffix>" where a type words a
// shared bonus its own way.
inline Bonus B(const char* id, Category category, const char* labelSuffix = nullptr) {
    Bonus b;
    b.Id = id;
    b.LabelKey = std::string("bonus_") + id;
    if (labelSuffix) b.LabelKey += std::string("_") + labelSuffix;
    b.CategoryKey = CategoryKey(category);
    b.CategoryRank = static_cast<int>(category);
    b.NormId = NormalizeIdentifier(id);
    b.NormIdStripped = StripTrailingDigits(b.NormId);
    return b;
}

inline const std::vector<Bonus>& CommonBonuses() {
    static const std::vector<Bonus> v = {
        B("TowerDroppedItemRarityIncrease", kCommon),
        B("TowerMapDroppedMapsIncrease", kCommon),
        B("TowerDroppedGoldIncrease", kCommon),
        B("TowerExperienceGainIncrease", kCommon),
        B("TowerMonsterEffectiveness", kCommon),
        B("TowerMonsterRarityIncrease", kCommon),
        B("TowerRarePackIncrease", kCommon),
        B("TowerMagicPackIncrease", kCommon),
        B("TowerPackSizeIncrease", kCommon),
        B("TowerRareAdditionalModChance", kCommon),
        B("TowerRareChestCount", kCommon),
        B("TowerAdditionalStoneCircle", kCommon),
        B("TowerAdditionalExile", kCommon),
        B("TowerAdditionalAzmeriWisp", kCommon),
        B("TowerAdditionalEssence", kCommon),
        B("TowerAdditionalShrine", kCommon),
        B("TowerAdditionalStrongbox", kCommon),
        B("TowerStoneCircleChance", kCommon),
        B("TowerAdditionalExileChance", kCommon),
        B("TowerAdditionalSpiritChance", kCommon),
        B("TowerAdditionalEssenceChance", kCommon),
        B("TowerAdditionalShrineChance", kCommon),
        B("TowerAdditionalStrongboxChance", kCommon),
        B("TowerMapAdditionalModifier", kCommon),
        B("TowerMapAdditionalUniqueMonsterModifier", kCommon),
    };
    return v;
}

inline std::vector<Bonus> SpecificBonuses(const std::string& typeKey) {
    if (typeKey == TypeKeys::Irradiated) {
        return {
            B("UniqueBiomeTabletForest", kUnique),
            B("UniqueBiomeTabletMountain", kUnique),
            B("UniqueBiomeTabletWater", kUnique),
            B("UniqueBiomeTabletDesert", kUnique),
            B("UniqueBiomeTabletGrass", kUnique),
            B("UniqueBiomeTabletSwamp", kUnique),
            B("UniqueMapsAddIrridiationWhenCompleting", kUnique),
            B("UniqueMapsAccessedWithoutConnection", kUnique),
            // The Conquerors unique tablets. The mod every one of them has (it cannot be used on
            // Hunting Grounds) is left out: it tells none of them apart.
            B("UniqueTabletConquerorsSpecialVampireBeyond", kUnique),
            B("UniqueTabletConquerorsSpecialVampireRogueExiles", kUnique),
            B("UniqueTabletConquerorsSpecialVampireShrines", kUnique),
            B("UniqueTabletConquerorsSpecialVampireAzmeriSpirit", kUnique),
            B("UniqueTabletConquerorsSpecialVampireEssence", kUnique),
            B("UniqueTabletConquerorsSpecialVampireStoneCircle", kUnique),
            B("UniqueTabletConquerorsSpecialVampireStrongbox", kUnique),
            B("UniqueTabletConquerorsSpecialVampireAllChance", kUnique),
            B("UniqueTabletConquerorsSpecialVampireWildwood", kUnique),
            B("UniqueTabletConquerorsAdditionalPacksCrowbell", kUnique),
            B("UniqueTabletConquerorsAdditionalPacksMudburrowerhead", kUnique),
            B("UniqueTabletConquerorsAdditionalPacksChimerawetlands", kUnique),
            B("UniqueTabletConquerorsAdditionalPacksRathbreaker", kUnique),
            B("UniqueTabletConquerorsAdditionalPacksQuadrilla", kUnique),
            B("UniqueTabletConquerorsAdditionalPacksMutantbird", kUnique),
            B("UniqueTabletConquerorsAdditionalPacksShakari", kUnique),
            B("UniqueTabletConquerorsAdditionalPacksGreatWhiteOne", kUnique),
        };
    }
    if (typeKey == TypeKeys::Breach) {
        return {
            B("TowerPackSizeIncrease", kCommon, "breach"),
            B("TowerBreachAdditionalRares", kMechanic),
            B("TowerBreachBossChance", kMechanic),
            B("TowerBreachWombgiftLevelChance", kMechanic),
            B("TowerBreachWombgiftQuantity", kMechanic),
            B("TowerBreachHivebloodQuantity", kMechanic),
            B("TowerBreachRareMonsterPotency", kMechanic),
            B("TowerBreachMonsterQuantity", kMechanic),
            B("UniqueBreachHiveAdditionalWaves", kUnique),
            B("UniqueBreachMinimumRadius", kUnique),
            B("UniqueBreachUnstableAdditionalRares", kUnique),
            B("UniqueTowerBreachDensityIncrease", kUnique),
        };
    }
    if (typeKey == TypeKeys::Delirium) {
        return {
            B("TowerDeliriumAdditionalShardsChance", kMechanic),
            B("TowerDeliriumRareMonsterPause", kMechanic),
            B("TowerDeliriumDoodadsIncrease", kMechanic),
            B("TowerDeliriumPackSizeIncrease", kMechanic),
            B("TowerDeliriumDifficultyIncrease", kMechanic),
            B("TowerDeliriumFogPersistence", kMechanic),
            B("TowerDeliriumFogDissipationDelayNew", kMechanic),
            B("TowerDeliriumMonsterSplinterIncrease", kMechanic),
            B("TowerDeliriumBossChance", kMechanic),
            B("UniqueDeliriumDifficultyIncrease", kUnique),
            B("UniqueDeliriumEndlessFog", kUnique),
        };
    }
    if (typeKey == TypeKeys::Expedition) {
        return {
            B("TowerExpeditionExplosionRadius", kMechanic),
            B("TowerExpeditionLogbookIncrease", kMechanic),
            B("TowerExpeditionRunicMonsters", kMechanic),
            B("TowerExpeditionIncreasedVerisium", kMechanic),
            B("TowerExpeditionUnearthedRares", kMechanic),
            B("TowerExpeditionAdditionalSentinels", kMechanic),
            B("TowerExpeditionIncreasedMonsterRarity", kMechanic),
            B("TowerExpeditionFrozenBosses", kMechanic),
            B("TowerExpeditionBuriedStrongboxes", kMechanic),
            B("TowerExpeditionVaalRemnants", kMechanic),
            B("TowerExpeditionChanceForVerisiumRemnant", kMechanic),
            B("TowerExpeditionChanceForTwinnedElites", kMechanic),
            B("TowerExpedition2RunicModPassoverChance", kMechanic),
            B("UniqueExpeditionExplosionRemovesLife", kUnique),
            B("UniqueExpeditionTwinnedElites", kUnique),
        };
    }
    if (typeKey == TypeKeys::Abyss) {
        return {
            B("TowerAbyssAdditionalChance", kMechanic),
            B("TowerAbyss4AdditionalChance", kMechanic),
            B("TowerAbyssExtraTickets", kMechanic),
            B("TowerAbyssExtraModifiers", kMechanic),
            B("TowerAbyssIncreasedRewards", kMechanic),
            B("TowerAbyssDepthsChance", kMechanic),
            B("TowerAbyssEffectivenessPerChasm", kMechanic),
            B("TowerAbyssRareMonsterIncrease", kMechanic),
            B("TowerAbyssMonsterIncrease", kMechanic),
            B("UniqueMapAbyssOverrun", kUnique),
        };
    }
    if (typeKey == TypeKeys::Ritual) {
        return {
            B("TowerRitualOmenChance", kMechanic),
            B("TowerRitualMagicMonsters", kMechanic),
            B("TowerRitualRareMonsters", kMechanic),
            B("TowerRitualChanceForNoCost", kMechanic),
            B("TowerRitualAdditionalReroll", kMechanic),
            B("TowerRitualDeferSpeed", kMechanic),
            B("TowerRitualDeferCostIncrease", kMechanic),
            B("TowerRitualRerollCostIncrease", kMechanic),
            B("TowerRitualTributeIncrease", kMechanic),
            B("UniqueRitualTributeCostIncrease", kUnique),
            B("UniqueRitualUnlimitedRerolls", kUnique),
        };
    }
    if (typeKey == TypeKeys::Overseer) {
        return {
            B("TowerMapBossExperience", kMechanic),
            B("TowerMapBossWaystoneChance", kMechanic),
            B("TowerMapBossRarity", kMechanic),
            B("TowerMapBossQuantity", kMechanic),
            B("TowerMapBossAdditionalSpirit", kMechanic),
            B("TowerMapBossAdditionalEssence", kMechanic),
            B("TowerMapBossAdditionalShrine", kMechanic),
            B("TowerMapBossAdditionalStrongbox", kMechanic),
            B("UniqueMapBossAdditionalModifier", kUnique),
            B("UniqueMapBossPossession", kUnique),
        };
    }
    if (typeKey == TypeKeys::Temple) {
        return {
            B("TowerIncursionRareChestChance", kMechanic),
            B("TowerIncursionBossChance", kMechanic),
            B("TowerIncursionTokenChance", kMechanic),
            B("TowerIncursionSecondaryEncounters", kMechanic),
            B("TowerIncursionExtraPacksChance", kMechanic),
            B("TowerIncursionExtraPacks", kMechanic),
            B("TowerIncursionPackSize", kMechanic),
        };
    }
    return {};
}

// De-duplicate by Id (case-insensitive, first wins) then order by category, then Id.
inline std::vector<Bonus> DistinctSorted(std::vector<Bonus> in) {
    std::vector<Bonus> out;
    std::unordered_set<std::string> seen;
    for (auto& b : in) {
        std::string idLow = ToLowerCopy(b.Id);
        if (!seen.insert(idLow).second) continue;
        out.push_back(std::move(b));
    }
    std::sort(out.begin(), out.end(), [](const Bonus& a, const Bonus& b) {
        if (a.CategoryRank != b.CategoryRank) return a.CategoryRank < b.CategoryRank;
        return a.Id < b.Id;
    });
    return out;
}

inline const std::unordered_map<std::string, std::vector<Bonus>>& Catalog() {
    static const std::unordered_map<std::string, std::vector<Bonus>> cat = [] {
        std::unordered_map<std::string, std::vector<Bonus>> m;
        std::vector<Bonus> unionAll;
        for (const char* key : kRealTypeKeys) {
            std::vector<Bonus> list = SpecificBonuses(key);
            const auto& common = CommonBonuses();
            list.insert(list.end(), common.begin(), common.end());
            auto sorted = DistinctSorted(std::move(list));
            unionAll.insert(unionAll.end(), sorted.begin(), sorted.end());
            m.emplace(key, std::move(sorted));
        }
        m.emplace(TypeKeys::Global, DistinctSorted(std::move(unionAll)));
        return m;
    }();
    return cat;
}

}  // namespace detail

// The id a saved rule means today. "" for an id that never named a mod of the game:
// it is dropped, as no tablet can carry it.
inline std::string CurrentBonusId(const std::string& saved) {
    const std::string id = NormalizeIdentifier(saved);
    if (id == "towerraremonstersurpassing") return "TowerRareAdditionalModChance";
    if (id == "towerreducedpacksize") return {};
    return saved;
}

// Bonuses selectable for a tablet type (or Global); empty for an unknown key.
inline const std::vector<Bonus>& GetBonusesFor(const std::string& typeKey) {
    static const std::vector<Bonus> kEmpty;
    const auto& cat = detail::Catalog();
    auto it = cat.find(typeKey);
    return it != cat.end() ? it->second : kEmpty;
}

// One bonus by Id within a type's (or Global's) list. Hashed by normalised id: the
// matcher calls this for every selected bonus of every tablet it evaluates.
inline const Bonus* FindBonus(const std::string& typeKey, const std::string& id) {
    using Index = std::unordered_map<std::string, std::unordered_map<std::string, const Bonus*>>;
    static const Index index = [] {
        Index m;
        for (const auto& [key, list] : detail::Catalog()) {
            auto& byId = m[key];
            for (const auto& b : list) byId.emplace(b.NormId, &b);
        }
        return m;
    }();
    if (id.empty()) return nullptr;
    const auto typeIt = index.find(typeKey);
    if (typeIt == index.end()) return nullptr;
    const auto it = typeIt->second.find(NormalizeIdentifier(id));
    return it == typeIt->second.end() ? nullptr : it->second;
}

}  // namespace TabletHelper
