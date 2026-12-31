// Tablet Reforge - POEFixer plugin (SDK v6).
// Originally created by v1sualxD (github.com/v1sualxD/TabletReforge), derived from Tablet Helper by
// Omer Faruk ARPA (GPL-3.0); maintained by POEFixer.
// Every text is a key of lang/en.json looked up in the program language (PluginI18n), the controller's status
// line too (StatusText.h). Log lines and the debug files stay English.
#include "TabletReforgeController.h"   // PluginSDK.h
#include "lang_en.generated.h"          // the embedded English: once per DLL, after PluginSDK.h
#include "TabletStashDiscovery.h"
#include "ReforgeDefaults.h"
#include "RelicSettings.h"
#include "SettingsFile.h"
#include "../../../POEFixer/imgui/IconsFontAwesome6.h"
#include "../../../POEFixer/imgui/imgui.h"
#include "../../../POEFixer/plugin_sdk/PluginInfoWindow.h"
#include "../../../POEFixer/plugin_sdk/PluginUi.h"
#include "../lib/nlohmann/json.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

// Plugin info: the host checks it before CreatePlugin; the publish tool reads it (literals only).
POEFIXER_PLUGIN_INFO(
    "TabletReforge",
    "Tablet Reforge",
    "1.2.1",
    "v1sualxD, Omer Faruk ARPA, POEFixer",
    "Reforges trios at the Forgemaster's Bench: tablets from your stash and back into it, or the relics you carry in your bag.")

namespace TabletReforgeText {
const char* EnglishText(const char* key) {
    if (!key) return "";
    // kPluginLangEn is sorted by key (tools/plugin_i18n/gen.py).
    const auto* begin = std::begin(kPluginLangEn);
    const auto* end = std::end(kPluginLangEn);
    const auto* it = std::lower_bound(begin, end, key, [](const PluginSDK::I18n::Entry& e, const char* k) {
        return std::strcmp(e.key, k) < 0;
    });
    return (it != end && std::strcmp(it->key, key) == 0) ? it->text : key;
}
} // namespace TabletReforgeText

namespace {
namespace Ui = PluginUi;
namespace I18n = PluginSDK::I18n;
namespace Msg = TabletReforgeText;
using TabletHelperConfig::TypeConfig;

bool ReadBool(const nlohmann::json& settings, const char* key, bool fallback) {
    return settings.is_object() && settings.contains(key) && settings[key].is_boolean()
        ? settings[key].get<bool>() : fallback;
}

// The "tablet stash tab name" setting: settings.json key; absent or "" = pick the tab automatically.
constexpr const char* kTabletTabNameKey = "tablet_stash_tab_name";

// Copies a UTF-8 text into a NUL-terminated buffer, cut on a character boundary.
template <size_t N>
void CopyUtf8(std::array<char, N>& buffer, const std::string& value) {
    buffer.fill('\0');
    size_t length = (std::min)(value.size(), N - 1);
    while (length > 0 && length < value.size() &&
           (static_cast<unsigned char>(value[length]) & 0xC0) == 0x80) --length;
    std::memcpy(buffer.data(), value.data(), length);
}

std::string Num(long long value) { return std::to_string(value); }

std::string PathToUtf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

// "<icon>  <text>###<id>": a button label whose ImGui id is the same in every language.
std::string IconLabel(const char* icon, const char* text, const char* id) {
    return std::string(icon) + "  " + text + "###" + id;
}

// A wrapped line in the kit's warning colour (the kit's Hint only has the secondary colour).
void WarningLine(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, Ui::Colors().Warning);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

void StatusLine(const std::string& text, bool warning) {
    if (warning) { WarningLine(text.c_str()); return; }
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
}

// The text, or its longest prefix plus "..." that fits maxWidth (UTF-8 safe).
std::string FitWithEllipsis(const std::string& text, float maxWidth) {
    if (ImGui::CalcTextSize(text.c_str()).x <= maxWidth) return text;
    std::string cut = text;
    while (!cut.empty()) {
        size_t n = cut.size() - 1;
        while (n > 0 && (static_cast<unsigned char>(cut[n]) & 0xC0) == 0x80) --n;
        cut.resize(n);
        while (!cut.empty() && cut.back() == ' ') cut.pop_back();
        const std::string candidate = cut + "...";
        if (ImGui::CalcTextSize(candidate.c_str()).x <= maxWidth) return candidate;
    }
    return "...";
}

// Stands where a slider's own number goes in a translated text (a TrF argument).
constexpr const char* kNumberMark = "\x01";

// A slider format from a translated text holding kNumberMark: the number goes where the text puts
// it (the first mark only), a percent sign of the text stays a percent sign.
std::string SliderFormat(const std::string& text) {
    std::string format;
    bool placed = false;
    for (char c : text) {
        if (c == '%') format += "%%";
        else if (c == kNumberMark[0] && !placed) { format += "%d"; placed = true; }
        else if (c != kNumberMark[0]) format.push_back(c);
    }
    return format;
}

// A tick box with its whole name beside it, wrapped to the card (many names share a long beginning, so a
// shortened one would not tell them apart); a click on the name toggles too. toggled: `value` was changed.
struct TickRow { bool toggled = false, hovered = false; };
TickRow WrappedTick(const char* id, const char* label, bool& value) {
    TickRow row;
    ImGui::PushID(id);
    row.toggled = ImGui::Checkbox("##keep", &value);
    const bool boxHovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort);
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::AlignTextToFramePadding();
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(label);
    ImGui::PopTextWrapPos();
    if (ImGui::IsItemClicked()) {   // never while disabled: a disabled item is not hovered
        value = !value;
        row.toggled = true;
    }
    row.hovered = boxHovered ||
        ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort);
    ImGui::PopID();
    return row;
}

