#pragma once
// A relic run goes through steps the tablet cycle has too. Where the tablet cycle's line names tablets or the
// stash, the relic run shows the line named here instead: the key is swapped when the text is looked up, nested
// lines included. tests/LanguageTests.cpp checks that every line exists and asks for no argument its tablet
// line does not have.
#include "StatusText.h"

#include <cstring>

namespace TabletReforgeText {
struct TextTwin { const char* tablets; const char* relics; };
inline constexpr TextTwin kRelicTwins[] = {
    { Key("status_starting"), Key("relic_status_starting") },
    { Key("status_start_needs_game"), Key("relic_status_needs_game") },
    { Key("status_focus_click_game"), Key("relic_status_click_game") },
    { Key("status_focus_close_menu"), Key("relic_status_close_menu") },
    { Key("status_focus_start_paused"), Key("relic_status_paused") },
    { Key("status_focus_paused"), Key("relic_status_paused") },
    { Key("status_wait_close_stash"), Key("relic_status_close_stash") },
    { Key("status_reading_inventory"), Key("relic_status_reading_bag") },
    { Key("status_checking_tablet"), Key("relic_status_checking") },
    { Key("status_checking_text"), Key("relic_status_checking_text") },
    { Key("status_wait_copy"), Key("relic_status_checking_text") },
    { Key("status_reading_copy"), Key("relic_status_checking_text") },
    { Key("status_wait_inspect"), Key("relic_status_wait_inspect") },
    { Key("stop_area_before_cycle"), Key("relic_stop_area") },
    { Key("stop_esc"), Key("relic_stop_esc") },
    { Key("stop_focus_lost"), Key("relic_stop_focus_lost") },
    { Key("stop_tablet_missing"), Key("relic_stop_changed") },
    { Key("stop_tablet_changed"), Key("relic_stop_changed") },
    { Key("stop_properties_changed"), Key("relic_stop_changed") },
    { Key("stop_hover_moved"), Key("relic_stop_mouse_left") },
    { Key("stop_mouse_moved"), Key("relic_stop_mouse_left") },
    { Key("stop_changed_outside"), Key("relic_stop_bag_changed") },
    { Key("stop_transfer_mismatch"), Key("relic_stop_bag_changed") },
    { Key("stop_unexpected_contents"), Key("relic_stop_bag_changed") },
    { Key("stop_before_reforge"), Key("relic_stop_bag_changed") },
    { Key("stop_before_collect"), Key("relic_stop_bag_changed") },
    { Key("stop_bench_closed"), Key("relic_stop_bench_closed") },
    { Key("stop_inspection"), Key("relic_stop_inspection") },
    { Key("stop_no_copy"), Key("relic_stop_copy") },
    { Key("stop_read_copy"), Key("relic_stop_copy") },
    { Key("stop_copy_mismatch"), Key("relic_stop_copy") },
    { Key("stop_copy_foreign"), Key("relic_stop_copy") },
    { Key("stop_clipboard_restore"), Key("relic_stop_clipboard_restore") },
    { Key("clipboard_late_copy"), Key("relic_clipboard_late_copy") },
    { Key("timeout_pending_start"), Key("relic_timeout_start") },
};
inline const char* RelicKey(const char* key) {
    if (!key) return key;
    for (const auto& twin : kRelicTwins)
        if (std::strcmp(twin.tablets, key) == 0) return twin.relics;
    return key;
}
}  // namespace TabletReforgeText
