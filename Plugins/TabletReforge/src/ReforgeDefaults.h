#pragma once
// The settings of a new install (no config/settings.json yet) and the transfer speed's input timing. No
// category is selected: one press of Start would otherwise withdraw and reforge every Magic and Rare tablet
// of all eight categories.
#include "TabletRules.h"

#include <algorithm>
#include <vector>

namespace TabletReforgeDefaults {
// The "transfer speed" setting (0 = slowest .. 50): the pause before each tablet moved from the bag into the
// Reforging Bench (scaled once more by EffectiveTransferDelayMs) and how long each of those clicks is held.
// Stash and bench clicks keep their own pace.
inline constexpr int kFastestTransferDelayMs = 10;
inline constexpr int kSlowestTransferDelayMs = 2100;
struct TransferTiming {
    int transferDelayMs;
    int inputPulseMs;
};
inline TransferTiming TimingForSpeed(int executionSpeed) {
    const int speed = std::clamp(executionSpeed, 0, 50);
    const int transferDelayMs = speed <= 10
        ? kSlowestTransferDelayMs - speed * 200
        : (std::max)(kFastestTransferDelayMs, 100 - ((std::min)(speed, 20) - 10) * 9);
    const int inputPulseMs = speed <= 10 ? 40
        : (speed <= 20 ? 40 - (speed - 10) * 2
            : (std::max)(12, 20 - (speed - 20) / 3));
    return {transferDelayMs, inputPulseMs};
}
// The pause the cycle really makes: 9/40 of the asked one, so 10..2100 ms become 10..473 ms.
inline int EffectiveTransferDelayMs(int transferDelayMs) {
    const int asked = std::clamp(transferDelayMs, kFastestTransferDelayMs, kSlowestTransferDelayMs);
    return (std::max)(kFastestTransferDelayMs, (asked * 9 + 20) / 40);
}

inline std::vector<TabletHelperConfig::TypeConfig> NewInstallTypes() {
    auto types = TabletHelperConfig::DefaultTypes();
    for (auto& type : types) {
        type.enabled = false;
        type.minUsesLeft = 0;
        type.selectedBonusIds.clear();
        type.requiredBonusIds.clear();
        type.valueFilters.clear();
        type.minMatchedBonuses = 1;
        type.minRequiredBonuses = 1;
    }
    return types;
}
} // namespace TabletReforgeDefaults