// A tooltip of plain text for a row WrappedTick drew.
void RowTip(const std::string& text) {
    ImGui::BeginTooltip();
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

// The game's own text of a relic or a relic modifier in the program language (English for one the game does
// not have).
const char* RelicText(const TabletReforge::RelicData::Texts& texts) {
    using TabletReforge::RelicData::kLanguages;
    const std::string_view wanted = I18n::Language();
    auto at = std::find(kLanguages.begin(), kLanguages.end(), wanted);
    if (at == kLanguages.end()) at = std::find(kLanguages.begin(), kLanguages.end(), std::string_view("en"));
    return texts[static_cast<size_t>(at - kLanguages.begin())];
}

// `needle` is already case-folded.
bool ModMatches(const std::string& needle, const char* shown, const TabletHelper::Bonus& bonus) {
    using TabletReforge::GameText::FoldCase;
    if (needle.empty()) return true;
    return FoldCase(shown).find(needle) != std::string::npos ||
        FoldCase(Msg::EnglishText(bonus.LabelKey.c_str())).find(needle) != std::string::npos ||
        FoldCase(bonus.Id).find(needle) != std::string::npos;
}

} // namespace

class TabletReforgePlugin : public PluginSDK::Plugin {
    using Clock = std::chrono::steady_clock;
    TabletReforge::TabletReforgeController controller_;
    bool running_ = false;
    bool loaded_ = false;       // config/settings.json was looked for (OnEnable, or the settings tab first)
    int executionSpeed_ = 15;
    int minimumUses_ = 1;
    std::vector<TypeConfig> types_ = TabletReforgeDefaults::NewInstallTypes();
    TabletReforge::RelicRules relics_;   // a new install uses no kind of relic
    std::string bonusSearch_;
    std::array<char, 128> tabletTabName_{};   // "" = automatic (GameText::SelectTabletStashTab)
    // The in-game status window: while a cycle runs and kStatusLingerMs after it ends.
    bool statusEverActive_ = false;
    Clock::time_point statusLastActive_{};
    // A settings change waiting for its debounced write (TabletReforgeGuards::SettingsSaveDue).
    bool settingsDirty_ = false;
    Clock::time_point settingsChangedAt_{};
    // config/settings.json: what may be written over it and when, and whether a cycle may start.
    TabletReforgeSettings::SettingsFile settingsFile_;
    // The SDK call a refused Start found missing, logged once per refusal reason.
    const char* loggedMissingCapability_ = nullptr;
    // While a cycle runs: the frame event, which goes on when the host pauses DrawUI.
    PluginSDK::EventsService::Token frameToken_;
    TabletReforgeGuards::DrawingWatch drawing_;

    uint8_t RarityMask() const { return 6; }

    std::filesystem::path SettingsPath() const { return DirectoryPath() / "config" / "settings.json"; }

    // Reads config/settings.json, again while it cannot be opened (PumpSettingsSave). Without its settings
    // the ones in use stay: the new-install defaults, which select no category.
    void LoadSettings() {
        using TabletReforgeSettings::SettingsLoad;
        const bool readBefore = std::exchange(loaded_, true);
        const auto result = settingsFile_.Load(SettingsPath(), Clock::now(),
            [this](const std::string& text) { return ApplySettings(text); });
        ApplyMinimumUses();
        if (result == SettingsLoad::Loaded) {
            settingsDirty_ = false;   // what was changed on the defaults meanwhile gives way to the user's file
            if (readBefore) ctx()->Log.Info("TabletReforge: config/settings.json could be read now; its settings are in use.");
        } else if (result == SettingsLoad::Corrupt) {
            ctx()->Log.Warn("TabletReforge: config/settings.json is damaged (no JSON object). The defaults are in use; "
                "nothing is saved and no cycle starts until a setting is changed. The next save keeps the damaged file "
                "as settings.json.corrupt.");
        } else if (result == SettingsLoad::Unreadable && !readBefore) {
            ctx()->Log.Warn("TabletReforge: config/settings.json exists but cannot be opened. The defaults are in use, "
                "nothing is saved and no cycle starts meanwhile; the file is tried again every second.");
        }
    }

    // The settings of a settings.json text; false (nothing changed) when it is no JSON object.
    bool ApplySettings(const std::string& text) {
        const auto settings = nlohmann::json::parse(text, nullptr, false);
        if (!settings.is_object()) return false;
        int speed = 15, uses = 1;
        auto types = TabletReforgeDefaults::NewInstallTypes();
        std::array<char, 128> tabName{};
        TabletReforge::RelicRules relics;
        if (settings.contains("relics")) relics = TabletReforge::RelicRulesFromJson(settings["relics"]);
        if (settings.contains("execution_speed") && settings["execution_speed"].is_number_integer())
            speed = std::clamp(settings["execution_speed"].get<int>(), 0, 50);
        if (settings.contains("minimum_uses") && settings["minimum_uses"].is_number_integer())
            uses = std::clamp(settings["minimum_uses"].get<int>(), 1, 10);
        if (settings.contains(kTabletTabNameKey) && settings[kTabletTabNameKey].is_string())
            CopyUtf8(tabName, settings[kTabletTabNameKey].get<std::string>());
        if (settings.contains("categories") && settings["categories"].is_object()) {
            for (auto& type : types)
                type.enabled = ReadBool(settings["categories"], type.key.c_str(), type.enabled);
        }
        if (settings.contains("type_filters"))
            TabletHelperConfig::ApplyTypeOverrides(types, settings["type_filters"]);
        executionSpeed_ = speed;
        minimumUses_ = uses;
        types_ = std::move(types);
        tabletTabName_ = tabName;
        relics_ = std::move(relics);
        return true;
    }

