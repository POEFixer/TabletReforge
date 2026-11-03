#pragma once
// The tablet categories and filters of a new install (no config/settings.json yet). No
// category is selected: one press of Start would otherwise withdraw and reforge every Magic
// and Rare tablet of all eight categories. A saved settings file keeps its own choices.
// Also the transfer speed setting's input timing (TimingForSpeed).
#include "Settings.h"

#include <algorithm>
#include <vector>

namespace TabletReforgeDefaults {
// The "transfer speed" setting (0 = slowest .. 50) as the input timing a cycle starts with: the
// pause before each tablet moved from the bag into the Reforging Bench (the controller scales it
// once more, TabletReforgeController::EffectiveTransferDelayMs) and how long each of those clicks
// is held. Stash and bench clicks keep their own pace. The settings tab shows both numbers.
struct TransferTiming {
    int transferDelayMs;
    int inputPulseMs;
};
inline TransferTiming TimingForSpeed(int executionSpeed) {
    const int speed = std::clamp(executionSpeed, 0, 50);
    const int transferDelayMs = speed <= 10
        ? 2100 - speed * 200
        : (std::max)(10, 100 - ((std::min)(speed, 20) - 10) * 9);
    const int inputPulseMs = speed <= 10 ? 40
        : (speed <= 20 ? 40 - (speed - 10) * 2
            : (std::max)(12, 20 - (speed - 20) / 3));
    return {transferDelayMs, inputPulseMs};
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
