#pragma once
// A tablet's mods as one comparable text (ModsSignature) and the per-item cache of what was read from
// an item's mods (ItemReadCache). No host calls: the cache takes the read as a callable, so
// tests/IdentityTests.cpp drives both without the game.
#include "../../../POEFixer/plugin_sdk/PluginSDK.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace TabletReforge {

// A rolled value to 1/1000, as text ("nan" for a value that is not a number).
inline std::string SignatureValue(float value) {
    if (!std::isfinite(value)) return "nan";
    return std::to_string(std::llround(static_cast<double>(value) * 1000.0));
}

// The item's mods in one text that does not depend on the order the host listed them: each mod's
// group, Mods.dat Id, first stat key, hash, generation type and both rolled values, sorted. Two
// readings of the same tablet give the same text wherever it lies (bag or stash); two tablets give
// different texts unless they rolled exactly the same mods and values.
inline std::string ModsSignature(const PluginSDK::ItemMods& mods) {
    std::vector<std::string> entries;
    const auto add = [&](char group, const std::vector<PluginSDK::Mod>& list) {
        for (const auto& mod : list) {
            std::string entry;
            entry += group;
            entry += ':';
            entry += mod.Id;
            entry += '|';
            entry += mod.Name;
            entry += '|';
            entry += std::to_string(mod.Hash32);
            entry += '|';
            entry += std::to_string(mod.GenerationType);
            entry += '|';
            entry += SignatureValue(mod.Value0);
            entry += '|';
            entry += SignatureValue(mod.Value1);
            entries.push_back(std::move(entry));
        }
    };
    add('i', mods.ImplicitMods);
    add('e', mods.ExplicitMods);
    add('n', mods.EnchantMods);
    add('h', mods.HellscapeMods);
    add('c', mods.CrucibleMods);
    std::sort(entries.begin(), entries.end());
    std::string out;
    for (const auto& entry : entries) {
        if (!out.empty()) out += ';';
        out += entry;
    }
    return out;
}

// What was read from an item's mods, kept per item while the item stays the same: the same address in
// the same inventory (`where`: the bag, one stash page) with the same metadata path, base type and
// stack size. An item the host rebuilt (a new address), that changed (another stack size or base) or
// that is now listed by another inventory is read again; a read the host refused keeps nothing, so the
// next reading tries again. The bag and the stash pages are read every scan; their mods are read once
// per item instead of once per item and scan (the render thread pays for each read).
//
// The address is the game's item entity, and the game reuses a freed entity's memory: a tablet moved
// or consumed frees its block, and the next tablet of the same base may get it (a reforge result at a
// consumed input's address). So after every reading of an inventory, Sweep forgets the entries of that
// inventory whose address the reading no longer lists: an address that left and came back is read again,
// never answered with the item that held it before.
template <class Value>
class ItemReadCache {
public:
    static constexpr size_t kMaxEntries = 512;

    // The kept value for the item, else read(address) (a std::optional<Value>, nullopt = refused).
    // The pointer stays valid until the next Get / Refresh / Sweep / Forget / Clear.
    template <class Read>
    const Value* Get(int where, uintptr_t address, const std::string& path, const std::string& base, int stack,
                     Read&& read) {
        if (!address) return nullptr;
        const auto found = entries_.find(address);
        if (found != entries_.end() && found->second.where == where && found->second.path == path &&
            found->second.base == base && found->second.stack == stack)
            return &found->second.value;
        return Refresh(where, address, path, base, stack, std::forward<Read>(read));
    }

    // Reads the item again even when it is kept (the item the next click acts on).
    template <class Read>
    const Value* Refresh(int where, uintptr_t address, const std::string& path, const std::string& base, int stack,
                         Read&& read) {
        if (!address) return nullptr;
        ++reads_;
        std::optional<Value> value = read(address);
        if (!value) {
            entries_.erase(address);
            return nullptr;
        }
        if (entries_.size() >= kMaxEntries && !entries_.contains(address)) entries_.clear();
        auto& entry = entries_[address];
        entry.where = where;
        entry.path = path;
        entry.base = base;
        entry.stack = stack;
        entry.value = std::move(*value);
        return &entry.value;
    }

    // After a reading of inventory `where`: its entries whose address the reading does not list
    // (listed(address) false) are forgotten. Entries of other inventories stay.
    template <class Listed>
    size_t Sweep(int where, Listed&& listed) {
        size_t forgotten = 0;
        for (auto it = entries_.begin(); it != entries_.end();) {
            if (it->second.where == where && !listed(it->first)) { it = entries_.erase(it); ++forgotten; }
            else ++it;
        }
        return forgotten;
    }

    void Forget(uintptr_t address) { entries_.erase(address); }
    void Clear() { entries_.clear(); }
    size_t Size() const { return entries_.size(); }
    size_t Reads() const { return reads_; }

private:
    struct Entry {
        int where = 0;
        std::string path, base;
        int stack = 0;
        Value value{};
    };
    std::unordered_map<uintptr_t, Entry> entries_;
    size_t reads_ = 0;
};

} // namespace TabletReforge