    // The "Minimum uses" setting is one value for every category.
    void ApplyMinimumUses() {
        for (auto& type : types_)
            if (type.key != TabletHelper::TypeKeys::Global) type.minUsesLeft = minimumUses_;
    }

    std::string SettingsText() const {
        nlohmann::json settings{
            {"execution_speed", executionSpeed_},
            {"minimum_uses", minimumUses_},
            {kTabletTabNameKey, std::string(tabletTabName_.data())}
        };
        settings["categories"] = nlohmann::json::object();
        for (const auto& type : types_)
            if (type.key != TabletHelper::TypeKeys::Global)
                settings["categories"][type.key] = type.enabled;
        settings["type_filters"] = TabletHelperConfig::SerializeTypes(types_);
        settings["relics"] = TabletReforge::RelicRulesToJson(relics_);
        return settings.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
    }

    TypeConfig* FindType(const char* key) {
        const auto type = std::find_if(types_.begin(), types_.end(), [&](const auto& entry) { return entry.key == key; });
        return type == types_.end() ? nullptr : &*type;
    }

    // Written once the controls rest (PumpSettingsSave), not on every frame of a drag.
    void MarkSettingsChanged() {
        settingsDirty_ = true;
        settingsChangedAt_ = Clock::now();
        settingsFile_.OnUserChange();
    }
    // Every frame of the settings tab and of the overlay: the pending write once the controls rest (a failed
    // one after a pause), and the next look at a file that could not be opened.
    void PumpSettingsSave() {
        const auto now = Clock::now();
        if (settingsFile_.Guard().ReadAgainDue(now)) LoadSettings();
        const auto since = std::chrono::duration_cast<std::chrono::milliseconds>(now - settingsChangedAt_).count();
        if (TabletReforgeGuards::SettingsSaveDue(settingsDirty_, since) && settingsFile_.Guard().WriteDue(now))
            SaveSettings();
    }
    // A settings file that could not be read or written, said on the cycle card. After a damaged file the
    // line stays for the session: the keep filters are gone until the user picks them again.
    void DrawSettingsFileWarning() {
        using TabletReforgeSettings::SettingsLoad;
        const auto& file = settingsFile_.Guard();
        if (file.LastLoad() == SettingsLoad::Corrupt) WarningLine(I18n::Tr("settings_file_corrupt"));
        else if (file.Holding()) WarningLine(I18n::Tr("settings_file_unreadable"));
        if (settingsDirty_ && file.WriteFailed()) WarningLine(I18n::Tr("settings_file_not_saved"));
    }

    // Fixed while a cycle runs: it copied them at Start.
    bool SettingsLocked() const { return controller_.Busy() || controller_.StashCycleActive(); }

    void StartCycle() {
        const auto timing = TabletReforgeDefaults::TimingForSpeed(executionSpeed_);
        controller_.RequestStashCycle(ctx(), types_, RarityMask(), timing.transferDelayMs, timing.inputPulseMs,
            std::string(tabletTabName_.data()));
        LogMissingCapability();
    }
    void StartRelicCycle() {
        const auto timing = TabletReforgeDefaults::TimingForSpeed(executionSpeed_);
        controller_.RequestRelicCycle(ctx(), relics_, timing.transferDelayMs, timing.inputPulseMs);
        LogMissingCapability();
    }
    // A host too old for the cycle: the status line names the version; the log names the call.
    void LogMissingCapability() {
        const char* missing = controller_.MissingHostCapability();
        if (missing && missing != loggedMissingCapability_)
            ctx()->Log.Warn((std::string("TabletReforge: this POEFixer lacks ") + missing +
                "; the cycle needs POEFixer " + std::to_string(controller_.NeededHostVersion()) +
                " or newer.").c_str());
        loggedMissingCapability_ = missing;
    }

    // The controller's status line in the program language.
    std::string StatusText() const {
        return Msg::Render(controller_.Status(), [this](const char* key) { return I18n::Tr(controller_.TextKey(key)); });
    }
    // On the card of the cycle that runs or ran last.
    void DrawStatus(TabletReforge::CycleKind kind) {
        if (controller_.Kind() != kind) return;
        ImGui::Spacing();
        if (controller_.Busy())
            Ui::StatusPill(I18n::Tr("cycle_running"), ImGui::ColorConvertFloat4ToU32(Ui::Colors().Accent));
        // A Stop reason reads in the warning colour; progress and results in the normal one.
        const auto& status = controller_.Status();
        StatusLine(StatusText(), status.key && std::strncmp(status.key, "stop_", 5) == 0);
    }
    // A wide button with an icon, which goes when the label would not fit the card (a long translation, a large
    // font).
    static bool WideButton(const char* icon, const char* text, const char* id) {
        const float em = ImGui::GetFontSize();
        const float avail = ImGui::GetContentRegionAvail().x;
        std::string label = IconLabel(icon, text, id);
        if (Ui::ButtonWidth(label.c_str()) > avail) label = std::string(text) + "###" + id;
        const float width = (std::min)(avail, (std::max)(Ui::ButtonWidth(label.c_str()) + em * 2.0f, em * 14.0f));
        return ImGui::Button(label.c_str(), ImVec2(width, ImGui::GetFrameHeight() * 1.5f));
    }

    void DrawCycleCard() {
        Ui::BeginCard("##cycle");
        Ui::Heading(ICON_FA_ROTATE, I18n::Tr("cycle_title"), I18n::Tr("cycle_help"));

        // Without the user's settings file the keep filters are missing: no cycle (SettingsFileGuard).
        ImGui::BeginDisabled(!running_ || controller_.Busy() || settingsFile_.Guard().Holding());
        if (WideButton(ICON_FA_PLAY, I18n::Tr("cycle_start"), "start")) StartCycle();
        ImGui::EndDisabled();
        Ui::Tip(running_ ? I18n::Tr("cycle_start_tip") : I18n::Tr("cycle_not_enabled"));
        if (!running_) Ui::Hint(I18n::Tr("cycle_not_enabled"));
        DrawSettingsFileWarning();

        DrawStatus(TabletReforge::CycleKind::Tablets);

        ImGui::Spacing();
        WarningLine((std::string(ICON_FA_TRIANGLE_EXCLAMATION) + "  " + I18n::Tr("cycle_return_warning")).c_str());
        Ui::Hint(I18n::Tr("cycle_bag_tablets_note"));
        Ui::Hint(I18n::Tr("cycle_hint"));
        Ui::EndCard();
        ImGui::Spacing();
    }

    // In the order of the stash's Tablets subtab.
    void DrawCategoriesCard() {
        Ui::BeginCard("##categories");
        Ui::Heading(ICON_FA_LAYER_GROUP, I18n::Tr("categories_title"), I18n::Tr("categories_help"));
        const ImGuiStyle& style = ImGui::GetStyle();
        float labelWidth = 0.0f;
        for (const auto* category : TabletReforge::StashCategoryOrder)
            labelWidth = (std::max)(labelWidth, ImGui::CalcTextSize(I18n::Tr(TabletHelper::TypeShortKey(category))).x);
        const float cellWidth = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + labelWidth + style.ItemSpacing.x * 2.0f;
        const int columns = std::clamp(static_cast<int>(ImGui::GetContentRegionAvail().x / cellWidth), 1, 4);

        bool any = false;
        ImGui::BeginDisabled(SettingsLocked());
        if (ImGui::BeginTable("##categoryGrid", columns, ImGuiTableFlags_SizingStretchSame)) {
            for (const auto* category : TabletReforge::StashCategoryOrder) {
                ImGui::TableNextColumn();
                TypeConfig* type = FindType(category);
                if (!type) continue;
                if (Ui::Check(I18n::Tr(TabletHelper::TypeShortKey(category)), category, &type->enabled,
                              I18n::Tr("categories_check_tip")))
                    MarkSettingsChanged();
                any = any || type->enabled;
            }
            ImGui::EndTable();
        }
        ImGui::EndDisabled();
        if (!any) WarningLine(I18n::Tr("categories_none"));
        Ui::EndCard();
        ImGui::Spacing();
    }

    void DrawWithdrawalCard() {
        Ui::BeginCard("##withdrawal");
        Ui::Heading(ICON_FA_BOX_OPEN, I18n::Tr("withdrawal_title"), I18n::Tr("withdrawal_help"));
        const char* usesLabel = I18n::Tr("withdrawal_min_uses");
        const char* speedLabel = I18n::Tr("withdrawal_speed");
        const char* tabLabel = I18n::Tr("withdrawal_tab_name");
        const Ui::LabelColumn col({usesLabel, speedLabel, tabLabel});
        ImGui::BeginDisabled(SettingsLocked());

        col.Row(usesLabel);
        if (ImGui::SliderInt("###minUses", &minimumUses_, 1, 10, "%d", ImGuiSliderFlags_AlwaysClamp)) ApplyMinimumUses();
        if (ImGui::IsItemDeactivatedAfterEdit()) MarkSettingsChanged();
        Ui::Tip(I18n::Tr("withdrawal_min_uses_tip"));

        col.Row(speedLabel);
        ImGui::SliderInt("###speed", &executionSpeed_, 0, 50, "%d", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) MarkSettingsChanged();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort)) {
            const auto timing = TabletReforgeDefaults::TimingForSpeed(executionSpeed_);
            const int delay = TabletReforgeDefaults::EffectiveTransferDelayMs(timing.transferDelayMs);
            const int pulse = std::clamp(timing.inputPulseMs, 12, 40);
            Ui::Tip(I18n::TrF("withdrawal_speed_tip", { { "delay", Num(delay) }, { "pulse", Num(pulse) } }).c_str());
        }
        Ui::Hint(I18n::Tr("withdrawal_speed_hint"));

        col.Row(tabLabel);
        ImGui::InputTextWithHint("###tabName", I18n::Tr("withdrawal_tab_name_hint"), tabletTabName_.data(),
                                 tabletTabName_.size());
        if (ImGui::IsItemDeactivatedAfterEdit()) MarkSettingsChanged();
        Ui::Tip(I18n::Tr("withdrawal_tab_name_tip"));
        Ui::Hint(I18n::Tr("withdrawal_tab_name_auto"));

        ImGui::EndDisabled();
        Ui::EndCard();
        ImGui::Spacing();
    }

    // Per category, the mods whose tablets stay in the stash.
    void DrawKeepFiltersCard() {
        Ui::BeginCard("##keep");
        Ui::Heading(ICON_FA_FILTER, I18n::Tr("keep_title"), I18n::Tr("keep_help"));
        Ui::Hint(I18n::Tr("keep_hint"));
        ImGui::BeginDisabled(controller_.StashCycleActive());

        const ImGuiStyle& style = ImGui::GetStyle();
        const float searchWidth = (std::min)(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 24.0f);
        // The long hint names what the search finds; in a narrow field (a long translation, a large font) the
        // short one, never a hint cut inside the field.
        const char* searchHint = I18n::Tr("keep_search_hint");
        if (ImGui::CalcTextSize(searchHint).x + style.FramePadding.x * 2.0f > searchWidth)
            searchHint = I18n::Tr("keep_search_hint_short");
        ImGui::SetNextItemWidth(searchWidth);
        Ui::InputString("###search", searchHint, bonusSearch_);
        Ui::Tip(I18n::Tr("keep_search_tip"));
        const std::string needle = TabletReforge::GameText::FoldCase(TabletReforge::GameText::TrimSpaces(bonusSearch_));

        for (const auto* category : TabletReforge::StashCategoryOrder) {
            TypeConfig* type = FindType(category);
            if (!type) continue;
            const std::string count = Num(static_cast<long long>(type->selectedBonusIds.size()));
            // Only the category name is shortened when the row is too narrow: the count of kept mods
            // always shows.
            const float headerWidth = ImGui::GetContentRegionAvail().x - ImGui::GetTreeNodeToLabelSpacing();
            const float restWidth = ImGui::CalcTextSize(
                I18n::TrF("keep_header", { { "type", "" }, { "count", count } }).c_str()).x;
            const std::string typeName = FitWithEllipsis(I18n::Tr(TabletHelper::TypeNameKey(category)),
                (std::max)(0.0f, headerWidth - restWidth));
            const std::string header = I18n::TrF("keep_header", { { "type", typeName }, { "count", count } });
            const bool open = Ui::Disclosure(header.c_str(), category);
            Ui::Tip(I18n::TrF("keep_header_tip", { { "count", count } }).c_str());
            // Saved keep mods this version's list does not know count as present (ReforgeInputs.h), so this
            // category's tablets may stay in the stash. They cannot be shown or unticked, only removed here.
            const size_t unknown = TabletReforge::UnknownKeepIds(*type, type->key);
            if (unknown > 0) {
                ImGui::PushID(category);
                WarningLine(I18n::TrF("keep_unknown", { { "count", Num(static_cast<long long>(unknown)) } }).c_str());
                // The whole label with its icon, else without the icon, else the short one: never a button
                // cut at the card's edge.
                const float room = ImGui::GetContentRegionAvail().x;
                std::string removeLabel = IconLabel(ICON_FA_TRASH_CAN, I18n::Tr("keep_unknown_remove"), "removeUnknown");
                if (Ui::ButtonWidth(removeLabel.c_str()) > room)
                    removeLabel = std::string(I18n::Tr("keep_unknown_remove")) + "###removeUnknown";
                if (Ui::ButtonWidth(removeLabel.c_str()) > room)
                    removeLabel = IconLabel(ICON_FA_TRASH_CAN, I18n::Tr("keep_unknown_remove_short"), "removeUnknown");
                if (Ui::SubtleButton(removeLabel.c_str())) {
                    const auto isUnknown = [&](const std::string& id) { return !TabletHelper::FindBonus(type->key, id); };
                    std::vector<std::string> removed;
                    for (const auto& id : type->selectedBonusIds) if (isUnknown(id)) removed.push_back(id);
                    std::erase_if(type->selectedBonusIds, isUnknown);
                    std::erase_if(type->requiredBonusIds, isUnknown);
                    for (const auto& id : removed) type->valueFilters.erase(id);
                    MarkSettingsChanged();
                }
                Ui::Tip(I18n::Tr("keep_unknown_remove_tip"));
                ImGui::PopID();
            }
            if (!open) continue;
            ImGui::PushID(category);
            ImGui::Indent();
            if (type->selectedBonusIds.empty()) {
                Ui::Hint(I18n::Tr("keep_none"));
            } else {
                const int selected = static_cast<int>(type->selectedBonusIds.size());
                const int maxMatched = (std::min)(TabletHelperConfig::kMinMatchedMax, selected);
                int minMatched = std::clamp(type->minMatchedBonuses, 1, maxMatched);
                const char* minLabel = I18n::Tr("keep_min_matched");
                const Ui::LabelColumn col({minLabel});
                col.Row(minLabel);
                const std::string format = SliderFormat(
                    I18n::TrF("keep_min_matched_format", { { "value", kNumberMark }, { "total", Num(selected) } }));
                if (ImGui::SliderInt("###minMatched", &minMatched, 1, maxMatched, format.c_str(),
                                     ImGuiSliderFlags_AlwaysClamp))
                    type->minMatchedBonuses = minMatched;
                if (ImGui::IsItemDeactivatedAfterEdit()) MarkSettingsChanged();
                Ui::Tip(I18n::Tr("keep_min_matched_tip"));
            }

            // By category (common, mechanic-specific, unique), the catalog's order within one.
            const auto& bonuses = TabletHelper::GetBonusesFor(type->key);
            std::vector<const TabletHelper::Bonus*> ordered;
            ordered.reserve(bonuses.size());
            for (const auto& bonus : bonuses) ordered.push_back(&bonus);
            std::stable_sort(ordered.begin(), ordered.end(), [](const auto* a, const auto* b) {
                return a->CategoryRank < b->CategoryRank;
            });
            int lastRank = -1;
            int shown = 0;
            for (const auto* bonus : ordered) {
                const char* label = I18n::Tr(bonus->LabelKey.c_str());
                if (!ModMatches(needle, label, *bonus)) continue;
                if (bonus->CategoryRank != lastRank) {
                    lastRank = bonus->CategoryRank;
                    ImGui::PushStyleColor(ImGuiCol_Text, Ui::Colors().Accent);
                    ImGui::TextUnformatted(I18n::Tr(bonus->CategoryKey));
                    ImGui::PopStyleColor();
                }
                bool selected = std::find(type->selectedBonusIds.begin(), type->selectedBonusIds.end(), bonus->Id) !=
                    type->selectedBonusIds.end();
                const TickRow row = WrappedTick(bonus->Id.c_str(), label, selected);
                if (row.toggled) {
                    if (selected) type->selectedBonusIds.push_back(bonus->Id);
                    else {
                        type->selectedBonusIds.erase(std::remove(type->selectedBonusIds.begin(), type->selectedBonusIds.end(), bonus->Id), type->selectedBonusIds.end());
                        type->requiredBonusIds.erase(std::remove(type->requiredBonusIds.begin(), type->requiredBonusIds.end(), bonus->Id), type->requiredBonusIds.end());
                        type->valueFilters.erase(bonus->Id);
                    }
                    MarkSettingsChanged();
                }
                // The box or the name: the mod id (the name is shown whole).
                if (row.hovered) RowTip(I18n::TrF("bonuses_mod_id", { { "id", bonus->Id } }));
                ++shown;
            }
            if (shown == 0) Ui::Hint(I18n::Tr("keep_no_match"));
            ImGui::Unindent();
            ImGui::PopID();
        }
        ImGui::EndDisabled();
        Ui::EndCard();
        ImGui::Spacing();
    }

    // The relic run: its button, the kinds it may use and the modifiers that keep a relic.
    void DrawRelicsCard() {
        using namespace TabletReforge;
        Ui::BeginCard("##relics");
        Ui::Heading(ICON_FA_GEM, I18n::Tr("relic_title"), I18n::Tr("relic_help"));
        Ui::Hint(I18n::Tr("relic_new"));

        ImGui::BeginDisabled(!running_ || controller_.Busy() || settingsFile_.Guard().Holding());
        if (WideButton(ICON_FA_PLAY, I18n::Tr("relic_start"), "startRelics")) StartRelicCycle();
        ImGui::EndDisabled();
        Ui::Tip(running_ ? I18n::Tr("relic_start_tip") : I18n::Tr("cycle_not_enabled"));
        DrawStatus(CycleKind::BagRelics);

        ImGui::Spacing();
        WarningLine((std::string(ICON_FA_TRIANGLE_EXCLAMATION) + "  " + I18n::Tr("relic_warning")).c_str());
        Ui::Hint(I18n::Tr("relic_never"));

        ImGui::Spacing();
        ImGui::BeginDisabled(SettingsLocked());
        DrawRelicKinds();
        DrawRelicKeep();
        ImGui::EndDisabled();
        Ui::EndCard();
        ImGui::Spacing();
    }
    void DrawRelicKinds() {
        using namespace TabletReforge;
        const ImGuiStyle& style = ImGui::GetStyle();
        float labelWidth = 0.0f;
        for (size_t i = 0; i < kRelicBases.size(); ++i)
            if (BenchTakesBase(i)) labelWidth = (std::max)(labelWidth, ImGui::CalcTextSize(RelicText(kRelicBases[i].names)).x);
        const float cellWidth = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + labelWidth + style.ItemSpacing.x * 2.0f;
        const int columns = std::clamp(static_cast<int>(ImGui::GetContentRegionAvail().x / cellWidth), 1, 5);
        if (ImGui::BeginTable("##relicKinds", columns, ImGuiTableFlags_SizingStretchSame)) {
            for (size_t i = 0; i < kRelicBases.size(); ++i) {
                if (!BenchTakesBase(i)) continue;
                ImGui::TableNextColumn();
                if (Ui::Check(RelicText(kRelicBases[i].names), RelicBaseKey(i).c_str(), &relics_.kinds[i],
                              I18n::Tr("relic_kind_tip")))
                    MarkSettingsChanged();
            }
            ImGui::EndTable();
        }
        if (!AnyRelicKind(relics_)) WarningLine(I18n::Tr("relic_kinds_none"));
    }
    // The ticked kinds as a bit mask over kRelicBases (RelicFilter::bases).
    uint32_t TickedRelicKinds() const {
        uint32_t bits = 0;
        for (size_t i = 0; i < relics_.kinds.size(); ++i)
            if (relics_.kinds[i] && TabletReforge::BenchTakesBase(i)) bits |= 1u << i;
        return bits;
    }
    void DrawRelicKeep() {
        using namespace TabletReforge;
        const std::string count = Num(static_cast<long long>(relics_.keep.size()));
        const bool open = Ui::Disclosure(I18n::TrF("relic_keep_header", { { "count", count } }).c_str(), "relicKeep");
        Ui::Tip(I18n::Tr("relic_keep_tip"));
        const auto unknownId = [](const std::string& id) { return RelicFilterIndex(id) < 0; };
        const auto unknown = std::count_if(relics_.keep.begin(), relics_.keep.end(), unknownId);
        if (unknown > 0) {
            WarningLine(I18n::TrF("relic_keep_unknown", { { "count", Num(unknown) } }).c_str());
            std::string label = IconLabel(ICON_FA_TRASH_CAN, I18n::Tr("keep_unknown_remove"), "removeUnknownRelic");
            if (Ui::ButtonWidth(label.c_str()) > ImGui::GetContentRegionAvail().x)
                label = IconLabel(ICON_FA_TRASH_CAN, I18n::Tr("keep_unknown_remove_short"), "removeUnknownRelic");
            if (Ui::SubtleButton(label.c_str())) { std::erase_if(relics_.keep, unknownId); MarkSettingsChanged(); }
        }
        if (!open) return;
        ImGui::Indent();
        if (relics_.keep.empty()) Ui::Hint(I18n::Tr("relic_keep_none"));
        if (relics_.keep.size() > 1) {
            const char* minLabel = I18n::Tr("keep_min_matched");
            const Ui::LabelColumn col({minLabel});
            col.Row(minLabel);
            relics_.minMatched = std::clamp(relics_.minMatched, 1, kMaxRelicAffixes);
            const std::string format = SliderFormat(I18n::TrF("keep_min_matched_format",
                { { "value", kNumberMark }, { "total", Num(static_cast<long long>(relics_.keep.size())) } }));
            ImGui::SliderInt("###relicMinMatched", &relics_.minMatched, 1, kMaxRelicAffixes, format.c_str(),
                             ImGuiSliderFlags_AlwaysClamp);
            if (ImGui::IsItemDeactivatedAfterEdit()) MarkSettingsChanged();
            Ui::Tip(I18n::Tr("relic_min_matched_tip"));
        }
        // The modifiers of the ticked kinds (of every kind while none is ticked), and the ticked ones always.
        const uint32_t kinds = TickedRelicKinds();
        for (const bool prefix : {true, false}) {
            ImGui::PushStyleColor(ImGuiCol_Text, Ui::Colors().Accent);
            ImGui::TextUnformatted(prefix ? I18n::Tr("relic_keep_prefixes") : I18n::Tr("relic_keep_suffixes"));
            ImGui::PopStyleColor();
            for (const auto& filter : kRelicFilters) {
                if (filter.prefix != prefix) continue;
                const std::string id(filter.id);
                const auto at = std::find(relics_.keep.begin(), relics_.keep.end(), id);
                bool selected = at != relics_.keep.end();
                if (!selected && kinds != 0 && (filter.bases & kinds) == 0) continue;
                const TickRow row = WrappedTick(id.c_str(), RelicText(filter.texts), selected);
                if (row.toggled) {
                    if (selected) relics_.keep.push_back(id);
                    else relics_.keep.erase(at);
                    MarkSettingsChanged();
                }
                if (row.hovered) RowTip(I18n::TrF("relic_keep_found_on", { { "kinds", KindsOf(filter) } }));
            }
        }
        ImGui::Unindent();
    }
    static std::string KindsOf(const TabletReforge::RelicData::RelicFilter& filter) {
        std::string names;
        for (size_t i = 0; i < TabletReforge::kRelicBases.size(); ++i) {
            if (!TabletReforge::BenchTakesBase(i) || !(filter.bases >> i & 1)) continue;
            if (!names.empty()) names += ", ";
            names += RelicText(TabletReforge::kRelicBases[i].names);
        }
        return names;
    }

    void DrawDiagnostics() {
        if (Ui::BeginDiagnostics(I18n::Tr("diag_tip"))) {
            Ui::Hint(I18n::Tr("diag_hint"));
            ImGui::Spacing();
            const std::string sampleMs = Num(TabletReforgeGuards::kDebugSampleMs);
            const std::string limitMb = Num(TabletReforgeGuards::kDebugFileLimitMb);
            if (!controller_.DebugCaptureActive()) {
                // Samples are taken while the plugin runs (its overlay tick).
                ImGui::BeginDisabled(!running_);
                if (Ui::SubtleButton(IconLabel(ICON_FA_CIRCLE_DOT, I18n::Tr("diag_start"), "debugStart").c_str()))
                    controller_.StartDebugCapture(DirectoryPath());
                ImGui::EndDisabled();
                Ui::Tip(running_ ? I18n::TrF("diag_start_tip", { { "ms", sampleMs }, { "mb", limitMb } }).c_str()
                                : I18n::Tr("diag_not_enabled"));
            } else {
                if (Ui::SubtleButton(IconLabel(ICON_FA_STOP, I18n::Tr("diag_stop"), "debugStop").c_str()))
                    controller_.StopDebugCapture();
                Ui::Tip(I18n::Tr("diag_stop_tip"));
                ImGui::SameLine();
                Ui::StatusPill(I18n::Tr("diag_recording"), ImGui::ColorConvertFloat4ToU32(Ui::Colors().Success));
            }
            if (controller_.DebugStatus().key)
                StatusLine(Msg::Render(controller_.DebugStatus(), I18n::Tr), controller_.DebugFailed());
            const std::string path = PathToUtf8(DirectoryPath() / "config" / "tablet-reforge-live-debug.txt");
            Ui::Hint(I18n::TrF("diag_file", { { "path", path }, { "ms", sampleMs } }).c_str());
            Ui::EndDiagnostics();
        }
        ImGui::Spacing();
    }

    void SubscribeFrames() {
        if (frameToken_.Valid()) return;
        frameToken_ = const_cast<PluginSDK::EventsService&>(ctx()->Events).OnFrame([this] {
            if (!drawing_.StoppedAtFrameEnd(Clock::now())) return;
            try { controller_.DrawingStopped(); } catch (...) {}   // out of memory: the input is released by then
        });
    }
    void UnsubscribeFrames() {
        if (!frameToken_.Valid()) return;
        const_cast<PluginSDK::EventsService&>(ctx()->Events).Unsubscribe(frameToken_);
        frameToken_ = {};
    }

public:
    const char* GetName() const override { return "Tablet Reforge"; }
    bool WantsOverlay() const override { return true; }

    // The host's autosave skips a disabled plugin, and an unload or a quit may follow at once.
    ~TabletReforgePlugin() override {
        if (settingsDirty_) SaveSettings();
    }

    void OnEnable(bool) override {
        if (!HostCompatible()) return;
        // A change made in the tab while the plugin was disabled (still waiting for its write) is written,
        // never replaced by the file's older values.
        if (!loaded_) LoadSettings();
        else if (settingsDirty_) SaveSettings();
        controller_.Reset(ctx(), false);
        running_ = true;
    }

    void OnDisable() override {
        running_ = false;
        UnsubscribeFrames();
        controller_.Reset(ctx(), true);
        if (settingsDirty_) SaveSettings();   // the host saves right before OnDisable too
    }

    // The host calls this once a minute, when the plugin is turned off and at exit; PumpSettingsSave calls it
    // for the debounced write. Only settings that differ from the file are written (SettingsFile::Save).
    void SaveSettings() override {
        // Never write before the file was read: the defaults would replace the user's choices.
        if (!loaded_) return;
        using Saved = TabletReforgeSettings::SettingsFile::Saved;
        const bool failedBefore = settingsFile_.Guard().WriteFailed();
        Saved saved = Saved::Failed;
        try { saved = settingsFile_.Save(SettingsPath(), SettingsText(), Clock::now()); } catch (...) {}
        if (saved == Saved::Held) return;   // a change made meanwhile stays pending
        settingsDirty_ = saved == Saved::Failed;
        if (saved == Saved::Failed && !failedBefore)
            ctx()->Log.Warn("TabletReforge: could not save config/settings.json; it is tried again.");
        else if (saved == Saved::Written && failedBefore)
            ctx()->Log.Info("TabletReforge: config/settings.json is saved again.");
    }

    void DrawSettings() override {
        if (!ctx()->ImGuiContext) return;   // incompatible host: no ImGui context to draw into
        ImGui::SetCurrentContext(static_cast<ImGuiContext*>(ctx()->ImGuiContext));
        if (!HostCompatible()) {
            Ui::Hint(I18n::Tr("settings_incompatible"));
            return;
        }
        // Drawn whenever the plugin is loaded; the settings file is read before anything is shown.
        if (!loaded_) LoadSettings();
        PumpSettingsSave();
        ImGui::PushID("TabletReforge");
        ImGui::Spacing();
        DrawCycleCard();
        const bool twoColumns = Ui::WideEnoughForTwoColumns() &&
            ImGui::BeginTable("##layout", 2, ImGuiTableFlags_SizingStretchSame);
        if (twoColumns) {
            ImGui::TableNextColumn();
            DrawCategoriesCard();
            ImGui::TableNextColumn();
            DrawWithdrawalCard();
            ImGui::EndTable();
        } else {
            DrawCategoriesCard();
            DrawWithdrawalCard();
        }
        DrawKeepFiltersCard();
        DrawRelicsCard();
        DrawDiagnostics();
        ImGui::Spacing();
        Ui::Hint("Originally created by v1sualxD, based on Tablet Helper by Omer Faruk ARPA. Maintained by POEFixer. GPL-3.0.");
        ImGui::Spacing();
        ImGui::PopID();
    }

    void DrawUI() override {
        if (!running_ || !ctx()->ImGuiContext) return;
        ImGui::SetCurrentContext(static_cast<ImGuiContext*>(ctx()->ImGuiContext));
        controller_.Tick(ctx(), DirectoryPath());
        if (controller_.Busy()) {
            drawing_.Drawn(Clock::now());
            SubscribeFrames();
        } else {
            UnsubscribeFrames();
        }
        PumpSettingsSave();

        // Shown only while a cycle runs and a few seconds after it. It never takes the mouse while the cycle
        // drives input, so it cannot catch one of the cycle's own clicks.
        const auto now = Clock::now();
        const bool cycleActive = controller_.Busy() || controller_.StashCycleActive();
        if (cycleActive) { statusEverActive_ = true; statusLastActive_ = now; }
        const auto sinceActive = std::chrono::duration_cast<std::chrono::milliseconds>(now - statusLastActive_).count();
        if (!TabletReforgeGuards::StatusWindowVisible(cycleActive, statusEverActive_, sinceActive)) return;
        if (!ctx()->Game.IsInGame() || !ctx()->Game.IsForeground()) return;

        PluginSDK::InfoWindowOptions o;
        o.id = "status";
        o.title = nullptr;
        o.flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                  ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings;
        if (cycleActive) o.flags |= ImGuiWindowFlags_NoMouseInputs;
        o.defaultPos = ImVec2(12.0f, 12.0f);
        PluginSDK::InfoWindow window(ctx()->Overlay, o);
        if (!window) return;
        // A long line (most translations are longer than English) wraps instead of widening
        // the window across the game.
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
        ImGui::TextUnformatted(StatusText().c_str());
        ImGui::PopTextWrapPos();
        if (controller_.Busy()) ImGui::TextUnformatted(I18n::Tr("overlay_esc_stop"));
    }
};

extern "C" PLUGIN_API PluginSDK::Plugin* CreatePlugin() { return new TabletReforgePlugin(); }
extern "C" PLUGIN_API void DestroyPlugin(PluginSDK::Plugin* plugin) { delete plugin; }
