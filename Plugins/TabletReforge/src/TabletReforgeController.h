#pragma once
// The automatic stash -> Reforging Bench -> stash cycle. Runs on the render thread from the plugin's
// DrawUI (Tick): every host read here costs frame time, so idle ticks read nothing and the cycle's
// readings are cached per item (mods) and per page (the Tablet stash UI). Every input goes through
// SendInput with the guards of CycleGuards.h (pure, tested by tests/CycleGuardsTests.cpp).
#include "ItemRects.h"
#include "TabletEligibility.h"
#include "InventoryContents.h"
#include "ReforgeInputs.h"
#include "TabletIdentity.h"
#include "TabletMatch.h"
#include "ReforgeUiDiscovery.h"
#include "TabletStashDiscovery.h"
#include "TooltipCheck.h"
#include "GameText.h"
#include "CycleGuards.h"
#include "StatusText.h"
#include <Windows.h>
#include <chrono>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <unordered_set>
#include <utility>


namespace TabletReforge {
using TabletHelper::ConfigAccepts;
using TabletHelper::GridDrawn;
using TabletHelper::HasItemRects;
using TabletHelper::NormalizeIdentifier;
using TabletHelper::ParsedTablet;
using TabletHelper::ParseTypeOnly;
using TabletHelper::ResolveItemRect;
// Status lines and Stop reasons are lang/en.json keys with arguments, translated when drawn
// (StatusText.h); the debug files render them in English.
namespace Msg = TabletReforgeText;
class TabletReforgeController {
    using Clock = std::chrono::steady_clock;
    // The plugin's version for the diagnostic file headers: POEFIXER_PLUGIN_INFO in
    // TabletReforge.cpp is its one source.
    static const char* PluginVersion() {
        const PluginInfoAbi* info = PluginSDK_GetInfo();
        return info && info->version ? info->version : "unknown";
    }
    static int64_t MsBetween(Clock::time_point from, Clock::time_point to) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(to - from).count();
    }
    // What a walk of the stash interface found, as the debug recording names it.
    static const char* TabletWalkName(TabletReforgeGuards::TabletWalk walk) {
        switch (walk) {
            case TabletReforgeGuards::TabletWalk::Targets: return "tablets_pane";
            case TabletReforgeGuards::TabletWalk::PaneOnly: return "tablets_pane_drawing";
            case TabletReforgeGuards::TabletWalk::SubtabButton: return "other_subtab";
            case TabletReforgeGuards::TabletWalk::NoPane: return "no_pane";
            case TabletReforgeGuards::TabletWalk::OtherPane: return "other_pane";
            case TabletReforgeGuards::TabletWalk::Unjudged: break;
        }
        return "unjudged";
    }
    enum class Phase { Idle, InitialScan, Transfer, WaitTransfer, Forge, WaitForge, WaitResult };
    enum class StashStage { Idle, PendingStart, NavigateTab, NavigateCategory, NavigatePage, AwaitPage,
        ReadPage, WaitPull, CheckTabletTooltip, WaitTabletClipboard, Deposit, WaitDeposit, Finished,
        CloseStashForBench, WaitStashClosed, FindBench, WaitBenchOpen, ForgePass,
        CloseBenchForStash, WaitBenchClosed, FindStash, WaitStashOpen };
    Phase phase_ = Phase::Idle;
    uint64_t identityCacheArea_ = ~0ull, identityCacheStamp_ = 0;
    std::map<uintptr_t, ReforgeItem> identityCache_;
    std::map<uintptr_t, ParsedTablet> parsedCache_;
    // What one read of an item's mods gives the cycle, kept per item (ItemReadCache: the same
    // address, path, base type and stack size): the bag and the stash pages are read every scan,
    // their mods once per item.
    struct ModsReading {
        int rarity = 0, level = 0;
        bool identified = false, corrupted = false, sanctifiedMarker = false;
        ParsedTablet parsed;
        std::string signature;
    };
    ItemReadCache<ModsReading> modsCache_;
    // The bag's inventory id (the host's MainInventory1): the modsCache_ entries of bag items.
    static constexpr int kBagInventoryId = 1;
    // The bag reading modsCache_ was last swept against (ForgetDepartedBagItems), and the addresses a
    // bag reading since the last Bag() rebuild no longer listed (never carried over by Bag()).
    uint64_t sweptBagStamp_ = 0;
    std::unordered_set<uintptr_t> bagDeparted_;
    // The last bag stamp another inventory's scan overtook (NewerScanElsewhere).
    uint64_t overtakenBagStamp_ = 0;
    // The tablets this cycle never uses as an input: found Sanctified (any source) and its results.
    CycleExclusions exclusions_;
    bool pending_ = false;
    uint64_t area_ = 0, stamp_ = 0;
    HWND window_ = nullptr;
    LONG width_ = 0, height_ = 0;
    std::optional<BenchTargets> targets_;
    std::optional<TabletStashTargets> stashTargets_;
    StashStage stashStage_ = StashStage::Idle;
    bool stashCycle_ = false, stashInputMode_ = false, stashDepositInit_ = false;
    bool stashInventorySeeded_ = false;
    // The start checks (filtered-out bag tablets returned, a full bag refused) ran this cycle.
    bool stashStartChecked_ = false;
    static constexpr int kInitialStashOpenDelayMs = 224;
    bool stashResumeForDeposit_ = false;
    uint8_t stashRarityMask_ = 0;
    std::vector<std::string> stashCategories_;
    std::string stashTabName_;   // the "tablet stash tab name" setting, fixed for one cycle ("" = automatic)
    static constexpr const char* kNoTabletTabStatus = Msg::Key("status_no_tablet_tab");
    std::vector<TabletHelperConfig::TypeConfig> stashTypeRules_;
    size_t stashCategory_ = 0, stashPage_ = 0;
    std::optional<ReforgeItem> stashPendingItem_;
    int stashPulledX_ = -1, stashPulledY_ = -1;   // the stash cell the withdrawal click was sent to
    std::optional<uintptr_t> stashDepositItem_;
    std::map<uintptr_t, ReforgeItem> stashExpectedBag_;
    std::unordered_set<uintptr_t> stashSessionAddresses_;
    std::unordered_set<uintptr_t> stashSkippedAddresses_;
    int stashUiCategory_ = -1, stashUiPage_ = -1;
    // The shown page's inventory (0: none bound). Bound only by AwaitPage, from a reading with the page's
    // grid that a full scan begun after the page click measured (pageBindScans_); dropped at every page,
    // category or subtab click and after a pause. pageSight_ judges each later reading of it.
    int stashInventoryId_ = 0;
    TabletReforgeGuards::ScansSinceMark pageBindScans_;
    TabletReforgeGuards::PageSight pageSight_;
    // When AwaitPage first saw the page click done ({}: not yet); the proof begins kPageSettleMs later.
    // pageWalked_: the page's UI was walked after the proof became ready (its cells); pageTriedFresh_: the
    // scan count the last binding attempt saw (one attempt per new scan, whatever the walk throttle).
    Clock::time_point pageClickDoneAt_{};
    bool pageWalked_ = false, pageMatchFailed_ = false;
    int pageTriedFresh_ = -1;
    static constexpr int kPageSettleMs = 100;
    // The host's full scan (every inventory shown is measured): the only scan that measures a page whose
    // inventory is not known yet.
    static constexpr int kFullScanId = -1;
    uint64_t stashBagStamp_ = 0;
    std::optional<PluginSDK::Inventory> stashPageInventorySnapshot_;
    int stashPullRetries_ = 0, stashDepositRetries_ = 0;
    int stashEmptyConfirmCategory_ = -1, stashEmptyConfirmPage_ = -1;
    Clock::time_point stashEmptyConfirmAt_{};
    // stashPageRefreshAt_: the last full walk of the Tablet stash UI ({}: walk at the next read).
    // stashMatchFailedAt_: since when the page has not matched the host's inventory ({}: it matches).
    Clock::time_point stashActionAt_{}, stashPageRefreshAt_{}, stashMatchFailedAt_{};
    bool stashFromExhaustion_ = false;
    bool stashDepositIneligibleOnly_ = false;
    size_t identityReadMisses_ = 0, identityCarried_ = 0;
    Clock::time_point transferMismatchAt_{};
    uint64_t transferMismatchStamp_ = 0;
    int transferMismatchScans_ = 0;
    std::map<uintptr_t, ReforgeItem> expected_;
    std::vector<ReforgeBatch> batches_;
    size_t batch_ = 0, item_ = 0;
    Clock::time_point actionAt_{}, deadline_{}, nextScan_{};
    static constexpr const char* kIdleStatus = Msg::Key("status_idle");
    Msg::Line status_ = Msg::TrF(kIdleStatus);
    // The pause before each tablet moved from the bag into the bench: 9/40 of the requested delay
    // (about 4.4 times shorter): a requested 10..1900 ms becomes a 10..428 ms pause. The click itself
    // keeps its pulse length.
    static int FasterTransferDelayMs(int delayMs) {
        const int bounded = std::clamp(delayMs, 10, 1900);
        return std::clamp((bounded * 9 + 20) / 40, 10, 1900);
    }
    static constexpr int kActionDelayMs = 142;
    int inputTransferDelayMs_ = 142;
    // Let the reforger finish producing its result before the first pickup click.
    static constexpr int kForgeResultReadyPauseMs = 1415;
    enum class InputPhase { Idle, Hover, ModifierDown, ButtonDown, ButtonUp, ModifierUp };
    InputPhase inputPhase_ = InputPhase::Idle;
    bool ownedCtrl_ = false, ownedButton_ = false, queuedCtrl_ = false;
    Clock::time_point inputDue_{};
    int inputPulseMs_ = 40;
    int activeInputPulseMs_ = 40;
    static constexpr int kNormalClickPulseMs = 40;
    static constexpr int kHoverBeforeClickMs = 132;
    static constexpr int kStashTabletHoverMs = 28;
    enum class WorldClickPhase { Idle, Hover, ButtonDown };
    WorldClickPhase worldClickPhase_ = WorldClickPhase::Idle;
    // The last ClickWorldPoint refused because a game panel lies over the world (GamePanelOpen).
    bool worldClickPanelBlocked_ = false;
    POINT worldClickScreen_{};
    Clock::time_point worldClickDue_{};
    // The world click's button goes down only after fresh readings of the mouse cursor's
    // inventory show no held item (a click on the floor would drop it), and, for the stash or the
    // bench object, after fresh readings of the bag found the inventory panel closed.
    TabletReforgeGuards::CursorHoldCheck worldCursorCheck_;
    bool worldCursorVerified_ = false;
    TabletReforgeGuards::PanelClosedCheck worldPanelCheck_;
    bool worldPanelVerified_ = false;
    Clock::time_point worldCursorDeadline_{};
    // The bag's readings as the reading that took each stamp measured them (CycleGuards.h
    // BagReadingMemo: a kept copy after another inventory's scan carries no geometry of its own), and
    // what the latest reading the plugin made shows (ReadBag).
    TabletReforgeGuards::BagReadingMemo bagMemo_;
    TabletReforgeGuards::BagSight bagSight_;
    // At most one targeted inventory scan outstanding at the host (CycleGuards.h ScanSequencer).
    TabletReforgeGuards::ScanSequencer scans_;

    // The pending UI/item click: the screen point the cursor was moved to (the drift check
    // before a button goes down), and how far the last click had got when a focus change interrupted it
    // (an interrupted click is never sent again: TabletReforgeGuards::AfterStashPause decides the step).
    POINT inputScreen_{};
    // The stash controls the UI/item click in flight is meant for (a category or page button and the
    // stash grid, the grid of a withdrawal): each must still be the live, visible control right before the
    // click's Ctrl or button goes down (PumpInput), else nothing more goes down and the stash is selected
    // again (AbortStashUiClick). Empty: no such check (the bench, the bag).
    std::vector<BenchNode> inputLiveTargets_;
    TabletReforgeGuards::PausedClick pausedClick_ = TabletReforgeGuards::PausedClick::None;
    // The mouse cursor is proven empty again before the next stash, bag or bench click
    // (TabletReforgeGuards::RunPendingCursorProof): after a pause of any stash step (the click that
    // brought the game back may have picked an item up), once the stash opened for the cycle and once a
    // bench pass begins (the character walked meanwhile). After a pause a withdrawal that may have
    // reached the game is only confirmed (no retry click), and the page is selected again after it.
    bool proveCursorBeforeClick_ = false, pullAfterPause_ = false;

    // Step watchdog (waits without input end after kStepTimeoutMs in the game) and the
    // budgets of the loops that send input (kMaxClickAttempts each).
    TabletReforgeGuards::StepClock stepClock_;
    StashStage stepStage_ = StashStage::Idle;
    TabletReforgeGuards::AttemptBudget benchClicks_, stashClicks_, hoverTries_;
    // The Tablet stash tab's clicks and, the host unable to tell the shown tab, the pane the walk confirmed
    // (CycleGuards.h TabletTabSelection): one stash visit's worth, reset when the visit ends.
    TabletReforgeGuards::TabletTabSelection tabSelection_;
    // The clicks on the Tablets subtab while another subtab of the Fragment tab is shown (reset once the
    // Tablets pane is found), and the stash UI clicks dropped because their control changed before the
    // press (reset once a page is bound).
    TabletReforgeGuards::AttemptBudget subtabClicks_, uiClickAborts_;
    // The Tablets subtab button the last walk found while the Tablets pane was hidden
    // (TabletStashDiscovery.h FindTabletsSubtabButton), and the last click on it: the next one waits
    // kSubtabClickSettleMs (the walks in between find the pane once the game shows it).
    std::optional<BenchNode> tabletsSubtabButton_;
    Clock::time_point subtabClickAt_{};
    static constexpr int kSubtabClickSettleMs = 600;
    // What the last walk of the stash interface found (AttachTabletStash).
    TabletReforgeGuards::TabletWalk lastTabletWalk_ = TabletReforgeGuards::TabletWalk::Unjudged;
    uintptr_t hoverItem_ = 0;
    float lastAttemptX_ = 0, lastAttemptY_ = 0;
    bool lastAttemptValid_ = false;

    // The StashObjects entity scan this plugin asked for: held while the cycle looks for the stash
    // object, cleared once the stash is open and when the cycle ends.
    TabletReforgeGuards::ScanFlagLease scanFlags_;
    const PluginSDK::Context* ctx_ = nullptr;
    bool stashDiscoveryWritten_ = false;   // tablet-stash-discovery.txt: once per cycle start
    // The automatic tab choices this cycle found to show no Tablets subtab (TabletTabStep::NoTabletsSubtab),
    // each by the host's tab index and its name: GameText::SelectTabletStashTab skips the listed tab with
    // both (another tab of the same name is still tried), so the next tab named like Tablets or Fragments is.
    std::vector<std::pair<int, std::string>> rejectedTabs_;
    // The last Tablet stash walk (AttachTabletStash) for the Diagnostics recording: its node count, the
    // budget it left, the visible nodes the depth limit dropped (ReadUi) and the UI scale of its floors.
    struct StashWalkStats { size_t nodes = 0; int budgetLeft = 0; int depthCut = 0; float uiScale = 1.f; };
    StashWalkStats lastStashWalk_;
    int walkDepthCut_ = 0;   // ReadUi: visible nodes below the depth limit since the walk began
    // While a recording runs: the last walk that found no Tablet stash targets, written to
    // tablet-stash-discovery.txt when the cycle stops (the first failing walk can be a frame in passing).
    std::vector<BenchNode> failedStashWalk_;
    int failedStashWalkBudget_ = 0;
    StashWalkStats failedStashWalkStats_;   // that walk's own figures and verdict, for the dump's header
    TabletReforgeGuards::TabletWalk failedStashWalkVerdict_ = TabletReforgeGuards::TabletWalk::Unjudged;
    std::filesystem::path pluginDirectory_;

    // The plugin's own Escape (closing the stash, the bench or a POEFixer window): the stop key
    // ignores it (TabletReforgeGuards::IsUserEscape) until the key was read up once after it.
    bool ownEscapeSent_ = false;
    bool escUpSinceOwnEscape_ = true;
    Clock::time_point ownEscapeAt_{};

    // The hovered stash tablet's tooltip: the verdict and the remembered tooltip element (TooltipCheck.h).
    TooltipJudge tooltipJudge_;
    // The stash tablet being checked: the screen point and the stash cell the cursor was moved to
    // (ReadPage). The tooltip and the copied text are that tablet's only while the cursor is still
    // there (CursorAtHover); hoverPaused_: the game lost the focus since the hover (the tablet is then
    // hovered again instead of the cycle stopping).
    POINT hoverScreen_{};
    int hoverSlotX_ = -1, hoverSlotY_ = -1;
    bool hoverPaused_ = false;
    // The hovered tablet's checks: its tooltip was not found (the copied text decides; the UI is not
    // walked again for it), and it was proven not Sanctified (tooltip or copied text).
    bool tooltipAbsent_ = false, pendingCleared_ = false;

    // The item on the mouse cursor (inventory 13), proven empty by two readings taken since the proof
    // began (TabletReforgeGuards::CursorHoldCheck): at the start checks and before a withdrawal, a
    // deposit, a bench transfer or a result is taken as done. Any input the plugin sends ends a running
    // proof (the next one begins after it).
    TabletReforgeGuards::CursorHoldCheck cursorProof_;
    bool cursorProofActive_ = false;
    Clock::time_point cursorProofBegan_{}, cursorProofDeadline_{};
    // A proof that came out empty stands while no input was sent since, kCursorProofValidMs at most
    // (the step may wait for a measured bag reading after it without proving again).
    bool cursorProven_ = false;
    Clock::time_point cursorProvenAt_{};
    // A proof usually takes two scans (tens of ms): the status line names it only when it lasts.
    static constexpr int kCursorProofStatusMs = 300;

    // The last walk of the Tablet stash UI (8000 nodes on the render thread): never again sooner than
    // kStashRewalkMs, whatever step asks for it (StashWalkDue).
    Clock::time_point stashWalkAt_{};
    // The last search for the Reforging Bench in the world (entities, then its label in the UI).
    Clock::time_point benchSearchAt_{};
    // Consecutive walks that found no open Reforging Bench (SeeBench): closed only after two.
    int benchClosedReadings_ = 0;
    // What the world click in flight targets: the stash or the bench object (its button goes down only
    // with the inventory panel proven closed and the object still where the cursor was moved), a UI
    // button of a walk (UiButton, worldClickNode_: the Tablets subtab; its button goes down only while it
    // is still the live control), or a stash tab button the host names (StashTab, worldClickTab_: its
    // button goes down only while the stash is open and the host still lists that tab, or the toggle, on
    // screen over the clicked point). worldClickClient_: the client point the object was projected to.
    // None: no target named, nothing goes down.
    enum class WorldTarget { None, Stash, Bench, UiButton, StashTab };
    static bool IsWorldObject(WorldTarget target) { return target == WorldTarget::Stash || target == WorldTarget::Bench; }
    WorldTarget worldClickTarget_ = WorldTarget::None;
    POINT worldClickClient_{};
    BenchNode worldClickNode_;
    struct StashTabClick { bool toggle = false; int index = -1; std::string name; };
    StashTabClick worldClickTab_;
    // ReadPage's hover attempts: a refused one waits before the next (CycleGuards.h HoverThrottle); the
    // same for the search and click of the stash object in PendingStart and FindStash (kWorldClickRetryMs).
    TabletReforgeGuards::HoverThrottle hoverThrottle_, worldClickThrottle_;
    // The tooltip said "not Sanctified" once: a second look at tooltipConfirmAt_ must agree
    // (TooltipCheck.h TooltipJudge::Confirm).
    bool tooltipConfirmDue_ = false;
    Clock::time_point tooltipConfirmAt_{};

    bool debugRecording_ = false;
    std::ofstream debugLog_;
    Clock::time_point debugStarted_{}, debugNextSample_{};
    std::string lastTooltipScanSummary_ = "not run";
    std::string lastTooltipBaselineSummary_ = "not run";
    struct ClipboardFormatSnapshot { UINT format = 0; std::vector<unsigned char> bytes; };
    std::vector<ClipboardFormatSnapshot> clipboardBackup_;
    DWORD clipboardSequenceBeforeCopy_ = 0;
    DWORD clipboardSequenceAfterCopy_ = 0;   // the clipboard's sequence right after the game's copy
    Clock::time_point clipboardDeadline_{};
    // Until when a busy restore or a busy text read of the held snapshot is tried again.
    Clock::time_point clipboardRetryDeadline_{};
    // A snapshot kept after the check ended, waiting for the game's copy (ApplyClipboardSettle); when the
    // clipboard was first seen changed since the Ctrl+C ({}: not yet); the hovered tablet's base name
    // (normalized), recorded at the Ctrl+C: only a copied text naming it is ever restored over.
    bool clipboardSettlePending_ = false, clipboardChangeSeen_ = false;
    Clock::time_point clipboardChangeSeenAt_{};
    std::string clipboardSettleBase_;
    // Until when the snapshot waits for a late copy of the game (kClipboardLateCopyMs after the Ctrl+C),
    // and the game's process at the Ctrl+C: the clipboard's writer is judged against it (no SDK call, so
    // the settle can run while the plugin is disabled or destroyed).
    Clock::time_point clipboardLateDeadline_{};
    DWORD clipboardGamePid_ = 0;
    bool clipboardSnapshotValid_ = false;
    Msg::Line clipboardReadFailure_;
    Clock::time_point nextStashScan_{};

    // ---- input state -------------------------------------------------------------------------

    static TabletReforgeGuards::HeldInput ReadHeldInput() {
        const auto down = [](int key) { return (::GetAsyncKeyState(key) & 0x8000) != 0; };
        TabletReforgeGuards::HeldInput held;
        held.leftCtrl = down(VK_LCONTROL);
        held.rightCtrl = down(VK_RCONTROL);
        held.shift = down(VK_SHIFT);
        held.alt = down(VK_MENU);
        held.win = down(VK_LWIN) || down(VK_RWIN);
        held.leftButton = down(VK_LBUTTON);
        held.rightButton = down(VK_RBUTTON);
        held.otherButton = down(VK_MBUTTON) || down(VK_XBUTTON1) || down(VK_XBUTTON2);
        return held;
    }
    // The root window under the mouse cursor is the game's (no POEFixer pane, menu window or other
    // program in between): a button that goes down now lands in the game.
    static bool CursorOverGame(const PluginSDK::Context* c) {
        POINT cursor{};
        if (!c || !::GetCursorPos(&cursor)) return false;
        const HWND under = ::WindowFromPoint(cursor);
        const HWND root = under ? ::GetAncestor(under, GA_ROOT) : nullptr;
        return TabletReforgeGuards::ClickTargetIsGame(reinterpret_cast<uintptr_t>(root),
            reinterpret_cast<uintptr_t>(c->Game.GetGameWindow()));
    }
    bool SendEscape() {
        INPUT input[2]{};
        input[0].type = INPUT_KEYBOARD; input[0].ki.wVk = VK_ESCAPE;
        input[1].type = INPUT_KEYBOARD; input[1].ki.wVk = VK_ESCAPE; input[1].ki.dwFlags = KEYEVENTF_KEYUP;
        const bool sent = ::SendInput(2, input, sizeof(INPUT)) == 2;
        if (sent) { ownEscapeSent_ = true; escUpSinceOwnEscape_ = false; ownEscapeAt_ = Clock::now(); ResetCursorProof(); }
        return sent;
    }
    // The mouse cursor is still on the stash tablet being checked (the point ReadPage moved it to).
    bool CursorAtHover() const {
        POINT cursor{};
        return ::GetCursorPos(&cursor) &&
            TabletReforgeGuards::CursorWithin(cursor.x, cursor.y, hoverScreen_.x, hoverScreen_.y);
    }

    // ---- inventory scans ---------------------------------------------------------------------

    // The bag (inventory 1) as the plugin reads it everywhere: every reading goes through the memo, so
    // a kept copy is told from a measured reading (bagSight_ says what this one shows).
    PluginSDK::InventorySnapshot ReadBag(const PluginSDK::Context* c) {
        auto snapshot = c->Inventory.ReadSnapshot(1);
        const bool usable = snapshot.Ready && snapshot.AreaChangeCounter == area_;
        const auto& inv = snapshot.Value;
        const bool valid = usable && inv.Grid.Valid && inv.Grid.CellSize > 1.f;
        RECT client{};
        const HWND gameWindow = c->Game.GetGameWindow();
        const bool drawn = valid && gameWindow && ::GetClientRect(gameWindow, &client) &&
            GridDrawn(inv, static_cast<float>(client.right), static_cast<float>(client.bottom));
        bagSight_ = bagMemo_.Observe(usable, snapshot.ScanStamp, valid, drawn,
            [&] { return NewerScanElsewhere(c, snapshot.ScanStamp); });
        if (usable) ForgetDepartedBagItems(snapshot);
        return snapshot;
    }
    // Another inventory that a targeted scan reads (the player's equipment, the mouse cursor, the map
    // slot, the Ritual shop: other plugins scan them by id; the stash page the cycle is bound to) was
    // scanned at or after the bag's scan `stamp` (stamps are scan-start times): a bag reading first seen
    // now may be a kept copy of that scan's reading, its geometry dropped (CycleGuards.h BagReadingMemo,
    // kForeignScanFirstId). Only small inventories are read (a few items each), once per new bag stamp
    // without a grid; stamps only grow, so a bag stamp found overtaken once stays so.
    bool NewerScanElsewhere(const PluginSDK::Context* c, uint64_t stamp) {
        if (stamp != 0 && stamp == overtakenBagStamp_) return true;
        std::vector<uint64_t> stamps;
        const auto add = [&](int id) {
            const auto reading = c->Inventory.ReadSnapshot(id);
            if (reading.Ready) stamps.push_back(reading.ScanStamp);
        };
        for (int id = TabletReforgeGuards::kForeignScanFirstId; id <= TabletReforgeGuards::kForeignScanLastId; ++id) add(id);
        add(TabletReforgeGuards::kRitualShopInventoryId);
        if (stashInventoryId_ > 0) add(stashInventoryId_);
        const bool newer = TabletReforgeGuards::AnyScanAtOrAfter(stamps, stamp);
        if (newer) overtakenBagStamp_ = stamp;
        return newer;
    }
    // The game reuses a freed item's memory (TabletIdentity.h ItemReadCache): once per new bag reading,
    // what was read of an address the reading no longer lists is forgotten, so the next item at that
    // address (a reforge result where an input was) is read, never answered with the item before it.
    void ForgetDepartedBagItems(const PluginSDK::InventorySnapshot& snapshot) {
        if (snapshot.ScanStamp == 0 || snapshot.ScanStamp == sweptBagStamp_) return;
        sweptBagStamp_ = snapshot.ScanStamp;
        std::unordered_set<uintptr_t> listed;
        for (const auto& item : snapshot.Value.Items) listed.insert(item.Address);
        modsCache_.Sweep(kBagInventoryId, [&](uintptr_t address) { return listed.contains(address); });
        for (const auto& [address, identity] : identityCache_) {
            (void)identity;
            if (!listed.contains(address)) bagDeparted_.insert(address);
        }
    }
    // The stamp that answers a scan request of `inventoryId`. A full scan has no inventory of its own:
    // it is answered by the bag's (with the stash open the bag panel is shown, and every full scan then
    // reads it).
    uint64_t InventoryStamp(const PluginSDK::Context* c, int inventoryId) {
        const auto snapshot = inventoryId == 1 || inventoryId == kFullScanId ? ReadBag(c) : c->Inventory.ReadSnapshot(inventoryId);
        return snapshot.Ready ? snapshot.ScanStamp : 0;
    }
    // Sends the next wanted scan once the outstanding one was answered (ScanSequencer).
    void PumpScans(const PluginSDK::Context* c) {
        const int id = scans_.Pump(Clock::now(), [&](int inventoryId) { return InventoryStamp(c, inventoryId); });
        if (id) c->Inventory.Scan(id);
    }
    // A fresh reading of the inventory is wanted: asked for at once when no other is outstanding.
    void RequestScan(const PluginSDK::Context* c, int inventoryId) {
        scans_.Want(inventoryId);
        if (!scans_.Outstanding()) PumpScans(c);
    }

    // ---- the item on the mouse cursor ----------------------------------------------------------

    void ResetCursorProof() { cursorProofActive_ = false; cursorProven_ = false; }
    // Proves the mouse cursor holds no item: two readings of inventory 13 taken since the proof began
    // (it begins at the first call after the plugin's last input). Waiting until they came (at most
    // kCursorCheckTimeoutMs); Held as soon as a fresh reading shows an item.
    TabletReforgeGuards::CursorHold ProveCursorEmpty(const PluginSDK::Context* c) {
        using TabletReforgeGuards::CursorHold;
        const auto now = Clock::now();
        auto reading = c->Inventory.ReadSnapshot(TabletReforgeGuards::kCursorInventoryId);
        if (!cursorProofActive_) {
            cursorProof_.Begin(reading.Ready ? reading.ScanStamp : 0);
            cursorProofActive_ = true;
            cursorProofBegan_ = now;
            cursorProofDeadline_ = now + std::chrono::milliseconds(TabletReforgeGuards::kCursorCheckTimeoutMs);
        }
        RequestScan(c, TabletReforgeGuards::kCursorInventoryId);
        const auto result = cursorProof_.Observe(reading.Ready, reading.AreaChangeCounter == area_,
            reading.ScanStamp, reading.Value.Items.size(), now >= cursorProofDeadline_);
        if (result != CursorHold::Waiting) cursorProofActive_ = false;
        return result;
    }
    // ProveCursorEmpty for a step about to accept its input as done or to send the next one: true once
    // proven; false while it waits (the status names it) or after it stopped the cycle.
    bool CursorProvenEmpty(const PluginSDK::Context* c) {
        using TabletReforgeGuards::CursorHold;
        const auto now = Clock::now();
        if (TabletReforgeGuards::CursorProofStands(cursorProven_, MsBetween(cursorProvenAt_, now))) return true;
        cursorProven_ = false;
        switch (ProveCursorEmpty(c)) {
            case CursorHold::Empty: cursorProven_ = true; cursorProvenAt_ = now; return true;
            case CursorHold::Held: Stop(Msg::TrF("stop_item_on_cursor")); return false;
            case CursorHold::TimedOut: Stop(Msg::TrF("stop_cursor_unknown")); return false;
            case CursorHold::Waiting: break;
        }
        if (MsBetween(cursorProofBegan_, Clock::now()) >= kCursorProofStatusMs) status_ = Msg::TrF("status_check_cursor");
        return false;
    }
    // The inventory panel as the latest bag reading's own scan saw it (a kept copy says what the scan
    // it copies saw; no usable reading: Unknown). A click on the stash or the bench object in the world
    // could land on an open panel and pick an item up, so only Closed lets one start (the button itself
    // waits for fresh readings, PumpWorldClick).
    TabletReforgeGuards::BagPanel InventoryPanelState(const PluginSDK::Context* c) {
        ReadBag(c);
        return bagSight_.panel;
    }
    bool InventoryPanelSeenOpen(const PluginSDK::Context* c) {
        return InventoryPanelState(c) == TabletReforgeGuards::BagPanel::Open;
    }

    // ---- clipboard (the Ctrl+C fallback of the Sanctified check) -------------------------------

    // Moved: the cursor left the hovered tablet before the Ctrl+C (none was sent).
    enum class ClipboardStart { Started, Retry, Refused, Moved };
    // OpenClipboard fails while another program holds the clipboard open (a clipboard history, a
    // manager, an RDP session), usually for microseconds: a few tries in a row, no wait.
    static bool OpenClipboardRetrying() {
        for (int attempt = 0; attempt < 3; ++attempt)
            if (::OpenClipboard(nullptr)) return true;
        return false;
    }
    // The clipboard this plugin opened, closed when the scope ends, also when a copy throws: a clipboard
    // left open would block every program's copy and paste.
    class ScopedClipboard {
    public:
        ScopedClipboard() : open_(OpenClipboardRetrying()) {}
        ~ScopedClipboard() { Close(); }
        ScopedClipboard(const ScopedClipboard&) = delete;
        ScopedClipboard& operator=(const ScopedClipboard&) = delete;
        bool Open() const { return open_; }
        void Close() { if (open_) { ::CloseClipboard(); open_ = false; } }

    private:
        bool open_ = false;
    };
    // A clipboard data block locked for reading, unlocked when the scope ends.
    class ScopedGlobalLock {
    public:
        explicit ScopedGlobalLock(HANDLE handle)
            : handle_(static_cast<HGLOBAL>(handle)), data_(handle ? ::GlobalLock(static_cast<HGLOBAL>(handle)) : nullptr) {}
        ~ScopedGlobalLock() { if (data_) ::GlobalUnlock(handle_); }
        ScopedGlobalLock(const ScopedGlobalLock&) = delete;
        ScopedGlobalLock& operator=(const ScopedGlobalLock&) = delete;
        const void* Data() const { return data_; }

    private:
        HGLOBAL handle_ = nullptr;
        void* data_ = nullptr;
    };
    ClipboardStart BeginClipboardTabletRead(const PluginSDK::Context* c) {
        using TabletReforgeGuards::ClipboardFormatKind;
        // The Ctrl+C of an earlier check whose copy has not landed yet keeps the user's snapshot: no
        // new one is taken over it (it would hold that copy instead of the user's content).
        if (clipboardSettlePending_) ApplyClipboardSettle();
        if (clipboardSettlePending_) { clipboardReadFailure_ = Msg::TrF("clipboard_late_copy"); return ClipboardStart::Retry; }
        clipboardReadFailure_ = Msg::TrF("clipboard_not_ready");
        DropClipboardSnapshot();
        if (!Foreground(c) || !Ready(c)) return ClipboardStart::Retry;
        if (TabletReforgeGuards::AnyKeyOrButtonHeld(ReadHeldInput())) return ClipboardStart::Retry;

        clipboardReadFailure_ = Msg::TrF("clipboard_busy");
        ScopedClipboard clipboard;
        if (!clipboard.Open()) return ClipboardStart::Retry;
        // The content the snapshot holds, read while the clipboard is open (no write can come between).
        const DWORD sequenceAtSnapshot = ::GetClipboardSequenceNumber();
        // The owner of delay-rendered data answers GetClipboardData synchronously: a hung owner
        // would stall this frame.
        const HWND owner = ::GetClipboardOwner();
        if (owner && ::IsHungAppWindow(owner)) {
            clipboard.Close();
            clipboardReadFailure_ = Msg::TrF("clipboard_owner_hung");
            return ClipboardStart::Retry;
        }
        // Every format first, before any data is rendered: a handle-bearing one refuses the snapshot.
        std::vector<UINT> formats;
        for (UINT format = ::EnumClipboardFormats(0); format != 0; format = ::EnumClipboardFormats(format))
            formats.push_back(format);
        const bool dibAvailable = ::IsClipboardFormatAvailable(CF_DIB) || ::IsClipboardFormatAvailable(CF_DIBV5);
        for (const UINT format : formats) {
            if (TabletReforgeGuards::ClassifyClipboardFormat(format, dibAvailable) == ClipboardFormatKind::HandleBearing) {
                clipboard.Close();
                clipboardReadFailure_ = Msg::TrF("clipboard_unsupported", { { "format", std::to_string(format) } });
                return ClipboardStart::Refused;
            }
        }
        ClipboardStart result = ClipboardStart::Started;
        size_t total = 0;
        for (const UINT format : formats) {
            // CF_BITMAP: Windows synthesizes it from the DIB data kept below.
            if (TabletReforgeGuards::ClassifyClipboardFormat(format, dibAvailable) == ClipboardFormatKind::Synthesized)
                continue;
            HANDLE handle = ::GetClipboardData(format);
            const SIZE_T size = handle ? ::GlobalSize(static_cast<HGLOBAL>(handle)) : 0;
            const ScopedGlobalLock lock(size ? handle : nullptr);
            const auto* data = static_cast<const unsigned char*>(lock.Data());
            // Data that cannot be read now (a virtual file, a stream, a failed delayed render) will not
            // become readable in the next frames: stop at once, no Ctrl+C.
            if (TabletReforgeGuards::ClassifyFormatRead(handle != nullptr, size, data != nullptr) ==
                TabletReforgeGuards::FormatRead::Refused) {
                clipboardReadFailure_ = Msg::TrF("clipboard_unsupported", { { "format", std::to_string(format) } });
                result = ClipboardStart::Refused;
                break;
            }
            total += size;
            if (!TabletReforgeGuards::ClipboardSnapshotFits(total)) {
                clipboardReadFailure_ = Msg::TrF("clipboard_too_large", { { "mb",
                    std::to_string(TabletReforgeGuards::kClipboardSnapshotLimitBytes / (1024 * 1024)) } });
                result = ClipboardStart::Refused;
                break;
            }
            ClipboardFormatSnapshot entry;
            entry.format = format;
            entry.bytes.assign(data, data + size);
            clipboardBackup_.push_back(std::move(entry));
        }
        clipboard.Close();
        if (result != ClipboardStart::Started) { clipboardBackup_.clear(); return result; }

        // Right before the Ctrl+C (the snapshot may have taken a while): the keys go to the window in
        // front, and the game copies the item under the cursor.
        switch (TabletReforgeGuards::MayInjectCopy(Foreground(c), Ready(c),
                    TabletReforgeGuards::AnyKeyOrButtonHeld(ReadHeldInput()), CursorAtHover())) {
            case TabletReforgeGuards::CopyGate::Retry:
                clipboardBackup_.clear();
                clipboardReadFailure_ = Msg::TrF("clipboard_not_ready");
                return ClipboardStart::Retry;
            case TabletReforgeGuards::CopyGate::Moved:
                clipboardBackup_.clear();
                return ClipboardStart::Moved;
            case TabletReforgeGuards::CopyGate::Send:
                break;
        }
        // Another program wrote the clipboard after the snapshot: the snapshot is no longer the user's
        // latest content; take a new one.
        if (::GetClipboardSequenceNumber() != sequenceAtSnapshot) {
            clipboardBackup_.clear();
            clipboardReadFailure_ = Msg::TrF("clipboard_busy");
            return ClipboardStart::Retry;
        }
        clipboardSnapshotValid_ = true;
        clipboardSequenceBeforeCopy_ = sequenceAtSnapshot;
        clipboardChangeSeen_ = false; clipboardChangeSeenAt_ = {};
        // Only a copied text naming the hovered tablet's base is ever restored over (IsHoveredTabletCopy).
        clipboardSettleBase_ = stashPendingItem_ ? GameText::Normalize(stashPendingItem_->baseType) : std::string();
        clipboardGamePid_ = 0;
        if (const HWND game = c->Game.GetGameWindow()) ::GetWindowThreadProcessId(game, &clipboardGamePid_);
        INPUT keys[4]{};
        keys[0].type = INPUT_KEYBOARD; keys[0].ki.wVk = VK_LCONTROL;
        keys[1].type = INPUT_KEYBOARD; keys[1].ki.wVk = 'C';
        keys[2].type = INPUT_KEYBOARD; keys[2].ki.wVk = 'C'; keys[2].ki.dwFlags = KEYEVENTF_KEYUP;
        keys[3].type = INPUT_KEYBOARD; keys[3].ki.wVk = VK_LCONTROL; keys[3].ki.dwFlags = KEYEVENTF_KEYUP;
        const UINT sent = ::SendInput(4, keys, sizeof(INPUT));
        const auto sentAt = Clock::now();
        clipboardDeadline_ = sentAt + std::chrono::seconds(2);
        clipboardLateDeadline_ = sentAt + std::chrono::milliseconds(TabletReforgeGuards::kClipboardLateCopyMs);
        if (sent != 0) ResetCursorProof();   // input was sent: a cursor proof begins after it
        if (sent != 4) {
            INPUT release[2]{};
            release[0].type = INPUT_KEYBOARD; release[0].ki.wVk = 'C'; release[0].ki.dwFlags = KEYEVENTF_KEYUP;
            release[1].type = INPUT_KEYBOARD; release[1].ki.wVk = VK_LCONTROL; release[1].ki.dwFlags = KEYEVENTF_KEYUP;
            ::SendInput(2, release, sizeof(INPUT));
            // Nothing reached the game: the clipboard holds the user's content, never overwrite it.
            if (sent == 0) { DropClipboardSnapshot(); return ClipboardStart::Retry; }
            // Part of the Ctrl+C reached the game, which may still copy: the snapshot waits for that copy
            // like a stopped check's (only the hovered tablet's copy is ever restored over).
            SettleClipboardSnapshot();
            clipboardReadFailure_ = Msg::TrF("clipboard_late_copy");
            return ClipboardStart::Retry;
        }
        return ClipboardStart::Started;
    }
    // The copied text: Text, NoNewCopy (the clipboard still holds the content of the snapshot), Busy
    // (another program held the clipboard open, or its owner is hung; try again), NoText (no Unicode text
    // in it) or TooLarge (a text over kCopiedTextLimitBytes: never the game's copy of a tablet, not read).
    // The sequence and the writer (the clipboard's owner) are read while the clipboard is open, so both
    // name exactly the content read: no other program can write it while this plugin holds it open.
    enum class CopyRead { Text, NoNewCopy, Busy, NoText, TooLarge };
    CopyRead ReadCopiedTabletText(std::wstring& text, DWORD& sequence,
                                  TabletReforgeGuards::ClipboardWriter& writer) {
        text.clear();
        writer = TabletReforgeGuards::ClipboardWriter::Unknown;
        if (::GetClipboardSequenceNumber() == clipboardSequenceBeforeCopy_) return CopyRead::NoNewCopy;
        ScopedClipboard clipboard;
        if (!clipboard.Open()) return CopyRead::Busy;
        sequence = ::GetClipboardSequenceNumber();
        if (sequence == clipboardSequenceBeforeCopy_) return CopyRead::NoNewCopy;
        writer = CurrentClipboardWriter();
        // The owner of delay-rendered text answers GetClipboardData synchronously: a hung owner would
        // stall this frame. Read again later.
        const HWND owner = ::GetClipboardOwner();
        if (owner && ::IsHungAppWindow(owner)) return CopyRead::Busy;
        // The item text in the game's language: only CF_UNICODETEXT (Windows synthesizes it
        // from a CF_TEXT copy), never an ANSI code page that would lose non-Latin text.
        HANDLE handle = ::GetClipboardData(CF_UNICODETEXT);
        if (!handle) return CopyRead::NoText;
        const SIZE_T bytes = ::GlobalSize(static_cast<HGLOBAL>(handle));
        if (!TabletReforgeGuards::CopiedTextFits(bytes)) return CopyRead::TooLarge;
        const ScopedGlobalLock lock(handle);
        // Never past the block, also when the text is not terminated.
        if (const auto* data = static_cast<const wchar_t*>(lock.Data()))
            text.assign(data, ::wcsnlen(data, bytes / sizeof(wchar_t)));
        return text.empty() ? CopyRead::NoText : CopyRead::Text;
    }
    // The copied text read under the open clipboard is the game's copy of the hovered tablet
    // (TabletReforgeGuards::IsHoveredTabletCopy): its writer is not another program, it has the game's
    // item-text shape and it names the base recorded at the Ctrl+C.
    bool CopiedTextIsHoveredTablet(TabletReforgeGuards::ClipboardWriter writer, const std::string& utf8) const {
        const bool namesBase = !clipboardSettleBase_.empty() &&
            GameText::Normalize(utf8).find(clipboardSettleBase_) != std::string::npos;
        return TabletReforgeGuards::IsHoveredTabletCopy(writer, TabletReforgeGuards::LooksLikeGameItemText(utf8), namesBase);
    }
    // Puts the user's snapshot back while the clipboard still holds the content `expectedSequence`
    // names. Busy (another program holds the clipboard open, or no memory now) keeps the snapshot for
    // a later try; LeftAlone: a newer change is the user's, the snapshot is dropped.
    TabletReforgeGuards::ClipboardRestore RestoreClipboardSnapshot(DWORD expectedSequence) {
        using TabletReforgeGuards::ClipboardRestore;
        if (!clipboardSnapshotValid_) return ClipboardRestore::Restored;
        std::vector<HGLOBAL> handles;
        handles.reserve(clipboardBackup_.size());
        const auto freeAll = [&]() { for (auto h : handles) if (h) ::GlobalFree(h); };
        for (const auto& entry : clipboardBackup_) {
            HGLOBAL memory = ::GlobalAlloc(GMEM_MOVEABLE, entry.bytes.size());
            void* destination = memory ? ::GlobalLock(memory) : nullptr;
            if (!destination) {
                if (memory) ::GlobalFree(memory);
                freeAll();
                return ClipboardRestore::Busy;
            }
            std::memcpy(destination, entry.bytes.data(), entry.bytes.size());
            ::GlobalUnlock(memory);
            handles.push_back(memory);
        }
        ScopedClipboard clipboard;
        if (!clipboard.Open()) { freeAll(); return ClipboardRestore::Busy; }
        if (::GetClipboardSequenceNumber() != expectedSequence) {
            clipboard.Close();
            freeAll();
            DropClipboardSnapshot();
            return ClipboardRestore::LeftAlone;   // a newer clipboard change belongs to the user
        }
        // Nothing changed yet when the clipboard refuses to be emptied: the game's copy is still there and
        // the snapshot is kept for another try (Busy).
        if (!::EmptyClipboard()) {
            clipboard.Close();
            freeAll();
            return ClipboardRestore::Busy;
        }
        // Every format goes back, also after one that the clipboard refused (as much of the user's content
        // as Windows takes; Failed names the loss).
        bool restored = true;
        for (size_t i = 0; i < clipboardBackup_.size(); ++i) {
            if (::SetClipboardData(clipboardBackup_[i].format, handles[i])) handles[i] = nullptr;   // the clipboard owns it
            else restored = false;
        }
        clipboard.Close();
        freeAll();
        DropClipboardSnapshot();
        return restored ? ClipboardRestore::Restored : ClipboardRestore::Failed;
    }
    void DropClipboardSnapshot() {
        clipboardBackup_.clear(); clipboardSnapshotValid_ = false; clipboardSequenceAfterCopy_ = 0;
        clipboardSettlePending_ = false;
    }
    // Who wrote the clipboard's current content: the game (the window that owns the clipboard belongs
    // to the game's process at the Ctrl+C), another program, or unknown (no owner window).
    TabletReforgeGuards::ClipboardWriter CurrentClipboardWriter() const {
        DWORD ownerPid = 0;
        if (const HWND owner = ::GetClipboardOwner()) ::GetWindowThreadProcessId(owner, &ownerPid);
        return TabletReforgeGuards::ClassifyClipboardWriter(ownerPid, clipboardGamePid_);
    }
    // The restore over the hovered tablet's copy `copiedSequence` (read and judged in the check) found the
    // clipboard busy: the snapshot is held and Tick tries again (ApplyClipboardSettle) until
    // kClipboardRestoreRetryMs passed, only while the clipboard still holds exactly that copy.
    void ScheduleClipboardRestore(DWORD copiedSequence) {
        clipboardSequenceAfterCopy_ = copiedSequence;
        clipboardRetryDeadline_ = Clock::now() + std::chrono::milliseconds(TabletReforgeGuards::kClipboardRestoreRetryMs);
        clipboardSettlePending_ = true;
    }
    // The check ended early (a stop, the cursor taken off the tablet, a pause) with the user's snapshot
    // still held (TabletReforgeGuards::DecideClipboardSettle): it goes back only over the game's copy of the
    // hovered tablet, also one that landed in this very frame or lands within the late-copy window
    // (kClipboardLateCopyMs after the Ctrl+C); any other change is the user's and is left alone. A busy
    // clipboard is tried again until the retry deadline (kClipboardRestoreRetryMs, counted again from a
    // late copy).
    void SettleClipboardSnapshot() {
        clipboardSettlePending_ = false;
        if (!clipboardSnapshotValid_) return;
        const auto now = Clock::now();
        clipboardRetryDeadline_ = (std::max)(clipboardDeadline_, now) +
            std::chrono::milliseconds(TabletReforgeGuards::kClipboardRestoreRetryMs);
        ApplyClipboardSettle();
    }
    // One decision on the held snapshot; a Wait (or a busy clipboard) leaves it held and Tick asks again
    // each frame.
    void ApplyClipboardSettle() {
        using TabletReforgeGuards::ClipboardSettle;
        using TabletReforgeGuards::ClipboardWriter;
        clipboardSettlePending_ = false;
        if (!clipboardSnapshotValid_) return;
        const auto now = Clock::now();
        DWORD sequenceNow = ::GetClipboardSequenceNumber();
        // A copy that lands late (a stalled game) gets its own busy retries, counted from when it is first
        // seen, not from the stop; when it was first seen also says whether it came within the window.
        if (sequenceNow != clipboardSequenceBeforeCopy_ && !clipboardChangeSeen_) {
            clipboardChangeSeen_ = true;
            clipboardChangeSeenAt_ = now;
            clipboardRetryDeadline_ = (std::max)(clipboardRetryDeadline_,
                now + std::chrono::milliseconds(TabletReforgeGuards::kClipboardRestoreRetryMs));
        }
        const bool retryPassed = now >= clipboardRetryDeadline_;
        const bool lateWindowClosed = TabletReforgeGuards::LateCopyWindowClosed(clipboardChangeSeen_, clipboardChangeSeenAt_,
                                                                                now, clipboardLateDeadline_);
        auto writer = CurrentClipboardWriter();
        // Recorded only after the game's copy was read and judged the hovered tablet's (WaitTabletClipboard,
        // or a restore below that found the clipboard busy).
        const bool recorded = clipboardSequenceAfterCopy_ != 0 && clipboardSequenceAfterCopy_ != clipboardSequenceBeforeCopy_;
        // A change no look recorded is the hovered tablet's copy only by its text, whoever wrote it (the
        // game's window writes the player's own Ctrl+C too). The text, its sequence and its writer are read
        // together under the open clipboard: they decide.
        bool textIsTabletCopy = false, textBusy = false;
        if (sequenceNow != clipboardSequenceBeforeCopy_ && writer != ClipboardWriter::Other && !recorded && !lateWindowClosed) {
            std::wstring copied;
            DWORD textSequence = sequenceNow;
            ClipboardWriter textWriter = ClipboardWriter::Unknown;
            const auto read = ReadCopiedTabletText(copied, textSequence, textWriter);
            if (read == CopyRead::Busy) textBusy = true;
            else if (read == CopyRead::Text || read == CopyRead::NoText || read == CopyRead::TooLarge) {
                sequenceNow = textSequence;
                writer = textWriter;
                if (read == CopyRead::Text) textIsTabletCopy = CopiedTextIsHoveredTablet(textWriter, GameText::WideToUtf8(copied));
            }
        }
        switch (TabletReforgeGuards::DecideClipboardSettle(true, clipboardSequenceBeforeCopy_, clipboardSequenceAfterCopy_,
                    sequenceNow, writer, textIsTabletCopy, lateWindowClosed, textBusy, retryPassed)) {
            case ClipboardSettle::None: break;
            case ClipboardSettle::Drop: DropClipboardSnapshot(); break;
            case ClipboardSettle::Restore: {
                // Over the recorded copy, else over the copy just judged (the sequence read with its text).
                const auto result = RestoreClipboardSnapshot(recorded ? clipboardSequenceAfterCopy_ : sequenceNow);
                switch (TabletReforgeGuards::AfterRestoreAttempt(result, retryPassed)) {
                    case TabletReforgeGuards::RestoreNext::Retry:
                        if (!recorded) clipboardSequenceAfterCopy_ = sequenceNow;
                        clipboardSettlePending_ = true;
                        break;
                    case TabletReforgeGuards::RestoreNext::GiveUp: DropClipboardSnapshot(); break;
                    case TabletReforgeGuards::RestoreNext::Done: break;
                }
                break;
            }
            case ClipboardSettle::Wait: clipboardSettlePending_ = true; break;
        }
    }
    // The plugin is disabled or unloaded (no Tick follows): a copy still to come is waited for here, briefly
    // (kClipboardLeaveSettleMs: a game that copies within a few frames of the Ctrl+C), then the snapshot is
    // let go. It never throws: a failure (no memory for the text) lets the snapshot go and leaves the
    // clipboard as it is.
    void SettleClipboardBeforeLeaving() noexcept {
        try {
            SettleClipboardSnapshot();
            const auto start = Clock::now();
            while (clipboardSettlePending_ &&
                   Clock::now() - start < std::chrono::milliseconds(TabletReforgeGuards::kClipboardLeaveSettleMs)) {
                ::Sleep(10);
                ApplyClipboardSettle();
            }
        } catch (...) {
        }
        if (clipboardSettlePending_ || clipboardSnapshotValid_) DropClipboardSnapshot();
    }

    // ---- item identity -----------------------------------------------------------------------

    // The Sanctified marker in any client language (GameText.h), or the English id word.
    static bool ContainsSanctifiedText(const std::string& value) {
        return GameText::HasSanctifiedMarker(value);
    }
    static bool HasSanctifiedMarker(const PluginSDK::ItemMods& mods) {
        const auto contains = [](const std::vector<PluginSDK::Mod>& group) {
            return std::any_of(group.begin(), group.end(), [](const auto& mod) {
                return ContainsSanctifiedText(mod.Name) || ContainsSanctifiedText(mod.StatKey) ||
                    ContainsSanctifiedText(mod.AffixName) || ContainsSanctifiedText(mod.Id);
            });
        };
        return contains(mods.ImplicitMods) || contains(mods.ExplicitMods) ||
            contains(mods.EnchantMods) || contains(mods.HellscapeMods) || contains(mods.CrucibleMods);
    }
    static std::optional<ModsReading> ReadModsOf(const PluginSDK::Context* c, uintptr_t address,
                                                 const std::string& path, const std::string& base) {
        const auto mods = c->Inventory.ReadItemMods(address);
        if (!mods.Valid) return std::nullopt;
        ModsReading reading;
        reading.rarity = mods.Rarity;
        reading.level = mods.ItemLevel;
        reading.identified = mods.IsIdentified;
        reading.corrupted = mods.IsCorrupted;
        reading.sanctifiedMarker = HasSanctifiedMarker(mods);
        reading.parsed = ParseTabletMods(path, base, mods);   // an implausible explicit mod count: mods unknown
        reading.signature = ModsSignature(mods);
        return reading;
    }
    // The item as the cycle compares it. A tablet's rarity, level, identification, corruption,
    // Sanctified marker and mods come from its mods (some POEFixer hosts leave the snapshot's
    // fields unset), read once per item and inventory (modsCache_, `where`: the inventory that lists
    // the item now, kBagInventoryId or a stash page's id); fresh: read again now (the item the next
    // click acts on, a reforge result). A non-tablet keeps the snapshot's fields: the cycle never
    // needs its mods.
    ReforgeItem Identity(const PluginSDK::Context* c, int where, const PluginSDK::InventoryItem& i,
                         ParsedTablet* parsed = nullptr, bool* modsReady = nullptr, bool fresh = false) {
        if (modsReady) *modsReady = false;
        ReforgeItem result{i.Address, i.Path, i.BaseTypeName, i.Rarity, i.ItemLevel, i.SlotX, i.SlotY,
            i.IsIdentified, i.IsCorrupted};
        result.stack = i.StackCount;
        result.sanctified = ContainsSanctifiedText(i.Path) || ContainsSanctifiedText(i.BaseTypeName);
        if (!c || !i.Address) return result;
        if (!LooksLikeTablet(i.Path, i.BaseTypeName)) {
            if (parsed) *parsed = ParseTypeOnly(i.Path, i.BaseTypeName);
            return result;
        }
        const auto read = [&](uintptr_t address) { return ReadModsOf(c, address, i.Path, i.BaseTypeName); };
        const ModsReading* mods = fresh
            ? modsCache_.Refresh(where, i.Address, i.Path, i.BaseTypeName, i.StackCount, read)
            : modsCache_.Get(where, i.Address, i.Path, i.BaseTypeName, i.StackCount, read);
        if (mods) {
            if (modsReady) *modsReady = true;
            result.rarity = mods->rarity;
            result.level = mods->level;
            result.identified = mods->identified;
            result.corrupted = mods->corrupted;
            result.sanctified = result.sanctified || mods->sanctifiedMarker;
            result.modsKnown = true;
            result.mods = mods->signature;
            if (parsed) *parsed = mods->parsed;
        } else if (parsed) {
            *parsed = ParseTypeOnly(i.Path, i.BaseTypeName);
        }
        return result;
    }
    const std::map<uintptr_t, ReforgeItem>& Bag(const PluginSDK::Context* c,
        const PluginSDK::Inventory& inv, uint64_t area, uint64_t stamp) {
        if (identityCacheArea_ != area || identityCacheStamp_ != stamp) {
            auto previous = std::move(identityCache_);
            auto previousParsed = std::move(parsedCache_);
            if (identityCacheArea_ != area) {
                previous.clear(); previousParsed.clear(); modsCache_.Clear(); bagDeparted_.clear();
            }
            identityCache_.clear();
            parsedCache_.clear();
            identityReadMisses_ = identityCarried_ = 0;
            for (const auto& item : inv.Items) {
                if (item.Address) {
                    ParsedTablet parsed;
                    bool modsReady = false;
                    auto identity = Identity(c, kBagInventoryId, item, &parsed, &modsReady);
                    if (!modsReady && LooksLikeTablet(item.Path, item.BaseTypeName)) {
                        ++identityReadMisses_;
                        const auto known = previous.find(item.Address);
                        // Carry only an item present in the immediately preceding scan of
                        // this area. Never keep consumed items or reuse another base's data:
                        // an address some bag reading since showed empty (bagDeparted_) may hold
                        // another item now (the game reuses a freed item's memory).
                        if (known != previous.end() && !bagDeparted_.contains(item.Address) &&
                            known->second.path == identity.path &&
                            known->second.baseType == identity.baseType && known->second.stack == identity.stack) {
                            identity = known->second;
                            identity.x = item.SlotX; identity.y = item.SlotY;
                            const auto knownParsed = previousParsed.find(item.Address);
                            if (knownParsed != previousParsed.end()) parsed = knownParsed->second;
                            ++identityCarried_;
                        }
                    }
                    identityCache_.emplace(item.Address, std::move(identity));
                    parsedCache_.emplace(item.Address, std::move(parsed));
                }
            }
            identityCacheArea_ = area;
            identityCacheStamp_ = stamp;
            bagDeparted_.clear();
        }
        return identityCache_;
    }
    // A bag tablet the bench may take (ReforgeInputs.h): withdrawn by this cycle after its Sanctified
    // check, or a result of it (stashSessionAddresses_; requireStashSession false: an item the host
    // rebuilt at another address, matched to a planned input by its identity), and still a reforge
    // tablet (eligible, not excluded, its category ticked, enough uses, not kept by the keep filter).
    bool ReforgeCandidate(const ReforgeItem& item, uint8_t rarityMask,
                          const std::vector<TabletHelperConfig::TypeConfig>& typeRules,
                          bool requireStashSession = true) const {
        const bool sessionInput = !requireStashSession || !stashCycle_ || stashSessionAddresses_.contains(item.address);
        const auto parsed = parsedCache_.find(item.address);
        return IsReforgeInput(sessionInput, item, parsed == parsedCache_.end() ? nullptr : &parsed->second,
                              rarityMask, typeRules, exclusions_);
    }
    // config/tablet-scan.txt: the bag's tablets as the cycle judged them (written during a debug
    // recording only).
    void WriteScanDiagnostic(const PluginSDK::Context* c, const PluginSDK::Inventory& inv,
        const std::map<uintptr_t, ReforgeItem>& bag, const std::filesystem::path& directory) {
        if (!debugRecording_) return;
        try {
            const auto config = directory / "config";
            std::filesystem::create_directories(config);
            std::ofstream out(config / "tablet-scan.txt", std::ios::trunc);
            out << "TabletReforge " << PluginVersion() << " inventory scan\n"
                << "slot_x,slot_y,path,base_type,raw_rarity,raw_identified,mods_valid,mods_rarity,mods_identified,mods_corrupted,sanctified_marker,category,effective_rarity,effective_identified,effective_corrupted,eligible,excluded\n";
            for (const auto& item : inv.Items) {
                if (!LooksLikeTablet(item.Path, item.BaseTypeName)) continue;
                const auto found = bag.find(item.Address);
                const auto identity = found == bag.end() ? Identity(c, kBagInventoryId, item) : found->second;
                const auto mods = c ? c->Inventory.ReadItemMods(item.Address) : PluginSDK::ItemMods{};
                out << item.SlotX << ',' << item.SlotY << ',' << item.Path << ',' << item.BaseTypeName << ','
                    << item.Rarity << ',' << item.IsIdentified << ',' << mods.Valid << ',' << mods.Rarity << ','
                    << mods.IsIdentified << ',' << mods.IsCorrupted << ',' << identity.sanctified << ','
                    << TabletCategory(identity) << ','
                    << identity.rarity << ',' << identity.identified << ',' << identity.corrupted << ','
                    << EligibleTablet(identity) << ',' << exclusions_.Excluded(identity) << '\n';
            }
        } catch (...) {}
    }

    // ---- windows and focus -------------------------------------------------------------------

    static bool Foreground(const PluginSDK::Context* c) {
        return c->Game.IsInGame() && !c->Game.IsMenuVisible() && c->Game.GetGameWindow() &&
            ::GetForegroundWindow() == c->Game.GetGameWindow();
    }
    enum class FocusHandoff { Focused, Pending, CloseMenu, ClickGame, OtherApplication };
    FocusHandoff DismissHostWindowForCycle(const PluginSDK::Context* c) {
        const HWND gameWindow = c ? c->Game.GetGameWindow() : nullptr;
        HWND foreground = ::GetForegroundWindow();
        if (!gameWindow || !foreground) return FocusHandoff::OtherApplication;
        if (foreground == gameWindow) return FocusHandoff::Focused;
        const HWND hostWindow = ::GetAncestor(foreground, GA_ROOT);
        DWORD hostPid = 0, gamePid = 0;
        if (!hostWindow || hostWindow == gameWindow) return FocusHandoff::OtherApplication;
        ::GetWindowThreadProcessId(hostWindow, &hostPid);
        ::GetWindowThreadProcessId(gameWindow, &gamePid);
        if (hostPid != ::GetCurrentProcessId() || !gamePid) return FocusHandoff::OtherApplication;

        // Never minimize a window that hosts the in-game overlay. In the host's combined mode
        // the one main window is the overlay too: a layered popup laid over the game's client
        // area. The host restores it once; minimized again it would leave the overlay gone.
        RECT windowRect{}, gameClient{};
        POINT gameOrigin{};
        const bool layered = (::GetWindowLongPtrW(hostWindow, GWL_EXSTYLE) & WS_EX_LAYERED) != 0;
        const bool rectsValid = ::GetWindowRect(hostWindow, &windowRect) &&
            ::GetClientRect(gameWindow, &gameClient) && ::ClientToScreen(gameWindow, &gameOrigin);
        const TabletReforgeGuards::ScreenRect window{windowRect.left, windowRect.top, windowRect.right, windowRect.bottom};
        const TabletReforgeGuards::ScreenRect game{gameOrigin.x, gameOrigin.y,
            gameOrigin.x + gameClient.right, gameOrigin.y + gameClient.bottom};
        if (!TabletReforgeGuards::MayMinimizeHostWindow(layered, rectsValid, window, game)) {
            // The open POEFixer menu is the user's to close; with it closed only the focus
            // goes back to the game (the overlay window stays as it is).
            if (c->Game.IsMenuVisible()) return FocusHandoff::CloseMenu;
            ::AllowSetForegroundWindow(gamePid);
            ::SetForegroundWindow(gameWindow);
            return ::GetForegroundWindow() == gameWindow ? FocusHandoff::Focused : FocusHandoff::ClickGame;
        }

        // A separate POEFixer window (the separate menu window): the one-shot Escape can be
        // ignored by it. Minimize only this own window and explicitly hand focus back to PoE2;
        // this keeps the DLL loaded while allowing the game input sequence to run.
        ::AllowSetForegroundWindow(gamePid);
        ::SetForegroundWindow(gameWindow);
        ::ShowWindow(hostWindow, SW_MINIMIZE);
        ::SetForegroundWindow(gameWindow);
        return ::GetForegroundWindow() == gameWindow ? FocusHandoff::Focused : FocusHandoff::Pending;
    }
    static bool PlayerInventoryGridReady(const PluginSDK::Inventory& inv) {
        return inv.InventoryId == 1 && inv.Grid.Valid && inv.Grid.CellSize > 1.f &&
            inv.TotalBoxesX > 0 && inv.TotalBoxesY > 0;
    }
    static std::optional<POINT> FirstFreeInventoryCell(const PluginSDK::Inventory& inv) {
        if (!PlayerInventoryGridReady(inv)) return std::nullopt;
        const int columns = inv.TotalBoxesX;
        const int rows = inv.TotalBoxesY;
        std::vector<bool> occupied(static_cast<size_t>(columns * rows), false);
        for (const auto& item : inv.Items) {
            if (item.SlotX < 0 || item.SlotY < 0 || item.Width <= 0 || item.Height <= 0 ||
                item.SlotX + item.Width > columns || item.SlotY + item.Height > rows) continue;
            for (int y = item.SlotY; y < item.SlotY + item.Height; ++y)
                for (int x = item.SlotX; x < item.SlotX + item.Width; ++x)
                    occupied[static_cast<size_t>(y * columns + x)] = true;
        }
        for (int y = 0; y < rows; ++y) {
            for (int x = 0; x < columns; ++x) {
                if (occupied[static_cast<size_t>(y * columns + x)]) continue;
                const float px = inv.Grid.GridScreenX + (static_cast<float>(x) + 0.5f) * inv.Grid.CellSize;
                const float py = inv.Grid.GridScreenY + (static_cast<float>(y) + 0.5f) * inv.Grid.CellSize;
                return POINT{static_cast<LONG>(px), static_cast<LONG>(py)};
            }
        }
        return std::nullopt;
    }
    // A depth-first walk of the visible UI below `address` into `nodes` (parents by index), at most
    // `budget` elements and 24 levels. complete (when given) goes false when the walk did not read the
    // whole visible tree: the budget ran out with elements left, or a visible element lay deeper.
    void ReadUi(const PluginSDK::Context* c, uintptr_t address, int parent,
                int depth, int& budget, std::vector<BenchNode>& nodes, bool* complete = nullptr) {
        if (!address) return;
        if (depth > 24) {
            if (c->Ui.IsVisible(address)) {
                if (complete) *complete = false;
                ++walkDepthCut_;
            }
            return;
        }
        if (--budget < 0) {
            if (complete) *complete = false;
            return;
        }
        if (!c->Ui.IsVisible(address)) return;
        BenchNode node;
        node.address = address; node.parent = parent;
        node.name = c->Ui.GetControlName(address);
        node.text = c->Ui.GetStringId(address);
        if (!c->Ui.ComputeScreenRect(address, node.x, node.y, node.w, node.h) ||
            !std::isfinite(node.x) || !std::isfinite(node.y) || !std::isfinite(node.w) || !std::isfinite(node.h))
            node.w = node.h = 0;
        const int index = static_cast<int>(nodes.size());
        nodes.push_back(std::move(node));
        for (uintptr_t child : c->Ui.GetChildren(address)) {
            if (budget <= 0) {
                if (complete) *complete = false;
                break;
            }
            ReadUi(c, child, index, depth + 1, budget, nodes, complete);
        }
    }
    void RecordDebugSample(const PluginSDK::Context* c) {
        if (!debugRecording_ || !debugLog_) return;
        const auto now = Clock::now();
        if (now < debugNextSample_) return;
        debugNextSample_ = now + std::chrono::milliseconds(kDebugSampleMs);
        try {
            POINT screen{};
            const bool cursorValid = ::GetCursorPos(&screen) != FALSE;
            POINT client = screen;
            const HWND gameWindow = c->Game.GetGameWindow();
            const bool clientValid = cursorValid && gameWindow && ::ScreenToClient(gameWindow, &client);
            const HWND foreground = ::GetForegroundWindow();
            DWORD foregroundPid = 0;
            if (foreground) ::GetWindowThreadProcessId(foreground, &foregroundPid);
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - debugStarted_).count();
            debugLog_ << "\n--- sample +" << elapsed << " ms ---\n"
                << "status=[" << Msg::Render(status_, Msg::EnglishText) << "] phase=" << static_cast<int>(phase_)
                << " stash_stage=" << static_cast<int>(stashStage_)
                << " stash_cycle=" << stashCycle_ << " pending=" << pending_
                << " stash_category=" << (stashCategory_ < stashCategories_.size() ? stashCategories_[stashCategory_] : "done")
                << " stash_page=" << stashPage_
                << " foreground_hwnd=" << foreground << " foreground_pid=" << foregroundPid
                << " game_hwnd=" << gameWindow << " game_foreground=" << Foreground(c)
                << " cursor_over_game=" << CursorOverGame(c)
                << " cursor_screen=" << (cursorValid ? std::to_string(screen.x) + "," + std::to_string(screen.y) : "unavailable")
                << " cursor_client=" << (clientValid ? std::to_string(client.x) + "," + std::to_string(client.y) : "unavailable")
                << " scan_outstanding=" << scans_.Outstanding()
                << " mods_cached=" << modsCache_.Size() << " mods_reads=" << modsCache_.Reads()
                << " excluded_sanctified=" << exclusions_.SanctifiedCount()
                << " excluded_results=" << exclusions_.ResultCount()
                << " tooltip_last=[" << lastTooltipScanSummary_ << "]\n";
            const auto player = c->Inventory.ReadSnapshot(1);
            debugLog_ << "player_inventory_snapshot supported=" << player.Supported
                << " ready=" << player.Ready << " id=" << player.Value.InventoryId
                << " grid=" << player.Value.Grid.Valid << ":" << player.Value.Grid.GridScreenX
                << "," << player.Value.Grid.GridScreenY << "," << player.Value.Grid.CellSize
                << " size=" << player.Value.TotalBoxesX << "x" << player.Value.TotalBoxesY
                << " items=" << player.Value.Items.size()
                << " has_free_cell=" << (player.Ready && FirstFreeInventoryCell(player.Value).has_value()) << "\n";
            const auto cursor = c->Inventory.ReadSnapshot(TabletReforgeGuards::kCursorInventoryId);
            debugLog_ << "cursor_inventory_snapshot ready=" << cursor.Ready << " stamp=" << cursor.ScanStamp
                << " items=" << cursor.Value.Items.size() << "\n";
            if (stashTargets_) {
                const auto& subtab = stashTargets_->tabletTab;
                debugLog_ << "tablet_stash_ui_grid=" << stashTargets_->grid.x << "," << stashTargets_->grid.y
                    << " size=" << stashTargets_->grid.w << "x" << stashTargets_->grid.h
                    << " cell=" << stashTargets_->cellSize
                    << " occupied_slots=" << stashTargets_->occupiedSlots.size()
                    << " tablets_subtab=" << subtab.x << "," << subtab.y << " " << subtab.w << "x" << subtab.h << "\n";
            }
            const auto tabs = c->Game.EnumerateStashTabs(PluginSDK::StashDomain::Own);
            debugLog_ << "stash_open=" << tabs.IsOpen() << " stash_status=" << tabs.Status << " active_tabs=";
            for (const auto& tab : tabs.Tabs)
                if (tab.IsActive == 1) debugLog_ << "[" << tab.Index << ":" << tab.Name << "]";
            debugLog_ << "\n";
            // The host's whole view of the tab list (IsActive -1: it cannot tell which tab is shown), the tab
            // the setting picks, and what the cycle's own walk found.
            const auto* chosenTab = tabs.IsOpen() ? SelectedTabletTab(tabs) : nullptr;
            debugLog_ << "stash_tabs supported=" << tabs.Supported << " status=" << tabs.Status
                << " listed=" << tabs.Tabs.size() << " chosen_index=" << (chosenTab ? chosenTab->Index : -1)
                << " tab_clicks=" << tabSelection_.ClicksUsed() << " pane_confirmed=" << tabSelection_.Confirmed()
                << " click_owed=" << tabSelection_.ClickOwed()
                << " subtab_clicks=" << subtabClicks_.Used()
                << " last_walk=" << TabletWalkName(lastTabletWalk_)
                << " toggle_on_screen=" << tabs.Toggle.OnScreen << " toggle_rect=" << tabs.Toggle.X << ","
                << tabs.Toggle.Y << " " << tabs.Toggle.W << "x" << tabs.Toggle.H << "\n";
            // The cycle's own last walk (8000 nodes from the game UI root), not the sample's short one below.
            debugLog_ << "stash_walk nodes=" << lastStashWalk_.nodes << " budget_left=" << lastStashWalk_.budgetLeft
                << " depth_cut=" << lastStashWalk_.depthCut << " ui_scale=" << lastStashWalk_.uiScale
                << " client=" << width_ << "x" << height_ << " rejected_tabs=";
            for (const auto& rejected : rejectedTabs_) debugLog_ << "[" << rejected.first << ":" << rejected.second << "]";
            debugLog_ << "\n";
            for (const auto& tab : tabs.Tabs)
                debugLog_ << "  stash_tab index=" << tab.Index << " name=[" << tab.Name << "] active=" << tab.IsActive
                    << " on_screen=" << tab.OnScreen << " rect=" << tab.X << "," << tab.Y << " " << tab.W << "x" << tab.H
                    << "\n";
            const auto inventories = c->Inventory.GetAll();
            for (const auto& inv : inventories) {
                size_t tabletCount = 0;
                for (const auto& item : inv.Items)
                    if (LooksLikeTablet(item.Path, item.BaseTypeName)) ++tabletCount;
                debugLog_ << "inventory id=" << inv.InventoryId << " name=[" << c->Inventory.GetName(inv.InventoryId)
                    << "] grid=" << inv.Grid.Valid << ":" << inv.Grid.GridScreenX << "," << inv.Grid.GridScreenY
                    << "," << inv.Grid.CellSize << " size=" << inv.TotalBoxesX << "x" << inv.TotalBoxesY
                    << " items=" << inv.Items.size() << " tablets=" << tabletCount << "\n";
                for (const auto& item : inv.Items) {
                    if (!LooksLikeTablet(item.Path, item.BaseTypeName)) continue;
                    debugLog_ << "  tablet slot=" << item.SlotX << "," << item.SlotY
                        << " screen_valid=" << item.ScreenValid << " rect=" << item.ScreenX << "," << item.ScreenY
                        << " " << item.ScreenW << "x" << item.ScreenH << " identified=" << item.IsIdentified
                        << " rarity=" << item.Rarity << " corrupted=" << item.IsCorrupted
                        << " category=[" << ClassifyFromText(item.Path, item.BaseTypeName) << "]"
                        << " base=[" << item.BaseTypeName << "] path=[" << item.Path << "]\n";
                }
            }
            if (stashTargets_ && stashCategory_ < stashCategories_.size()) {
                const auto match = MatchVisibleStashPage(*stashTargets_, inventories, stashCategories_[stashCategory_]);
                debugLog_ << "stash_page_match category=[" << stashCategories_[stashCategory_]
                    << "] ui_occupied=" << stashTargets_->occupiedSlots.size()
                    << " state=" << static_cast<int>(match.state)
                    << " inventory_id=" << match.inventory.InventoryId << "\n";
            }
            std::vector<BenchNode> nodes;
            int budget = 2000;
            ReadUi(c, c->Ui.GetGameUiRoot(), -1, 0, budget, nodes);
            size_t written = 0;
            for (const auto& node : nodes) {
                if (written >= 60) break;
                const auto text = c->Ui.GetText(node.address);
                const bool overlapsCursor = clientValid && client.x >= node.x && client.y >= node.y &&
                    client.x < node.x + node.w && client.y < node.y + node.h;
                const bool nearby = clientValid && node.w > 0 && node.h > 0 &&
                    std::abs(node.CenterX() - client.x) <= 420 && std::abs(node.CenterY() - client.y) <= 300;
                const auto normalized = GameText::Normalize(text + " " + node.text + " " + node.name);
                const bool relevant = overlapsCursor || nearby ||
                    normalized.find("tablet") != std::string::npos ||
                    GameText::MentionsTabletNormalized(normalized) ||
                    GameText::HasSanctifiedMarkerNormalized(normalized) ||
                    normalized.find("tooltip") != std::string::npos;
                if (!relevant || (text.empty() && node.text.empty() && node.name.empty())) continue;
                auto clean = [](std::string value) {
                    std::replace(value.begin(), value.end(), '\r', ' ');
                    std::replace(value.begin(), value.end(), '\n', ' ');
                    return value;
                };
                debugLog_ << "ui [" << clean(node.name) << "] id=[" << clean(node.text)
                    << "] text=[" << clean(text) << "] rect=" << node.x << "," << node.y
                    << " " << node.w << "x" << node.h << " cursor_overlap=" << overlapsCursor << "\n";
                ++written;
            }
            debugLog_ << "ui_nodes=" << nodes.size() << " remaining_budget=" << budget
                << " relevant_nodes_written=" << written << "\n";
            debugLog_.flush();
        } catch (...) {
            debugLog_ << "sample_error=exception\n";
            debugLog_.flush();
        }
    }

    // ---- the bench and the stash in the world and the UI ---------------------------------------

    bool AttachBench(const PluginSDK::Context* c, const std::filesystem::path& directory, bool writeDiagnostic = true) {
        window_ = c->Game.GetGameWindow();
        RECT client{};
        if (!::GetClientRect(window_, &client)) return false;
        width_ = client.right; height_ = client.bottom;
        std::vector<BenchNode> nodes;
        int budget = 4000;
        ReadUi(c, c->Ui.GetGameUiRoot(), -1, 0, budget, nodes);
        // A truncated scan cannot establish that the targets are unambiguous.
        targets_ = budget > 0 ? DiscoverBench(nodes, static_cast<float>(width_), static_cast<float>(height_)) : std::nullopt;
        if (targets_) return true;
        if (!writeDiagnostic) return false;
        // Record public SDK UI observations for compatibility debugging, without extra menu controls:
        // control names (locale-independent ids) and only the texts that are the bench's own.
        try {
            std::filesystem::create_directories(directory / "config");
            std::ofstream out(directory / "config" / "reforge-ui.txt", std::ios::trunc);
            out << "TabletReforge " << PluginVersion() << " UI discovery: " << nodes.size() << " nodes; budget=" << budget << '\n';
            for (size_t index = 0; index < nodes.size(); ++index) {
                const auto& n = nodes[index];
                const auto text = (GameText::IsReforgeButtonText(n.text) || GameText::IsBenchTitleText(n.text))
                    ? n.text : std::string();
                out << index << " parent=" << n.parent << ' ' << n.address << " [" << n.name << "] [" << text
                    << "] " << n.x << ',' << n.y << ' ' << n.w << 'x' << n.h << '\n';
            }
        } catch (...) {}
        return false;
    }
    std::optional<POINT> FindBenchScreenPoint(const PluginSDK::Context* c) {
        if (!c || !Foreground(c)) return std::nullopt;
        RECT client{};
        const HWND gameWindow = c->Game.GetGameWindow();
        if (!gameWindow || !::GetClientRect(gameWindow, &client)) return std::nullopt;
        std::vector<POINT> matches;
        const auto snapshot = c->Game.GetSnapshot();
        for (const auto& entity : snapshot.Entities) {
            if (!entity.IsValid) continue;
            const auto path = NormalizeIdentifier(GameText::WideToUtf8(entity.Path));
            const auto targetPath = NormalizeIdentifier(entity.TgtPath);
            // POEFixer exposes the hideout prop as MiscellaneousObjects/Hideout/ReforgingBench.
            // PoE2DB's placeable-item metadata uses Items/Hideout/HideoutReforgingBench;
            // accept the live world path used by POEFixer as well.
            if (path.find("reforgingbench") == std::string::npos &&
                targetPath.find("reforgingbench") == std::string::npos) continue;
            if (!entity.Components.Targetable) continue;
            const auto targetable = c->Components.ReadTargetable(entity.Components.Targetable);
            if (!targetable.Valid || !targetable.IsTargetable || targetable.HiddenFromPlayer) continue;
            float x = 0, y = 0;
            if (!c->Render.WorldToScreen(entity.WorldX, entity.WorldY,
                entity.WorldZ + entity.ModelBoundsZ, x, y)) continue;
            if (!std::isfinite(x) || !std::isfinite(y) || x < 1 || y < 1 ||
                x >= client.right - 1 || y >= client.bottom - 1) continue;
            matches.push_back({static_cast<LONG>(std::lround(x)), static_cast<LONG>(std::lround(y))});
        }
        if (matches.size() == 1) return matches.front();
        if (!matches.empty()) return std::nullopt;

        // POEFixer also exposes the visible world-name label in its UI tree.
        // Use that live label as a fallback when the host omits the prop from
        // the targetable entity snapshot.
        std::vector<BenchNode> nodes;
        int budget = 2000;
        ReadUi(c, c->Ui.GetGameUiRoot(), -1, 0, budget, nodes);
        std::vector<POINT> labelMatches;
        for (const auto& node : nodes) {
            if (NormalizeIdentifier(node.name).find("reforgingbench") == std::string::npos ||
                node.w < 30 || node.h < 8 || !std::isfinite(node.x) || !std::isfinite(node.y) ||
                !std::isfinite(node.w) || !std::isfinite(node.h) || node.x < 1 || node.y < 1 ||
                node.x + node.w >= client.right - 1 || node.y + node.h >= client.bottom - 1) continue;
            labelMatches.push_back({static_cast<LONG>(std::lround(node.CenterX())),
                static_cast<LONG>(std::lround(node.CenterY()))});
        }
        if (labelMatches.size() != 1) return std::nullopt;
        return labelMatches.front();
    }
    // The StashObjects entity scan (EnumerateStashObjects) while the cycle looks for the stash;
    // ReleaseScanFlags clears it once the stash is open and when the cycle stops or finishes.
    void RequestStashObjectScan(const PluginSDK::Context* c) {
        scanFlags_.Set([c](uint32_t flags) { c->Overlay.SetEntityScanFlags(flags); },
            PluginSDK::EntityScan::StashObjects);
    }
    void ReleaseScanFlags() {
        const auto* c = ctx_;
        if (c) scanFlags_.Release([c](uint32_t flags) { c->Overlay.SetEntityScanFlags(flags); });
    }
    // Where the player stands now: a click retried while the player still walks toward the
    // stash or the bench only re-aims the walk and is not counted against the budget.
    bool PlayerWalkedSinceLastAttempt(const PluginSDK::Context* c) {
        const auto player = c->Entities.GetPlayer();
        const bool walked = player.IsValid && lastAttemptValid_ &&
            TabletReforgeGuards::Walked(lastAttemptX_, lastAttemptY_, player.WorldX, player.WorldY);
        lastAttemptValid_ = player.IsValid;
        if (player.IsValid) { lastAttemptX_ = player.WorldX; lastAttemptY_ = player.WorldY; }
        return walked;
    }
    // The first click on the stash or the bench: its budget starts with it.
    void FirstWorldObjectClick(const PluginSDK::Context* c, TabletReforgeGuards::AttemptBudget& budget) {
        budget.Reset();
        budget.Count();
        lastAttemptValid_ = false;
        PlayerWalkedSinceLastAttempt(c);
    }
    std::optional<POINT> FindOwnStashScreenPoint(const PluginSDK::Context* c) {
        if (!c || !Foreground(c)) return std::nullopt;
        RequestStashObjectScan(c);
        const auto objects = c->Game.EnumerateStashObjects();
        if (!objects || objects->empty()) return std::nullopt;
        RECT client{};
        const HWND gameWindow = c->Game.GetGameWindow();
        if (!gameWindow || !::GetClientRect(gameWindow, &client)) return std::nullopt;
        struct Candidate { POINT point; int rank; float centerDistance; };
        std::vector<Candidate> matches;
        for (const auto& object : *objects) {
            if (object.Domain != PluginSDK::StashDomain::Own || object.Rank < 1 ||
                NormalizeIdentifier(object.Path).find("stash") == std::string::npos) continue;
            float x = 0, y = 0;
            if (!c->Render.WorldToScreen(object.WorldX, object.WorldY, object.WorldZ, x, y) ||
                !std::isfinite(x) || !std::isfinite(y) || x < 1 || y < 1 ||
                x >= client.right - 1 || y >= client.bottom - 1) continue;
            const float dx = x - client.right * .5f, dy = y - client.bottom * .5f;
            matches.push_back({{static_cast<LONG>(std::lround(x)), static_cast<LONG>(std::lround(y))},
                object.Rank, dx * dx + dy * dy});
        }
        if (matches.empty()) return std::nullopt;
        std::sort(matches.begin(), matches.end(), [](const auto& a, const auto& b) {
            return a.rank == b.rank ? a.centerDistance < b.centerDistance : a.rank > b.rank;
        });
        return matches.front().point;
    }
    // Whether the Reforging Bench is open, from this walk alone (an earlier walk's targets never
    // vouch for it): Unknown when the walk was cut short (it cannot prove the bench closed).
    // Closed is reported only after kBenchClosedReadings walks in a row found none (a walk taken
    // while the bench republishes its controls can miss it once).
    enum class BenchSight { Open, Closed, Unknown };
    static constexpr int kBenchClosedReadings = 2;
    BenchSight SeeBench(const PluginSDK::Context* c) {
        window_ = c->Game.GetGameWindow();
        RECT client{};
        if (!window_ || !::GetClientRect(window_, &client)) return BenchSight::Unknown;
        width_ = client.right; height_ = client.bottom;
        std::vector<BenchNode> nodes;
        int budget = 4000;
        ReadUi(c, c->Ui.GetGameUiRoot(), -1, 0, budget, nodes);
        if (budget <= 0) { benchClosedReadings_ = 0; return BenchSight::Unknown; }
        targets_ = DiscoverBench(nodes, static_cast<float>(width_), static_cast<float>(height_));
        if (targets_) { benchClosedReadings_ = 0; return BenchSight::Open; }
        return ++benchClosedReadings_ >= kBenchClosedReadings ? BenchSight::Closed : BenchSight::Unknown;
    }
    // The stash tab the cycle works in (GameText::SelectTabletStashTab: the "tablet stash tab
    // name" setting, else a tab named like Tablets, else like Fragments, in any client
    // language); nullptr when none. Choosing it never clicks an item by itself: every stash
    // click needs the localized Tablets subtab under it (AttachTabletStash, Ready).
    const PluginSDK::StashTab* SelectedTabletTab(const PluginSDK::StashTabList& tabs) const {
        std::vector<std::string> names;
        names.reserve(tabs.Tabs.size());
        for (const auto& tab : tabs.Tabs) names.push_back(tab.Name);
        std::vector<size_t> skipped;
        for (size_t i = 0; i < tabs.Tabs.size(); ++i)
            if (std::any_of(rejectedTabs_.begin(), rejectedTabs_.end(), [&](const auto& rejected) {
                    return rejected.first == tabs.Tabs[i].Index &&
                        GameText::FoldCase(GameText::TrimSpaces(rejected.second)) ==
                        GameText::FoldCase(GameText::TrimSpaces(tabs.Tabs[i].Name));
                }))
                skipped.push_back(i);
        const int index = GameText::SelectTabletStashTab(names, stashTabName_, skipped);
        return index < 0 ? nullptr : &tabs.Tabs[static_cast<size_t>(index)];
    }
    // No tab to work in (SelectedTabletTab gave none); every case waits with a line, which the step's
    // watchdog bounds. The setting names a tab the stash does not list: a line naming it. A tab was
    // already rejected (the host's list on this frame lacks the next candidate; the stop when none is left
    // is decided at the rejection, on the list that proved it): the rejection's line. Else no tab is named
    // like Tablets or Fragments.
    void NoTabletTab() {
        if (GameText::TabNameConfigured(stashTabName_)) {
            status_ = Msg::TrF("status_configured_tab_missing",
                { { "name", std::string(GameText::TrimSpaces(stashTabName_)) } });
            return;
        }
        if (!rejectedTabs_.empty()) {
            status_ = Msg::TrF("status_tab_not_fragment", { { "tab", rejectedTabs_.back().second } });
            return;
        }
        status_ = Msg::TrF(kNoTabletTabStatus);
    }
    // A walked Tablets pane as TabletReforgeGuards::TabletTabSelection compares it: the tab's own page
    // area and subtab row. Not the outer pages_container (`panel`): live 1.0 reads show it is one element
    // for every stash tab, so before 1.1.5 the latch accepted any Fragment tab's pane while the host could
    // not tell the shown tab.
    static TabletReforgeGuards::TabletPaneId PaneIdOf(const TabletStashTargets& targets) {
        return {targets.pageArea, targets.subtabRow};
    }
    // The host does not report another stash tab shown (its "cannot tell" leaves it to the walk:
    // TabletReforgeGuards::TabletTabNotRefused).
    bool TabletTabNotRefused(const PluginSDK::StashTabList& tabs) const {
        const auto* tab = tabs.IsOpen() ? SelectedTabletTab(tabs) : nullptr;
        return tab && TabletReforgeGuards::TabletTabNotRefused(tab->IsActive);
    }
    bool TabletStashPanelOpen(const PluginSDK::Context* c) const {
        return c->Game.EnumerateStashTabs(PluginSDK::StashDomain::Own).IsOpen();
    }
    // ---- world clicks (the stash object, the bench, the stash tab buttons) ----------------------

    void ReleaseWorldClick() {
        if (worldClickPhase_ == WorldClickPhase::ButtonDown) {
            INPUT release{}; release.type = INPUT_MOUSE; release.mi.dwFlags = MOUSEEVENTF_LEFTUP;
            ::SendInput(1, &release, sizeof(INPUT));
        }
        worldClickPhase_ = WorldClickPhase::Idle;
        worldCursorVerified_ = false;
        worldPanelVerified_ = false;
    }
    // Where the world click's object is now (client px), projected again.
    std::optional<POINT> WorldTargetNow(const PluginSDK::Context* c) {
        if (worldClickTarget_ == WorldTarget::Stash) return FindOwnStashScreenPoint(c);
        if (worldClickTarget_ == WorldTarget::Bench) return FindBenchScreenPoint(c);
        return std::nullopt;
    }
    // The world click's target checks right before its button (CycleGuards.h DecideWorldPress, step 1):
    // the stash or the bench object with the inventory panel not seen open, no game panel over the world
    // and the object still where the cursor was moved (the camera follows a walking character); a UI
    // button still the live, visible control; a stash tab button (or the tab list's toggle) still listed
    // by the host, on screen over the clicked point, with the stash open (TabletReforgeGuards::StashTabStill).
    TabletReforgeGuards::WorldTargetCheck CheckWorldTarget(const PluginSDK::Context* c) {
        using TabletReforgeGuards::WorldTargetCheck;
        if (worldClickTarget_ == WorldTarget::UiButton)
            return LiveNode(c, worldClickNode_, c->Ui.GetGameUiRoot()) ? WorldTargetCheck::Ready : WorldTargetCheck::Retry;
        if (worldClickTarget_ == WorldTarget::StashTab) {
            const auto tabs = c->Game.EnumerateStashTabs(PluginSDK::StashDomain::Own);
            const PluginSDK::StashTab* tab = nullptr;
            if (tabs.IsOpen()) {
                if (worldClickTab_.toggle) tab = &tabs.Toggle;
                else for (const auto& listed : tabs.Tabs)
                    if (listed.Index == worldClickTab_.index && listed.Name == worldClickTab_.name) { tab = &listed; break; }
            }
            TabletReforgeGuards::StashTabButtonNow button;
            if (tab) button = {true, tab->OnScreen, tab->X, tab->Y, tab->W, tab->H};
            return TabletReforgeGuards::StashTabStill(tabs.IsOpen(), button, worldClickClient_.x, worldClickClient_.y)
                ? WorldTargetCheck::Ready : WorldTargetCheck::Retry;
        }
        // No target named: nothing to prove, nothing goes down.
        if (!IsWorldObject(worldClickTarget_)) return WorldTargetCheck::Retry;
        // A reading taken since that saw the inventory panel open: the click could land on it.
        if (InventoryPanelSeenOpen(c)) return WorldTargetCheck::InventoryOpen;
        // A game panel opened over the world during the hover: nothing goes down; the step clicks again
        // later and its status names the panels (ClickWorldPoint refuses meanwhile).
        if (GamePanelOpen(c)) return WorldTargetCheck::Retry;
        const auto target = WorldTargetNow(c);
        return TabletReforgeGuards::WorldTargetStill(target.has_value(), target ? target->x : 0, target ? target->y : 0,
                                                     worldClickClient_.x, worldClickClient_.y)
            ? WorldTargetCheck::Ready : WorldTargetCheck::Retry;
    }
    // What the player does, read right before the world click's button (DecideWorldPress, step 2): only
    // cheap reads (no game interface search), after the target checks.
    TabletReforgeGuards::WorldPressReadings ReadWorldPressNow(const PluginSDK::Context* c) const {
        TabletReforgeGuards::WorldPressReadings now;
        const HWND gameWindow = c->Game.GetGameWindow();
        now.foreground = Foreground(c) && gameWindow && gameWindow == window_ &&
            c->Game.GetAreaChangeCounter() == area_ && !c->Game.IsHostAutomationActive();
        POINT cursor{};
        now.cursorAtPoint = ::GetCursorPos(&cursor) &&
            TabletReforgeGuards::CursorWithin(cursor.x, cursor.y, worldClickScreen_.x, worldClickScreen_.y);
        const auto held = ReadHeldInput();
        now.modifierHeld = held.leftCtrl || held.rightCtrl || held.shift || held.alt || held.win;
        now.buttonHeld = held.leftButton || held.rightButton || held.otherButton;
        now.overGame = CursorOverGame(c);
        return now;
    }
    bool PumpWorldClick(const PluginSDK::Context* c) {
        if (worldClickPhase_ == WorldClickPhase::Idle) return false;
        const HWND gameWindow = c ? c->Game.GetGameWindow() : nullptr;
        if (!c || !Foreground(c) || !gameWindow || gameWindow != window_ ||
            c->Game.GetAreaChangeCounter() != area_ || c->Game.IsHostAutomationActive()) {
            Stop(Msg::TrF("stop_world_focus")); return true;
        }
        const auto held = ReadHeldInput();
        if (held.leftCtrl || held.rightCtrl || held.shift || held.alt || held.win) {
            Stop(Msg::TrF("stop_world_modifier")); return true;
        }
        if (worldClickPhase_ == WorldClickPhase::Hover && (held.leftButton || held.rightButton || held.otherButton)) {
            Stop(Msg::TrF("stop_world_mouse")); return true;
        }
        POINT cursor{};
        if (!::GetCursorPos(&cursor) ||
            !TabletReforgeGuards::CursorWithin(cursor.x, cursor.y, worldClickScreen_.x, worldClickScreen_.y)) {
            Stop(Msg::TrF("stop_world_cursor")); return true;
        }
        const auto now = Clock::now();
        if (worldClickPhase_ == WorldClickPhase::Hover && !worldCursorVerified_) {
            // A plain left click on the floor drops an item held on the mouse cursor: the
            // button goes down only after readings taken since the move show none.
            using TabletReforgeGuards::CursorHold;
            RequestScan(c, TabletReforgeGuards::kCursorInventoryId);
            const auto cursorItems = c->Inventory.ReadSnapshot(TabletReforgeGuards::kCursorInventoryId);
            switch (worldCursorCheck_.Observe(cursorItems.Ready, cursorItems.AreaChangeCounter == area_,
                        cursorItems.ScanStamp, cursorItems.Value.Items.size(), now >= worldCursorDeadline_)) {
                case CursorHold::Held:
                    Stop(Msg::TrF("stop_item_on_cursor"));
                    return true;
                case CursorHold::TimedOut:
                    Stop(Msg::TrF("stop_cursor_unknown"));
                    return true;
                case CursorHold::Empty: worldCursorVerified_ = true; break;
                case CursorHold::Waiting: break;
            }
        }
        if (worldClickPhase_ == WorldClickPhase::Hover && !worldPanelVerified_) {
            // The stash or bench object: the inventory panel must be proven closed by readings of the
            // bag taken since the move (a reading of the cursor leaves the bag a kept copy, which proves
            // nothing; unknown is never closed).
            using TabletReforgeGuards::PanelVerdict;
            RequestScan(c, 1);
            ReadBag(c);
            switch (worldPanelCheck_.Observe(bagSight_, now >= worldCursorDeadline_)) {
                case PanelVerdict::Open: Stop(Msg::TrF("stop_inventory_open")); return true;
                case PanelVerdict::TimedOut: Stop(Msg::TrF("stop_inventory_unknown")); return true;
                case PanelVerdict::Closed: worldPanelVerified_ = true; break;
                case PanelVerdict::Waiting: break;
            }
        }
        if (now < worldClickDue_) return true;
        if (worldClickPhase_ == WorldClickPhase::Hover) {
            // The cursor and the panel readings are due (bounded above).
            if (!worldCursorVerified_ || !worldPanelVerified_) return true;
            // The target checks first (they read the bag, search the game interface and project the object
            // again: the slow part), THEN the cursor, the held keys and buttons, the game in front and the
            // window under the cursor read again: the last readings before the button goes down
            // (TabletReforgeGuards::DecideWorldPress). A Retry drops the click (nothing went down) and its
            // step clicks again from a fresh move.
            using TabletReforgeGuards::WorldPress;
            switch (TabletReforgeGuards::DecideWorldPress([&] { return CheckWorldTarget(c); },
                                                          [&] { return ReadWorldPressNow(c); })) {
                case WorldPress::Press: break;
                case WorldPress::Retry:
                    // Nothing went down: the delivered click is still owed.
                    if (worldClickTarget_ == WorldTarget::StashTab) tabSelection_.ClickEnded(now, false);
                    ReleaseWorldClick(); return true;
                case WorldPress::StopInventoryOpen: Stop(Msg::TrF("stop_inventory_open")); return true;
                case WorldPress::StopFocus: Stop(Msg::TrF("stop_world_focus")); return true;
                case WorldPress::StopCursorMoved: Stop(Msg::TrF("stop_world_cursor")); return true;
                case WorldPress::StopModifier: Stop(Msg::TrF("stop_world_modifier")); return true;
                case WorldPress::StopMouse: Stop(Msg::TrF("stop_world_mouse")); return true;
                case WorldPress::StopNotGame: Stop(Msg::TrF("stop_click_not_game")); return true;
            }
            INPUT press{}; press.type = INPUT_MOUSE; press.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
            if (::SendInput(1, &press, sizeof(INPUT)) != 1) {
                Stop(Msg::TrF("stop_world_blocked")); return true;
            }
            worldClickPhase_ = WorldClickPhase::ButtonDown;
            worldClickDue_ = now + std::chrono::milliseconds(kNormalClickPulseMs);
            return true;
        }
        INPUT release{}; release.type = INPUT_MOUSE; release.mi.dwFlags = MOUSEEVENTF_LEFTUP;
        if (::SendInput(1, &release, sizeof(INPUT)) != 1) {
            Stop(Msg::TrF("stop_world_release")); return true;
        }
        worldClickPhase_ = WorldClickPhase::Idle;
        stashActionAt_ = now;
        // Delivered on the tab itself; a click on the list toggle only opens the list: the tab's click is
        // still owed (TabletTabSelection takes no pane before one).
        if (worldClickTarget_ == WorldTarget::StashTab) tabSelection_.ClickEnded(now, !worldClickTab_.toggle);
        RequestScan(c, 1);
        return true;
    }
    // A plain left click at a client point. target: the stash or the bench in the world (refused while
    // the inventory panel is not known closed: the click could land on it); UiButton: the walked control
    // worldClickNode_ (ClickUiButton); StashTab: a stash tab button, worldClickTab_ (SelectTabletTab).
    bool ClickWorldPoint(const PluginSDK::Context* c, POINT point, WorldTarget target) {
        if (target == WorldTarget::None) return false;   // a click with nothing to check before its button
        worldClickPanelBlocked_ = false;
        // The cheap refusals first (no game interface search for a click that cannot go anyway).
        if (!Foreground(c) || c->Game.IsHostAutomationActive()) return false;
        if (worldClickPhase_ != WorldClickPhase::Idle || inputPhase_ != InputPhase::Idle) return false;
        if (TabletReforgeGuards::AnyKeyOrButtonHeld(ReadHeldInput())) return false;
        HWND gameWindow = c->Game.GetGameWindow();
        RECT client{};
        if (!gameWindow || !::GetClientRect(gameWindow, &client) || point.x < 0 || point.y < 0 ||
            point.x >= client.right || point.y >= client.bottom) return false;
        POINT screen = point;
        if (!::ClientToScreen(gameWindow, &screen)) return false;
        const int sx = ::GetSystemMetrics(SM_XVIRTUALSCREEN), sy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
        const int sw = ::GetSystemMetrics(SM_CXVIRTUALSCREEN), sh = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
        if (sw < 2 || sh < 2 || screen.x < sx || screen.y < sy || screen.x >= sx + sw || screen.y >= sy + sh)
            return false;
        if (IsWorldObject(target) && InventoryPanelState(c) != TabletReforgeGuards::BagPanel::Closed) {
            RequestScan(c, 1);
            return false;
        }
        // The passive tree, the game menu or the character panel would take the click (the caller's
        // status names them, WorldClickRefused).
        if (IsWorldObject(target) && GamePanelOpen(c)) { worldClickPanelBlocked_ = true; return false; }
        INPUT input{}; input.type = INPUT_MOUSE;
        input.mi.dx = static_cast<LONG>((static_cast<double>(screen.x - sx) * 65535.0) / (sw - 1));
        input.mi.dy = static_cast<LONG>((static_cast<double>(screen.y - sy) * 65535.0) / (sh - 1));
        input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        if (::SendInput(1, &input, sizeof(INPUT)) != 1) return false;
        worldClickScreen_ = screen;
        worldClickClient_ = point;
        worldClickTarget_ = target;
        worldClickPhase_ = WorldClickPhase::Hover;
        ResetCursorProof();
        worldClickDue_ = Clock::now() + std::chrono::milliseconds(kHoverBeforeClickMs);
        // Ask for fresh readings of the mouse cursor's inventory during the hover.
        const auto cursorItems = c->Inventory.ReadSnapshot(TabletReforgeGuards::kCursorInventoryId);
        worldCursorCheck_.Begin(cursorItems.Ready ? cursorItems.ScanStamp : 0);
        worldCursorVerified_ = false;
        // The bag readings that may prove the panel closed are the ones taken after this one.
        ReadBag(c);
        worldPanelCheck_.Begin(bagSight_.stamp);
        worldPanelVerified_ = !IsWorldObject(target);
        worldCursorDeadline_ = Clock::now() + std::chrono::milliseconds(TabletReforgeGuards::kCursorCheckTimeoutMs);
        RequestScan(c, TabletReforgeGuards::kCursorInventoryId);
        if (IsWorldObject(target)) RequestScan(c, 1);
        return true;
    }
    // A plain left click on a control of a walk (the Tablets subtab): its button goes down only while the
    // control is still the live, visible one at the same place (CheckWorldTarget).
    bool ClickUiButton(const PluginSDK::Context* c, const BenchNode& button) {
        if (!button.address || !(button.w > 0) || !(button.h > 0)) return false;
        worldClickNode_ = button;
        return ClickWorldPoint(c, POINT{static_cast<LONG>(std::lround(button.CenterX())),
                                        static_cast<LONG>(std::lround(button.CenterY()))}, WorldTarget::UiButton);
    }
    // A game panel that lies over the world for a plain left click (TabletReforgeGuards::WorldClickBlocked):
    // the passive skill tree (the host's flag), the game menu or the character panel (control names of
    // the game's .ui files, the same in every client language). Called only for a click that may go
    // otherwise (ClickWorldPoint's cheap refusals first, refused attempts throttled): the first panel found
    // ends the search, and a panel found open is checked again alone (its element still shown) until it
    // closes, so a panel left open costs no further searches.
    uintptr_t openPanelElement_ = 0;
    bool PanelElementShown(const PluginSDK::Context* c, uintptr_t element) const {
        const auto name = c->Ui.GetControlName(element);
        if (name != TabletReforgeGuards::kGameMenuControl && name != TabletReforgeGuards::kCharacterPanelControl) return false;
        const uintptr_t gameRoot = c->Ui.GetGameUiRoot(), uiRoot = c->Ui.GetUiRoot();
        uintptr_t current = element;
        for (int depth = 0; current && depth < 32; ++depth) {
            if (!c->Ui.IsVisible(current)) return false;
            if (current == gameRoot || current == uiRoot) return true;
            const auto node = c->Ui.Read(current);
            if (!node.Valid) return false;
            current = node.ParentAddress;
        }
        return false;
    }
    bool GamePanelOpen(const PluginSDK::Context* c) {
        TabletReforgeGuards::OpenGamePanels open;
        // The entity filter keeps the snapshot short: only its panel flag is read.
        open.passiveTree = c->Game.GetSnapshot(PluginSDK::EntityType::Player).IsSkillTreeVisible;
        if (TabletReforgeGuards::WorldClickBlocked(open)) return true;
        if (openPanelElement_ && PanelElementShown(c, openPanelElement_)) return true;
        openPanelElement_ = 0;
        const uintptr_t roots[2] = {c->Ui.GetGameUiRoot(), c->Ui.GetUiRoot()};
        const auto find = [&](const char* name) {
            for (const uintptr_t root : roots) {
                if (!root) continue;
                const auto found = c->Ui.FindElements(root, name, PluginSDK::UiMatchKind::ControlName, 12, true, 1);
                if (!found.empty()) { openPanelElement_ = found.front(); return true; }
            }
            return false;
        };
        open.gameMenu = find(TabletReforgeGuards::kGameMenuControl);
        if (!open.gameMenu) open.characterPanel = find(TabletReforgeGuards::kCharacterPanelControl);
        return TabletReforgeGuards::WorldClickBlocked(open);
    }
    // The status after ClickWorldPoint refused a click on the stash or the bench: a game panel over
    // the world, the inventory, else `otherwise`.
    Msg::Line WorldClickRefused(const PluginSDK::Context* c, const char* otherwise) {
        if (worldClickPanelBlocked_)
            return Msg::TrF("status_close_game_panel", { { "seconds", StepLimitSeconds() } });
        if (InventoryPanelSeenOpen(c)) return CloseInventoryStatus();
        return Msg::TrF(otherwise);
    }
    // The waits for a panel to close name the step limit (the cycle stops when it stays open).
    static std::string StepLimitSeconds() { return std::to_string(TabletReforgeGuards::kStepTimeoutMs / 1000); }
    static Msg::Line CloseInventoryStatus() {
        return Msg::TrF("status_close_inventory", { { "seconds", StepLimitSeconds() } });
    }
    // Closes the stash or the bench. Never with a key or button held (Alt+Esc switches windows,
    // Ctrl+Esc opens the Start menu); the stop key ignores this Esc (SendEscape).
    bool PressEscape(const PluginSDK::Context* c) {
        if (!Foreground(c) || c->Game.IsHostAutomationActive() ||
            (::GetAsyncKeyState(VK_ESCAPE) & 0x8000) ||
            TabletReforgeGuards::AnyKeyOrButtonHeld(ReadHeldInput())) return false;
        return SendEscape();
    }

    // ---- the Tablet stash page in the UI -------------------------------------------------------

    bool AttachTabletStash(const PluginSDK::Context* c, const std::filesystem::path& directory, bool writeDiagnostic = true) {
        using TabletReforgeGuards::TabletWalk;
        tabletsSubtabButton_.reset();
        lastTabletWalk_ = TabletWalk::Unjudged;
        window_ = c->Game.GetGameWindow();
        RECT client{};
        if (!window_ || !::GetClientRect(window_, &client)) return false;
        width_ = client.right; height_ = client.bottom;
        const auto tabs = c->Game.EnumerateStashTabs(PluginSDK::StashDomain::Own);
        if (!TabletTabNotRefused(tabs)) return false;
        std::vector<BenchNode> nodes;
        int budget = 8000;
        stashWalkAt_ = Clock::now();
        walkDepthCut_ = 0;
        ReadUi(c, c->Ui.GetGameUiRoot(), -1, 0, budget, nodes);
        // The pixel floors follow the game window's height (UiScaleForHeight).
        const float uiScale = UiScaleForHeight(static_cast<float>(height_));
        lastStashWalk_ = {nodes.size(), budget, walkDepthCut_, uiScale};
        // The host cannot tell the shown tab: the subtab is picked strictly (never a stash tab button or
        // list entry the host reports; with a tab named like it, a lone candidate must lie in the subtab
        // row, its other button may be unreported), and once a pane is latched this visit only that pane
        // (and a subtab button of its row) counts, never another Fragment tab's (TabletTabSelection). The
        // host's 1 keeps the original pick.
        const auto* chosen = SelectedTabletTab(tabs);
        const bool hostCannotTell = chosen && chosen->IsActive == -1;
        const auto stashTabButtons = StashTabButtonsOnScreen(tabs);
        std::optional<StrictSubtabPick> strict;
        if (hostCannotTell) strict = StrictSubtabPick{stashTabButtons, StashTabNamedLikeTabletsSubtab(tabs)};
        stashTargets_ = budget > 0 ? DiscoverTabletStash(nodes, strict, uiScale, stashTabButtons) : std::nullopt;
        if (stashTargets_ && hostCannotTell && !tabSelection_.Accepts(PaneIdOf(*stashTargets_))) {
            stashTargets_.reset();
            lastTabletWalk_ = TabletWalk::OtherPane;
            KeepFailedStashWalk(nodes, budget);
            return false;
        }
        if (stashTargets_) {
            subtabClicks_.Reset(); lastTabletWalk_ = TabletWalk::Targets; failedStashWalk_.clear();
            return true;
        }
        // Another subtab of the Fragment tab is shown (its Tablets pane is hidden, so not walked): its
        // Tablets subtab button, next to the Fragments one, never on a stash tab button the host names
        // (a user's tabs may be named so). SelectTabletsSubtab clicks it. A walk that shows the Tablets
        // pane but found no targets (a control not drawn yet) gives none: that subtab is already shown.
        if (budget > 0) {
            tabletsSubtabButton_ = TabletsSubtabButtonToSelect(nodes, stashTabButtons, uiScale);
            lastTabletWalk_ = tabletsSubtabButton_ ? TabletWalk::SubtabButton
                : (TabletsPaneShown(nodes, uiScale, stashTabButtons) ? TabletWalk::PaneOnly : TabletWalk::NoPane);
            if (tabletsSubtabButton_ && hostCannotTell &&
                !tabSelection_.AcceptsSubtabRow(ParentAddress(nodes, *tabletsSubtabButton_))) {
                tabletsSubtabButton_.reset();
                lastTabletWalk_ = TabletWalk::OtherPane;
            }
        }
        KeepFailedStashWalk(nodes, budget);
        // The full UI-text dump: only while the user records a debug capture, once per cycle start (and
        // again with the last failing walk when the cycle stops: Stop).
        if (!writeDiagnostic ||
            !TabletReforgeGuards::ShouldWriteDiscoveryDump(debugRecording_, stashDiscoveryWritten_)) return false;
        stashDiscoveryWritten_ = true;
        WriteStashDiscoveryDump(directory, nodes, budget, "failed", lastStashWalk_, lastTabletWalk_);
        return false;
    }
    // A walk without Tablet stash targets, kept while a recording runs (written at the stop) with its own
    // figures and verdict (lastTabletWalk_ is set before this is called).
    void KeepFailedStashWalk(const std::vector<BenchNode>& nodes, int budget) {
        if (!debugRecording_) return;
        failedStashWalk_ = nodes;
        failedStashWalkBudget_ = budget;
        failedStashWalkStats_ = lastStashWalk_;
        failedStashWalkVerdict_ = lastTabletWalk_;
    }
    // config/tablet-stash-discovery.txt: every walked node (index, parent, control name, text, rect), with
    // what the walk found and how it was cut.
    void WriteStashDiscoveryDump(const std::filesystem::path& directory, const std::vector<BenchNode>& nodes,
                                 int budget, const char* when, const StashWalkStats& stats,
                                 TabletReforgeGuards::TabletWalk verdict) const {
        try {
            std::filesystem::create_directories(directory / "config");
            std::ofstream out(directory / "config" / "tablet-stash-discovery.txt", std::ios::trunc);
            out << "TabletReforge " << PluginVersion() << " stash discovery " << when << "; nodes=" << nodes.size()
                << "; remaining_budget=" << budget << "; depth_cut=" << stats.depthCut
                << "; ui_scale=" << stats.uiScale << "; walk=" << TabletWalkName(verdict)
                << "; client=" << width_ << 'x' << height_ << '\n';
            for (size_t i = 0; i < nodes.size(); ++i) {
                const auto& n = nodes[i];
                out << i << " parent=" << n.parent << " [" << n.name << "] [" << n.text << "] "
                    << n.x << ',' << n.y << ' ' << n.w << 'x' << n.h << '\n';
            }
        } catch (...) {}
    }
    // A walk of the Tablet stash UI may run now: never sooner than kStashRewalkMs after the last one,
    // whichever step walked (a walk on every frame would trip the host's DrawUI watchdog).
    bool StashWalkDue(Clock::time_point now) const {
        return TabletReforgeGuards::WalkDue(stashWalkAt_ != Clock::time_point{}, MsBetween(stashWalkAt_, now));
    }
    // AttachTabletStash when a walk is due; else whether the cached page is there.
    bool AttachTabletStashThrottled(const PluginSDK::Context* c, const std::filesystem::path& directory,
                                    Clock::time_point now, bool writeDiagnostic = false) {
        if (!StashWalkDue(now)) return stashTargets_.has_value();
        return AttachTabletStash(c, directory, writeDiagnostic);
    }
    // The Tablets pane was not found but the last walk found its subtab button (another subtab of the
    // Fragment tab is shown): the button is clicked, a plain left click whose button goes down only while
    // it is still the live control (ClickUiButton), never sooner than kSubtabClickSettleMs after the last
    // one, kMaxClickAttempts times in a row at most (then the cycle stops). True when the step is handled
    // (a click started or settling, a refused click retried, or a stop); false: no such button, the
    // caller waits with its own status.
    bool SelectTabletsSubtab(const PluginSDK::Context* c, Clock::time_point now) {
        if (!tabletsSubtabButton_) return false;
        status_ = Msg::TrF("status_selecting_tablets_subtab");
        if (subtabClickAt_ != Clock::time_point{} && now - subtabClickAt_ < std::chrono::milliseconds(kSubtabClickSettleMs))
            return true;
        if (subtabClicks_.Exhausted()) {
            Stop(Msg::TrF("stop_tablets_subtab", { { "count", std::to_string(TabletReforgeGuards::kMaxClickAttempts) } }));
            return true;
        }
        if (ClickUiButton(c, *tabletsSubtabButton_)) {
            subtabClicks_.Count();
            subtabClickAt_ = now;
            stashActionAt_ = now;
        }
        return true;
    }
    // A walk found the Tablets pane hidden but its subtab button (another subtab of the Fragment tab is
    // shown): a step that selects or reads the page starts again from the category (the page shown once
    // the subtab is back is not known), and the subtab is clicked (SelectTabletsSubtab). The return steps
    // go on (a Ctrl-click from the bag lands in the Fragment tab whatever subtab it shows).
    bool SelectHiddenTabletsSubtab(const PluginSDK::Context* c, Clock::time_point now) {
        if (!tabletsSubtabButton_) return false;
        if (stashStage_ == StashStage::NavigateCategory || stashStage_ == StashStage::NavigatePage ||
            stashStage_ == StashStage::AwaitPage || stashStage_ == StashStage::ReadPage) {
            stashUiCategory_ = stashUiPage_ = -1;
            UnbindStashPage();
            stashStage_ = StashStage::NavigateCategory;
        }
        return SelectTabletsSubtab(c, now);
    }
    // The cached Tablet stash page no longer names the live controls a click needs: it is dropped and the
    // UI walked again (when a walk is due) before any stash click.
    void RewalkStashControls(Clock::time_point now) {
        stashTargets_.reset();
        stashPageRefreshAt_ = {};
        stashActionAt_ = now;
        status_ = Msg::TrF("status_wait_page_controls");
    }
    // The cached Tablet stash page still names the live controls: its grid and its Tablets
    // subtab are the same elements, visible, at the same place.
    bool StashCacheLive(const PluginSDK::Context* c) const {
        if (!stashTargets_) return false;
        const uintptr_t root = c->Ui.GetGameUiRoot();
        return LiveNode(c, stashTargets_->grid, root) && LiveNode(c, stashTargets_->tabletTab, root);
    }

    // ---- the hovered tablet's tooltip ----------------------------------------------------------

    // An element's text (a std::wstring) as the host keeps it: its header's length (TooltipCheck.h
    // UiTextUnread). textOffset: where the text lies in the element (UiElement::StringIdAddress minus the
    // element, the same for every element); 0: unknown, so no header can be read.
    struct UiTextHeader { uint64_t buffer[2]; int64_t length; int64_t capacity; };
    static uintptr_t UiTextOffset(const PluginSDK::Context* c, uintptr_t element) {
        const auto read = c->Ui.Read(element);
        if (!read.Valid || read.StringIdAddress <= element || read.StringIdAddress - element > 0x4000) return 0;
        return read.StringIdAddress - element;
    }
    // The UI walks the tooltip judge reads (TooltipCheck.h): each root's visible nodes with their texts
    // normalized. A node reached from an earlier root is read once (its text stays empty here; the
    // judge counts it at its first place). A node whose text came back empty while its string header says
    // it holds one (a text the host does not read: over 1000 characters) or cannot be read leaves the walk
    // cut short (TooltipCheck.h NoteNodeText). During a debug recording, the nodes near the cursor or
    // naming the base, the marker or a tooltip go to `trace`.
    std::vector<TooltipWalk> WalkTooltipRoots(const PluginSDK::Context* c, const std::vector<uintptr_t>& roots,
                                              const std::string& expectedBase, POINT cursor,
                                              std::vector<std::string>& trace, std::string& summary) {
        std::vector<TooltipWalk> walks;
        std::unordered_set<uintptr_t> read, walkedRoots;
        for (const auto root : roots) {
            TooltipWalk walk;
            if (!root || !walkedRoots.insert(root).second) { walks.push_back(std::move(walk)); continue; }
            int budget = 8000;
            ReadUi(c, root, -1, 0, budget, walk.nodes, &walk.complete);
            const uintptr_t textOffset = walk.nodes.empty() ? 0 : UiTextOffset(c, root);
            walk.texts.reserve(walk.nodes.size());
            for (const auto& node : walk.nodes) {
                if (!read.insert(node.address).second) { walk.texts.emplace_back(); continue; }
                const auto rawText = c->Ui.GetText(node.address);
                if (rawText.empty() && node.text.empty()) {
                    UiTextHeader header{};
                    const bool headerRead = textOffset != 0 &&
                        c->Memory.Read(node.address + textOffset, &header, sizeof(header));
                    NoteNodeText(walk, true, headerRead, header.length);
                }
                walk.texts.push_back(GameText::Normalize(rawText) + " " + GameText::Normalize(node.text) + " " +
                    NormalizeIdentifier(node.name));   // the control name: a locale-independent id
                if (!debugRecording_ || trace.size() >= 180) continue;
                const bool overlapsCursor = cursor.x >= node.x && cursor.y >= node.y &&
                    cursor.x < node.x + node.w && cursor.y < node.y + node.h;
                const bool nearby = node.w > 0 && node.h > 0 &&
                    std::abs(node.CenterX() - cursor.x) <= 500 && std::abs(node.CenterY() - cursor.y) <= 400;
                const auto& joined = walk.texts.back();
                const bool keyword = joined.find(expectedBase) != std::string::npos ||
                    GameText::HasSanctifiedMarkerNormalized(joined) || joined.find("tooltip") != std::string::npos ||
                    joined.find("itempopup") != std::string::npos;
                if (!(overlapsCursor || nearby || keyword) || (rawText.empty() && node.text.empty() && node.name.empty()))
                    continue;
                auto clean = [](std::string value) {
                    std::replace(value.begin(), value.end(), '\r', ' ');
                    std::replace(value.begin(), value.end(), '\n', ' ');
                    return value;
                };
                trace.push_back("ui [" + clean(node.name) + "] id=[" + clean(node.text) + "] text=[" + clean(rawText) +
                    "] rect=" + std::to_string(node.x) + "," + std::to_string(node.y) + " " + std::to_string(node.w) +
                    "x" + std::to_string(node.h) + " cursor_overlap=" + std::to_string(overlapsCursor));
            }
            if (!summary.empty()) summary += "; ";
            summary += "root=" + std::to_string(root) + " nodes=" + std::to_string(walk.nodes.size()) +
                " remaining=" + std::to_string(budget) + " unread_texts=" + std::to_string(walk.unreadTexts) +
                " complete=" + std::to_string(walk.complete);
            walks.push_back(std::move(walk));
        }
        return walks;
    }
    // What the tooltip judge keeps apart from the tooltip (TooltipCheck.h TooltipScene): the Tablet
    // stash's window (found from its grid below the game-UI root), page area, grid and controls.
    TooltipScene TooltipSceneNow(const PluginSDK::Context* c) const {
        TooltipScene scene;
        scene.gameUiRoot = c->Ui.GetGameUiRoot();
        if (!stashTargets_) return scene;
        scene.stashPanel = stashTargets_->panel;
        scene.stashGrid = stashTargets_->grid;
        if (stashTargets_->tabletTab.address) scene.stashControls.push_back(stashTargets_->tabletTab.address);
        for (const auto& node : stashTargets_->categories) if (node.address) scene.stashControls.push_back(node.address);
        for (const auto& node : stashTargets_->pages) if (node.address) scene.stashControls.push_back(node.address);
        return scene;
    }
    // Right BEFORE the cursor is moved onto a stash tablet: the texts naming its base already on
    // screen (TooltipJudge::TakeBaseline). None of them can later stand for the tablet's tooltip.
    void TakeTooltipBaseline(const PluginSDK::Context* c, const std::string& baseType) {
        const auto expectedBase = GameText::Normalize(baseType);
        POINT cursor{};
        if (!window_ || !::GetCursorPos(&cursor) || !::ScreenToClient(window_, &cursor)) cursor = POINT{-100000, -100000};
        std::vector<std::string> traceNodes;
        std::string rootSummary;
        tooltipJudge_.TakeBaseline(expectedBase, c->Ui.GetUiRoot(), c->Ui.GetGameUiRoot(),
            [&](const std::vector<uintptr_t>& roots) {
                return WalkTooltipRoots(c, roots, expectedBase, cursor, traceNodes, rootSummary);
            });
        lastTooltipBaselineSummary_ = (tooltipJudge_.Element() ? "element " : "roots ") + rootSummary;
    }
    // Whether the hovered stash tablet is Sanctified by its tooltip (TooltipCheck.h TooltipJudge):
    // sanctified nullopt when the tooltip path cannot prove that it read this tablet's own tooltip (the
    // caller copies the item text instead); confirmDue when this look says "not Sanctified" and a second
    // look (confirm = true, kConfirmLookMs later) must agree before it counts. The base type name and
    // the tooltip are in the client's language: both are compared Unicode-normalized.
    struct TooltipLook { std::optional<bool> sanctified; bool confirmDue = false; };
    TooltipLook ReadHoveredTabletSanctified(const PluginSDK::Context* c, const ReforgeItem& item, bool confirm) {
        const auto expectedBase = GameText::Normalize(item.baseType);
        POINT cursor{};
        RECT client{};
        if (expectedBase.empty() || !window_ || !stashTargets_ || !::GetCursorPos(&cursor) ||
            !::ScreenToClient(window_, &cursor) || !::GetClientRect(window_, &client)) {
            lastTooltipScanSummary_ = expectedBase.empty() ? "invalid_item_base" :
                (!stashTargets_ ? "stash_unknown" : "cursor_unavailable");
            tooltipJudge_.DropBaseline();   // the look before the hover served this hover only
            return {};
        }
        std::vector<std::string> traceNodes;
        std::string rootSummary;
        const auto walk = [&](const std::vector<uintptr_t>& roots) {
            return WalkTooltipRoots(c, roots, expectedBase, cursor, traceNodes, rootSummary);
        };
        const float nearPx = TooltipNearPx(static_cast<float>(client.bottom));
        const auto verdict = confirm
            ? tooltipJudge_.Confirm(expectedBase, static_cast<float>(cursor.x), static_cast<float>(cursor.y), nearPx,
                                    c->Ui.GetUiRoot(), c->Ui.GetGameUiRoot(), TooltipSceneNow(c), walk)
            : tooltipJudge_.Judge(expectedBase, static_cast<float>(cursor.x), static_cast<float>(cursor.y), nearPx,
                                  c->Ui.GetUiRoot(), c->Ui.GetGameUiRoot(), TooltipSceneNow(c), walk);
        const auto& scan = verdict.scan;
        const char* look = verdict.look == TooltipJudge::Look::Element ? "element" :
            (verdict.look == TooltipJudge::Look::Roots ? "roots" : "none");
        lastTooltipScanSummary_ = "expected=" + expectedBase + " nodes=" + std::to_string(scan.nodes) +
            " titles=" + std::to_string(scan.titles) + " candidates=" + std::to_string(scan.candidates) +
            " near=" + std::to_string(scan.nearCandidates) + " aside_stash=" + std::to_string(scan.inStash) +
            " aside_over_stash=" + std::to_string(scan.overStash) + " aside_chat=" + std::to_string(scan.inChat) +
            " aside_label=" + std::to_string(scan.labels) + " aside_before=" + std::to_string(scan.beforeHover) +
            " grid=" + std::to_string(scan.gridFound) + " marker=" + std::to_string(scan.markerFound) +
            " complete=" + std::to_string(scan.complete) + " baseline=" + std::to_string(verdict.baseline) +
            " look=" + (confirm ? "confirm" : "first") + " verdict=" +
            (verdict.sanctified ? (*verdict.sanctified ? "sanctified" : "not_sanctified")
                                : (verdict.confirmDue ? "confirm_due" : "undecided")) +
            " walk=" + look + " " + rootSummary + " before=[" + lastTooltipBaselineSummary_ + "]" +
            (verdict.sweep.taken ? " whole_ui_sweep=[nodes=" + std::to_string(verdict.sweep.nodes) +
                " complete=" + std::to_string(verdict.sweep.complete) +
                " marker=" + std::to_string(verdict.sweep.markerFound) + "]" : std::string());
        if (debugRecording_ && debugLog_) {
            const auto mods = c->Inventory.ReadItemMods(item.address);
            debugLog_ << "\n--- hovered tablet verification ---\n"
                << "scan=[" << lastTooltipScanSummary_ << "] item_base=[" << item.baseType
                << "] rarity=" << item.rarity << " identified=" << item.identified
                << " corrupted=" << item.corrupted << " mods_valid=" << mods.Valid
                << " mods_identified=" << mods.IsIdentified << " mods_corrupted=" << mods.IsCorrupted
                << " mods_relic=" << mods.IsRelic << " mod_marker_sanctified=" << HasSanctifiedMarker(mods)
                << "\n";
            for (const auto& line : traceNodes) debugLog_ << line << "\n";
            debugLog_.flush();
        }
        return TooltipLook{verdict.sanctified, verdict.confirmDue};
    }
    // The live game interface as ReforgeUiDiscovery.h LiveUiNode reads it.
    struct LiveUi {
        const PluginSDK::Context* c;
        std::pair<bool, uintptr_t> Read(uintptr_t address) const {
            const auto node = c->Ui.Read(address);
            return {node.Valid, node.ParentAddress};
        }
        bool Visible(uintptr_t address) const { return c->Ui.IsVisible(address); }
        std::string ControlName(uintptr_t address) const { return c->Ui.GetControlName(address); }
        std::string Text(uintptr_t address) const { return c->Ui.GetStringId(address); }
        bool Rect(uintptr_t address, float& x, float& y, float& w, float& h) const {
            return c->Ui.ComputeScreenRect(address, x, y, w, h);
        }
    };
    bool LiveNode(const PluginSDK::Context* c, const BenchNode& expected, uintptr_t ancestor) const {
        return LiveUiNode(LiveUi{c}, expected, ancestor);
    }
    // The controls the stash UI click in flight is meant for (inputLiveTargets_) are all still live.
    bool InputTargetsLive(const PluginSDK::Context* c) const {
        const uintptr_t root = c->Ui.GetGameUiRoot();
        return std::all_of(inputLiveTargets_.begin(), inputLiveTargets_.end(),
                           [&](const BenchNode& node) { return LiveNode(c, node, root); });
    }
    bool Ready(const PluginSDK::Context* c) const {
        if (stashInputMode_) {
            if (!stashTargets_ || !Foreground(c) || c->Game.GetGameWindow() != window_ ||
                c->Game.GetAreaChangeCounter() != area_ || c->Game.IsHostAutomationActive()) return false;
            // The host's "cannot tell" is no refusal: the live Tablets subtab below (the walk's, never a
            // stash tab button) proves the Fragment tab shown.
            if (!TabletTabNotRefused(c->Game.EnumerateStashTabs(PluginSDK::StashDomain::Own))) return false;
            RECT client{};
            return ::GetClientRect(window_, &client) && client.right == width_ && client.bottom == height_ &&
                LiveNode(c, stashTargets_->tabletTab, c->Ui.GetGameUiRoot());
        }
        if (!targets_ || !Foreground(c) || c->Game.GetGameWindow() != window_ ||
            c->Game.GetAreaChangeCounter() != area_ || c->Game.IsHostAutomationActive()) return false;
        RECT client{};
        // Reforging replaces child controls as tablets enter or leave the bench.
        // Keep the panel as the stable anchor; validating button/output nodes during every
        // 40 ms click pulse can falsely abort the Ctrl-click that is changing those nodes.
        return ::GetClientRect(window_, &client) && client.right == width_ && client.bottom == height_ &&
            LiveNode(c, targets_->panel, c->Ui.GetGameUiRoot());
    }

    // ---- UI and item clicks ----------------------------------------------------------------------

    // The move to a client point may be sent now: the controls are ready, nothing is held and the
    // point lies on screen. Checked before the work a hover needs (ReadPage) and again by MoveCursor.
    bool CursorMoveAllowed(const PluginSDK::Context* c, POINT point) {
        if (!Ready(c) || point.x < 0 || point.y < 0 || point.x >= width_ || point.y >= height_) return false;
        if (TabletReforgeGuards::AnyKeyOrButtonHeld(ReadHeldInput())) return false;
        POINT screen = point;
        if (!::ClientToScreen(window_, &screen)) return false;
        const int sx = ::GetSystemMetrics(SM_XVIRTUALSCREEN), sy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
        const int sw = ::GetSystemMetrics(SM_CXVIRTUALSCREEN), sh = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
        return sw >= 2 && sh >= 2 && screen.x >= sx && screen.y >= sy && screen.x < sx + sw && screen.y < sy + sh;
    }
    bool MoveCursor(const PluginSDK::Context* c, POINT point) {
        if (!CursorMoveAllowed(c, point)) return false;
        POINT screen = point;
        ::ClientToScreen(window_, &screen);
        const int sx = ::GetSystemMetrics(SM_XVIRTUALSCREEN), sy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
        const int sw = ::GetSystemMetrics(SM_CXVIRTUALSCREEN), sh = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dx = static_cast<LONG>((static_cast<double>(screen.x - sx) * 65535.0) / (sw - 1));
        input.mi.dy = static_cast<LONG>((static_cast<double>(screen.y - sy) * 65535.0) / (sh - 1));
        input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        if (::SendInput(1, &input, sizeof(INPUT)) != 1) return false;
        hoverScreen_ = screen;
        return true;
    }
    bool Click(const PluginSDK::Context* c, POINT point, bool ctrl, int pulseMs = 0, int hoverMs = 0) {
        if (!Ready(c) || point.x < 0 || point.y < 0 || point.x >= width_ || point.y >= height_) return false;
        if (TabletReforgeGuards::AnyKeyOrButtonHeld(ReadHeldInput())) return false;
        POINT screen = point;
        if (!::ClientToScreen(window_, &screen)) return false;
        const int sx = ::GetSystemMetrics(SM_XVIRTUALSCREEN), sy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
        const int sw = ::GetSystemMetrics(SM_CXVIRTUALSCREEN), sh = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
        if (sw < 2 || sh < 2 || screen.x < sx || screen.y < sy || screen.x >= sx + sw || screen.y >= sy + sh) return false;
        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dx = static_cast<LONG>((static_cast<double>(screen.x - sx) * 65535.0) / (sw - 1));
        input.mi.dy = static_cast<LONG>((static_cast<double>(screen.y - sy) * 65535.0) / (sh - 1));
        input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        if (::SendInput(1, &input, sizeof(INPUT)) != 1) return false;
        ResetCursorProof();   // a proof of the cursor begins after this click
        inputLiveTargets_.clear();   // the caller names them right after (ClickStashControl)
        inputScreen_ = screen;
        pausedClick_ = TabletReforgeGuards::PausedClick::None;
        queuedCtrl_ = ctrl; ownedCtrl_ = ownedButton_ = false;
        inputPhase_ = InputPhase::Hover;
        // Only inventory-to-bench tablet clicks pass a speed override.
        // Stash and bench UI clicks keep a steady pulse and hover pause.
        activeInputPulseMs_ = pulseMs > 0 ? std::clamp(pulseMs, 12, 40) : kNormalClickPulseMs;
        inputDue_ = Clock::now() + std::chrono::milliseconds(
            hoverMs > 0 ? std::clamp(hoverMs, 20, kHoverBeforeClickMs) : kHoverBeforeClickMs);
        return true;
    }
    void ReleaseInput() {
        INPUT release[2]{}; UINT count = 0;
        if (ownedButton_) { release[count].type = INPUT_MOUSE; release[count++].mi.dwFlags = MOUSEEVENTF_LEFTUP; }
        if (ownedCtrl_) {
            release[count].type = INPUT_KEYBOARD; release[count].ki.wVk = VK_LCONTROL;
            release[count++].ki.dwFlags = KEYEVENTF_KEYUP;
        }
        if (count) ::SendInput(count, release, sizeof(INPUT));
        ownedCtrl_ = ownedButton_ = queuedCtrl_ = false; inputPhase_ = InputPhase::Idle;
        inputLiveTargets_.clear();
    }
    // Click() on the stash whose Ctrl and button go down only while every control in `live` is still the
    // live, visible one (InputTargetsLive, checked in PumpInput right before each press).
    bool ClickStashControl(const PluginSDK::Context* c, POINT point, bool ctrl, std::vector<BenchNode> live,
                           int pulseMs = 0, int hoverMs = 0) {
        if (!Click(c, point, ctrl, pulseMs, hoverMs)) return false;
        inputLiveTargets_ = std::move(live);
        return true;
    }
    // A stash UI click whose control changed before its press (another subtab's pane shown since the step
    // chose it, the page republished): nothing more goes down (the plugin's own Ctrl goes up), and the
    // stash tab, the subtab, the category and the page are selected and bound again before any stash click
    // (a tablet being withdrawn is hovered and checked again). kMaxClickAttempts in a row stop the cycle.
    void AbortStashUiClick(Clock::time_point now) {
        ReleaseInput();
        if (uiClickAborts_.Exhausted()) { Stop(Msg::TrF("stop_stash_controls")); return; }
        uiClickAborts_.Count();
        RestartStashNavigation(now);
        status_ = Msg::TrF("status_controls_moved");
    }
    bool PumpInput(const PluginSDK::Context* c) {
        if (inputPhase_ == InputPhase::Idle) return false;
        if (!Ready(c)) { Stop(Msg::TrF("stop_click_focus")); return true; }
        const auto now = Clock::now();
        if (now < inputDue_) return true;
        if (inputPhase_ == InputPhase::Hover || inputPhase_ == InputPhase::ModifierDown) {
            // The stash control the click is meant for (a category or page button, the stash grid) is
            // still the live, visible one: the game may show another subtab's pane since the step chose
            // it. Read before the cursor and key checks below, which stay the last readings before the press.
            if (!inputLiveTargets_.empty() && !InputTargetsLive(c)) { AbortStashUiClick(now); return true; }
            // Ctrl and the button go down only where the cursor was moved to (as the world
            // click checks): a player who took the mouse must not get a click elsewhere.
            POINT cursor{};
            if (!::GetCursorPos(&cursor) ||
                !TabletReforgeGuards::CursorWithin(cursor.x, cursor.y, inputScreen_.x, inputScreen_.y)) {
                Stop(Msg::TrF("stop_mouse_moved")); return true;
            }
            // A key or button the player holds now (one this plugin does not hold itself) would
            // change or misplace the press: nothing more goes down, what the plugin holds goes up.
            const auto held = ReadHeldInput();
            if (TabletReforgeGuards::ForeignInputHeld(held, ownedCtrl_, ownedButton_)) {
                Stop(Msg::TrF("stop_user_input")); return true;
            }
            // The plugin's own Ctrl must still be down when its button goes down: a tap of the left
            // Ctrl by the player released it, and the button would make a plain click (an item
            // picked up onto the cursor instead of moved).
            if (TabletReforgeGuards::OwnCtrlLost(held, ownedCtrl_)) {
                Stop(Msg::TrF("stop_user_input")); return true;
            }
            // Only into the game: never a POEFixer window or another program over the target.
            if (!CursorOverGame(c)) { Stop(Msg::TrF("stop_click_not_game")); return true; }
        }
        INPUT event{};
        if (inputPhase_ == InputPhase::Hover && queuedCtrl_) {
            event.type = INPUT_KEYBOARD; event.ki.wVk = VK_LCONTROL;
            inputPhase_ = InputPhase::ModifierDown;
        } else if (inputPhase_ == InputPhase::Hover || inputPhase_ == InputPhase::ModifierDown) {
            event.type = INPUT_MOUSE; event.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
            inputPhase_ = InputPhase::ButtonDown;
        } else if (inputPhase_ == InputPhase::ButtonDown) {
            event.type = INPUT_MOUSE; event.mi.dwFlags = MOUSEEVENTF_LEFTUP;
            inputPhase_ = InputPhase::ButtonUp;
        } else if (inputPhase_ == InputPhase::ButtonUp && ownedCtrl_) {
            event.type = INPUT_KEYBOARD; event.ki.wVk = VK_LCONTROL; event.ki.dwFlags = KEYEVENTF_KEYUP;
            inputPhase_ = InputPhase::ModifierUp;
        } else {
            ReleaseInput(); actionAt_ = now; deadline_ = now + std::chrono::seconds(6);
            RequestScan(c, 1); return true;
        }
        if (::SendInput(1, &event, sizeof(INPUT)) != 1) { Stop(Msg::TrF("stop_input_blocked")); return true; }
        if (event.type == INPUT_MOUSE && event.mi.dwFlags == MOUSEEVENTF_LEFTDOWN) ownedButton_ = true;
        if (event.type == INPUT_MOUSE && event.mi.dwFlags == MOUSEEVENTF_LEFTUP) ownedButton_ = false;
        if (event.type == INPUT_KEYBOARD && event.ki.dwFlags == 0) ownedCtrl_ = true;
        if (event.type == INPUT_KEYBOARD && (event.ki.dwFlags & KEYEVENTF_KEYUP)) ownedCtrl_ = false;
        inputDue_ = now + std::chrono::milliseconds(activeInputPulseMs_);
        return true;
    }
    // The game lost the focus: nothing this plugin holds stays down while another window is in
    // front. A UI/item click in flight is never sent again: how far it got (pausedClick_) decides what
    // the step does when the game is back (OnStashResume); a world click is dropped and its step clicks
    // again.
    void ReleaseHeldInputForPause() {
        if (inputPhase_ != InputPhase::Idle) {
            const bool buttonWentDown = inputPhase_ == InputPhase::ButtonDown ||
                inputPhase_ == InputPhase::ButtonUp || inputPhase_ == InputPhase::ModifierUp;
            pausedClick_ = TabletReforgeGuards::DecidePausedClick(true, buttonWentDown);
            ReleaseInput();
        }
        if (worldClickPhase_ != WorldClickPhase::Idle) ReleaseWorldClick();
    }
    // The page binding is dropped: nothing read of the page before counts for the next one.
    void UnbindStashPage() {
        stashInventoryId_ = 0;
        pageSight_.Reset();
        pageBindScans_.Reset();
        pageClickDoneAt_ = {};
        pageWalked_ = pageMatchFailed_ = false;
        pageTriedFresh_ = -1;
        stashPageInventorySnapshot_.reset();
    }
    // Back to the stash tab after a pause (or a hover lost to it): the tab, the Tablets subtab, the
    // category and the page are selected again and the page bound again from a fresh scan before any
    // stash click; the tablet is hovered and checked again from there. A Ctrl+C before the pause is
    // settled (the user's clipboard goes back over the game's copy, also one still to come).
    void RestartStashNavigation(Clock::time_point now) {
        SettleClipboardSnapshot();
        hoverPaused_ = false; tooltipAbsent_ = false; pendingCleared_ = false;
        tooltipConfirmDue_ = false; tooltipJudge_.DropBaseline();
        stashPendingItem_.reset();
        pullAfterPause_ = false;
        UnbindStashPage();
        stashUiCategory_ = stashUiPage_ = -1;
        stashTargets_.reset();
        stashMatchFailedAt_ = {}; stashPageRefreshAt_ = {};
        stashClicks_.Reset(); tabSelection_.Reset();   // the tab is selected (and its pane confirmed) again
        stashStage_ = StashStage::WaitStashOpen; stashActionAt_ = now;
        status_ = Msg::TrF("status_page_again");
    }
    // The game is in front again after a pause in any stash step (TabletReforgeGuards::AfterAnyStashPause):
    // the click that brought the game back may have picked an item up, also while the cycle waited for
    // the stash or the bench to open, so the cursor is proven empty before the next stash, bag or bench
    // click (an item held stops the cycle); a step of the stash's UI also resumes as AfterStashPause says.
    void OnStashResume(Clock::time_point now) {
        using TabletReforgeGuards::StashResume;
        const bool stashUi = stashStage_ == StashStage::NavigateTab || stashStage_ == StashStage::NavigateCategory ||
            stashStage_ == StashStage::NavigatePage || stashStage_ == StashStage::AwaitPage ||
            stashStage_ == StashStage::ReadPage || stashStage_ == StashStage::CheckTabletTooltip ||
            stashStage_ == StashStage::WaitTabletClipboard || stashStage_ == StashStage::WaitPull ||
            stashStage_ == StashStage::Deposit || stashStage_ == StashStage::WaitDeposit;
        const bool readsShownPage = stashStage_ == StashStage::NavigateTab || stashStage_ == StashStage::NavigateCategory ||
            stashStage_ == StashStage::NavigatePage || stashStage_ == StashStage::AwaitPage ||
            stashStage_ == StashStage::ReadPage || stashStage_ == StashStage::CheckTabletTooltip ||
            stashStage_ == StashStage::WaitTabletClipboard;
        const auto outcome = TabletReforgeGuards::AfterAnyStashPause(stashUi, readsShownPage,
            stashStage_ == StashStage::WaitPull, pausedClick_);
        if (outcome.proveCursor) proveCursorBeforeClick_ = true;
        switch (outcome.resume) {
            case StashResume::Renavigate: RestartStashNavigation(now); break;
            case StashResume::ConfirmWithdrawalOnly: pullAfterPause_ = true; break;
            case StashResume::Continue: break;
        }
        pausedClick_ = TabletReforgeGuards::PausedClick::None;
    }
    // The cursor left the stash tablet being checked before its tooltip or text was read. After a
    // pause (the player switched windows) the page is selected and the tablet checked again
    // (RestartStashNavigation); otherwise the player took the mouse: the cycle stops.
    void HoverLost(Clock::time_point now) {
        if (TabletReforgeGuards::DecideHoverLost(hoverPaused_) == TabletReforgeGuards::HoverLoss::Stop) {
            Stop(Msg::TrF("stop_hover_moved"));
            return;
        }
        RestartStashNavigation(now);
        status_ = Msg::TrF("status_hover_again");
    }
    // The bound page as it reads now: its own inventory, judged by pageSight_ (each stamp by the first
    // reading of it: with the page's grid where the walked UI draws it, or not). Never another inventory,
    // never a match by its cells alone.
    TabletStashPageMatch ReadBoundPage(const PluginSDK::Context* c, const std::string& category) {
        if (stashInventoryId_ <= 0 || !stashTargets_) return {};
        const auto reading = c->Inventory.ReadSnapshot(stashInventoryId_);
        if (!reading.Ready || reading.AreaChangeCounter != area_) return {};
        const auto view = pageSight_.Observe(reading.ScanStamp, StashPageGridShown(*stashTargets_, reading.Value));
        return MatchBoundStashPage(*stashTargets_, reading.Value, category, view == TabletReforgeGuards::PageView::Shown);
    }
    // From now on only a scan of the bound page begun after this moment shows it (the hover, the
    // withdrawal click): the page is read now, and that stamp is the mark.
    void MarkBoundPage(const PluginSDK::Context* c) {
        const auto reading = stashInventoryId_ > 0 ? c->Inventory.ReadSnapshot(stashInventoryId_) : PluginSDK::InventorySnapshot{};
        const uint64_t stamp = reading.Ready ? reading.ScanStamp : 0;
        if (stamp && stashTargets_) pageSight_.Observe(stamp, StashPageGridShown(*stashTargets_, reading.Value));
        pageSight_.Mark(stamp);
    }
    void Wait(const PluginSDK::Context* c, Phase next, uint64_t stamp) {
        transferMismatchAt_ = {}; transferMismatchStamp_ = 0; transferMismatchScans_ = 0;
        phase_ = next; stamp_ = stamp; actionAt_ = Clock::now();
        deadline_ = actionAt_ + std::chrono::seconds(6);
        RequestScan(c, 1);
    }

    // ---- the cycle's steps -----------------------------------------------------------------------

    // The stash visit ends (to the bench, or from the bench back to a stash to be opened again): the next
    // visit selects the Tablet stash tab, and confirms its pane, anew (tabSelection_). A return that stays
    // at the open stash (Deposit) keeps the visit's confirmed pane.
    void PauseCycleForBench(Msg::Line message) {
        UnbindStashPage();
        ReleaseInput(); phase_ = Phase::Idle; pending_ = false; targets_.reset();
        tabSelection_.Reset();
        stashInputMode_ = false; stashTargets_.reset(); stashStage_ = StashStage::CloseStashForBench;
        stashFromExhaustion_ = false; stashActionAt_ = Clock::now(); status_ = std::move(message);
    }
    void PauseCycleForStash(Msg::Line message) {
        UnbindStashPage();
        ReleaseInput(); phase_ = Phase::Idle; pending_ = false; targets_.reset();
        stashActionAt_ = Clock::now(); status_ = std::move(message);
        benchClosedReadings_ = 0;
        if (stashInputMode_ && stashTargets_) {
            stashDepositInit_ = false; stashDepositItem_.reset(); stashStage_ = StashStage::Deposit;
        } else {
            stashInputMode_ = false; stashTargets_.reset(); stashResumeForDeposit_ = true;
            tabSelection_.Reset();
            stashStage_ = StashStage::CloseBenchForStash;
        }
    }
    bool CycleHasBatch(const PluginSDK::Context* c, const PluginSDK::InventorySnapshot& snapshot) {
        if (!snapshot.Ready) return false;
        const auto& bag = Bag(c, snapshot.Value, snapshot.AreaChangeCounter, snapshot.ScanStamp);
        std::vector<ReforgeItem> candidates;
        for (const auto& [address, item] : bag) {
            (void)address;
            if (ReforgeCandidate(item, stashRarityMask_, stashTypeRules_)) candidates.push_back(item);
        }
        return !PlanReforge(std::move(candidates)).empty();
    }
    // The bag tablet that goes back to the stash first (ReforgeInputs.h ReturnsToStash): every tablet
    // that is not a reforge input of this cycle. At Start that is every tablet of the bag: none was
    // checked for Sanctified (only a stash tablet's tooltip or copied text is), so each is taken out
    // again, with the stash checks, if it qualifies.
    bool BagTabletReturns(const std::map<uintptr_t, ReforgeItem>& bag, const PluginSDK::InventoryItem& item) const {
        const auto identity = bag.find(item.Address);
        const bool input = identity != bag.end() && ReforgeCandidate(identity->second, stashRarityMask_, stashTypeRules_);
        return ReturnsToStash(LooksLikeTablet(item.Path, item.BaseTypeName), input);
    }
    std::optional<uintptr_t> FirstBagTabletToReturn(const PluginSDK::Context* c,
        const PluginSDK::InventorySnapshot& snapshot) {
        if (!snapshot.Ready) return std::nullopt;
        const auto& bag = Bag(c, snapshot.Value, snapshot.AreaChangeCounter, snapshot.ScanStamp);
        for (const auto& item : snapshot.Value.Items)
            if (BagTabletReturns(bag, item)) return item.Address;
        return std::nullopt;
    }
    void BeginBagTabletReturn(const PluginSDK::Context* c, Msg::Line message) {
        const auto snapshot = ReadBag(c);
        if (!snapshot.Ready || !FirstBagTabletToReturn(c, snapshot)) return;
        stashDepositIneligibleOnly_ = true;
        stashFromExhaustion_ = false;
        stashDepositInit_ = false;
        stashDepositItem_.reset();
        stashExpectedBag_.clear();
        stashInputMode_ = true;
        stashStage_ = StashStage::Deposit;
        stashActionAt_ = Clock::now();
        status_ = std::move(message);
    }
    // The start checks, once the Tablet stash is open with its Tablets subtab found (whether it was
    // open at Start or the cycle opened it): the bag is taken as it is, every tablet in it goes back to
    // the stash before the scan (none of them was checked for Sanctified: it becomes an input only when
    // the scan withdraws it again with that check), and a bag without a free cell is refused. Waits
    // (returns without a change of step) while the bag's reading or grid is not there yet.
    void RunStartChecks(const PluginSDK::Context* c, Clock::time_point now) {
        const auto snapshot = ReadBag(c);
        if (!snapshot.Supported) { Stop(Msg::TrF("stop_no_snapshots")); return; }
        if (!snapshot.Ready) { RequestScan(c, 1); return; }
        if (snapshot.AreaChangeCounter != area_) { Stop(Msg::TrF("stop_area_before_scan")); return; }
        // An item held on the mouse cursor would be placed or swapped by the first stash click: the
        // cursor is proven empty before any (the stash may have been open at Start).
        if (!CursorProvenEmpty(c)) return;
        if (!stashInventorySeeded_) {
            stashExpectedBag_ = Bag(c, snapshot.Value, snapshot.AreaChangeCounter, snapshot.ScanStamp);
            stashSessionAddresses_.clear();   // never seeded from the bag (ReforgeInputs.h)
            stashSkippedAddresses_.clear();
            stashInventorySeeded_ = true;
        }
        if (!PlayerInventoryGridReady(snapshot.Value)) {
            status_ = Msg::TrF("status_wait_inventory_grid");
            RequestScan(c, 1);
            return;
        }
        stashInputMode_ = true; stashUiCategory_ = stashUiPage_ = -1;
        stashStartChecked_ = true;
        if (FirstBagTabletToReturn(c, snapshot)) {
            BeginBagTabletReturn(c, Msg::TrF("status_return_filtered_before_scan"));
            return;
        }
        // No tablet is left in the bag here (they all go back first): a bag without a free cell is full
        // of other items.
        if (!FirstFreeInventoryCell(snapshot.Value)) {
            Stop(Msg::TrF("stop_bag_no_free_cell"));
            return;
        }
        stashStage_ = StashStage::NavigateTab; stashActionAt_ = now;
    }
    void AdvanceStashPage(const PluginSDK::Context* c) {
        if (++stashPage_ >= 6) {
            stashPage_ = 0;
            ++stashCategory_;
            stashUiCategory_ = -1;
        }
        // Keep the active category while moving through its six pages. Only
        // reset the page control between pages; select a new category once when
        // the current category's six pages have all been scanned.
        stashUiPage_ = -1;
        UnbindStashPage();
        stashPageRefreshAt_ = {};
        stashMatchFailedAt_ = {};
        stashEmptyConfirmCategory_ = stashEmptyConfirmPage_ = -1;
        stashEmptyConfirmAt_ = {};
        if (stashCategory_ < stashCategories_.size()) {
            stashStage_ = stashUiCategory_ < 0 ? StashStage::NavigateCategory : StashStage::NavigatePage;
            return;
        }
        stashFromExhaustion_ = true;
        const auto snapshot = ReadBag(c);
        if (CycleHasBatch(c, snapshot)) {
            stashFromExhaustion_ = false;
            PauseCycleForBench(Msg::TrF("status_pages_scanned"));
        } else if (snapshot.Ready && std::none_of(snapshot.Value.Items.begin(), snapshot.Value.Items.end(), [&](const auto& item) {
            return stashSessionAddresses_.contains(item.Address);
        })) {
            stashStage_ = StashStage::Finished;
            stashCycle_ = false;
            ReleaseScanFlags();
            status_ = Msg::TrF("status_finished_no_trio");
        } else {
            PauseCycleForStash(Msg::TrF("status_no_trio_returning"));
        }
    }
    // Clicks the selected Tablet stash tab (or the toggle of a collapsed tab list) once per call; the
    // budget (kMaxClickAttempts) is TabletTabReady's.
    void SelectTabletTab(const PluginSDK::Context* c, const PluginSDK::StashTabList& tabs,
                         const PluginSDK::StashTab& tabletTab, Clock::time_point now) {
        const auto clickTab = tabletTab.OnScreen
            ? std::optional<POINT>(POINT{static_cast<LONG>(tabletTab.CenterX()), static_cast<LONG>(tabletTab.CenterY())})
            : (tabs.Toggle.OnScreen ? std::optional<POINT>(POINT{static_cast<LONG>(tabs.Toggle.CenterX()),
                static_cast<LONG>(tabs.Toggle.CenterY())}) : std::nullopt);
        // The button the click is meant for: its button goes down only while the host still lists it there
        // (CheckWorldTarget).
        worldClickTab_ = tabletTab.OnScreen ? StashTabClick{false, tabletTab.Index, tabletTab.Name}
                                            : StashTabClick{true, -1, std::string()};
        if (clickTab && ClickWorldPoint(c, *clickTab, WorldTarget::StashTab)) { tabSelection_.ClickSent(); stashActionAt_ = now; }
        status_ = Msg::TrF("status_selecting_tab");
    }
    // The stash is open (PendingStart, WaitStashOpen): the Tablet stash tab the setting picks is shown and
    // the walk found its Tablets pane with every target (true: the caller goes on), else this step clicked
    // the tab or the Tablets subtab, waits with its status, or stopped (false). The host's answer decides
    // which tab is shown; when it cannot tell, a pane is taken only after a delivered click on the tab, and
    // the pane first taken is the only one for the rest of the visit (CycleGuards.h TabletTabSelection): a
    // step that calls this again while its start checks wait never clicks the tab again. A walk that is not
    // due yet tells only what the last one found (the cached pane, the subtab button), never that the pane
    // is missing.
    bool TabletTabReady(const PluginSDK::Context* c, const PluginSDK::StashTabList& tabs,
                        const PluginSDK::StashTab& tabletTab, const std::filesystem::path& directory,
                        Clock::time_point now, bool writeDiagnostic) {
        using TabletReforgeGuards::TabletTabStep;
        using TabletReforgeGuards::TabletWalk;
        // SelectTabletTab's click points: the tab itself, else the toggle of a collapsed tab list.
        const bool clickable = tabletTab.OnScreen || tabs.Toggle.OnScreen;
        auto step = tabSelection_.Before(tabletTab.IsActive, clickable, now);
        if (step == TabletTabStep::Walk) {
            TabletWalk walk = TabletWalk::Unjudged;
            if (StashWalkDue(now)) {
                AttachTabletStash(c, directory, writeDiagnostic);
                walk = lastTabletWalk_;
            } else if (stashTargets_) {
                walk = TabletWalk::Targets;
            } else if (tabletsSubtabButton_) {
                walk = TabletWalk::SubtabButton;
            }
            step = tabSelection_.After(tabletTab.IsActive, clickable, walk,
                stashTargets_ ? PaneIdOf(*stashTargets_) : TabletReforgeGuards::TabletPaneId{}, now);
        }
        const std::string attempts = std::to_string(TabletReforgeGuards::kMaxClickAttempts);
        switch (step) {
            case TabletTabStep::Proceed:
                return true;
            case TabletTabStep::ClickTab:
                SelectTabletTab(c, tabs, tabletTab, now);
                return false;
            case TabletTabStep::Settle:
                status_ = Msg::TrF("status_selecting_tab");
                return false;
            case TabletTabStep::SelectSubtab:
                if (!SelectTabletsSubtab(c, now)) status_ = Msg::TrF("status_wait_tablets_subtab");
                return false;
            case TabletTabStep::StopNotSelected:
                Stop(Msg::TrF("stop_tab_not_selected", { { "count", attempts } }));
                return false;
            case TabletTabStep::StopUnknown:
                Stop(Msg::TrF("stop_tab_unknown_active", { { "count", attempts } }));
                return false;
            case TabletTabStep::StopUnknownNoClick:
                Stop(Msg::TrF("stop_tab_unknown_unclickable"));
                return false;
            case TabletTabStep::StopNotOnScreen:
                Stop(Msg::TrF("stop_tab_not_on_screen", { { "tab", tabletTab.Name } }));
                return false;
            case TabletTabStep::NoTabletsSubtab:
                // The host shows this tab and the walks found no Tablets subtab in it: not the Fragment
                // stash tab. A tab the setting names: the stop naming it. Automatic: the next tab named
                // like Tablets or Fragments is tried (SelectedTabletTab skips this one), a fresh visit.
                if (GameText::TabNameConfigured(stashTabName_)) {
                    Stop(Msg::TrF("stop_tab_no_tablets_subtab", { { "tab", tabletTab.Name } }));
                    return false;
                }
                rejectedTabs_.emplace_back(tabletTab.Index, tabletTab.Name);
                // No candidate left on the list that proved this one wrong: the stop naming it now.
                if (!SelectedTabletTab(tabs)) {
                    Stop(Msg::TrF("stop_tab_no_tablets_subtab", { { "tab", tabletTab.Name } }));
                    return false;
                }
                tabSelection_.Reset();
                stashTargets_.reset();
                tabletsSubtabButton_.reset();
                lastTabletWalk_ = TabletWalk::Unjudged;
                status_ = Msg::TrF("status_tab_not_fragment", { { "tab", tabletTab.Name } });
                return false;
            case TabletTabStep::Wait: case TabletTabStep::Walk:
                break;
        }
        // The pane is shown but a control it needs was not recognized (PaneOnly): the page controls'
        // line, not the subtab's (that subtab is the one shown).
        status_ = lastTabletWalk_ == TabletWalk::PaneOnly ? Msg::TrF("status_wait_page_controls")
                                                         : Msg::TrF("status_wait_tablets_subtab");
        return false;
    }
    // What a step that timed out was waiting for (kStepTimeoutMs with the game in front): a key.
    static const char* StepTimeoutWhat(StashStage stage) {
        switch (stage) {
            case StashStage::PendingStart: return Msg::Key("timeout_pending_start");
            case StashStage::CloseStashForBench: case StashStage::WaitStashClosed: return Msg::Key("timeout_stash_close");
            case StashStage::FindBench: case StashStage::WaitBenchOpen: return Msg::Key("timeout_bench_open");
            case StashStage::CloseBenchForStash: case StashStage::WaitBenchClosed: return Msg::Key("timeout_bench_close");
            case StashStage::FindStash: case StashStage::WaitStashOpen: return Msg::Key("timeout_stash_open");
            case StashStage::NavigateTab: case StashStage::NavigateCategory: case StashStage::NavigatePage:
                return Msg::Key("timeout_controls");
            case StashStage::AwaitPage: return Msg::Key("timeout_page_shown");
            case StashStage::ReadPage: return Msg::Key("timeout_page_read");
            case StashStage::CheckTabletTooltip: case StashStage::WaitTabletClipboard:
                return Msg::Key("timeout_tablet_check");
            case StashStage::WaitPull: return Msg::Key("timeout_withdrawal");
            case StashStage::Deposit: case StashStage::WaitDeposit: return Msg::Key("timeout_deposit");
            default: return Msg::Key("timeout_no_progress");
        }
    }
    // A tablet of the page whose mods were read but cannot be right (ReforgeInputs.h TabletModsUnreadable):
    // it stays in the stash, and the cycle stops with the category and the page that hold it.
    void StopForUnreadableMods() {
        const std::string category = stashCategory_ < stashCategories_.size() ? stashCategories_[stashCategory_] : std::string();
        Stop(Msg::TrF("stop_mods_unreadable", { { "category", Msg::TrF(TabletHelper::TypeNameKey(category)) },
            { "page", std::to_string(stashPage_ + 1) } }));
    }
    // A tablet of the page with a mod neither its category's catalog nor the game data of this version has
    // while that category keeps mods (ReforgeInputs.h TabletModUnknown: a game patch renamed or added it):
    // it stays in the stash, and the cycle stops with the category, the page and the mod's Id.
    void StopForUnknownMod(const std::string& modId) {
        const std::string category = stashCategory_ < stashCategories_.size() ? stashCategories_[stashCategory_] : std::string();
        Stop(Msg::TrF("stop_mod_unknown", { { "category", Msg::TrF(TabletHelper::TypeNameKey(category)) },
            { "page", std::to_string(stashPage_ + 1) }, { "mod", modId.empty() ? std::string("?") : modId } }));
    }
    void StopForStepTimeout() {
        Stop(Msg::TrF("stop_step_timeout", { { "what", Msg::TrF(StepTimeoutWhat(stashStage_)) },
            { "seconds", std::to_string(TabletReforgeGuards::kStepTimeoutMs / 1000) }, { "last", status_ } }));
    }
    void TickStash(const PluginSDK::Context* c, const std::filesystem::path& directory) {
        if (stashStage_ == StashStage::Finished || stashStage_ == StashStage::Idle ||
            stashStage_ == StashStage::ForgePass) return;
        const auto tickNow = Clock::now();
        if (!Foreground(c)) {
            // Paused: release what this plugin holds (its Ctrl, its left button) before
            // anything else, and stop the step's clock while the game is not in front. A cursor
            // proof starts again after the pause (its readings and its time limit), and a tablet
            // being checked is hovered again rather than judged where the player left the mouse.
            ReleaseHeldInputForPause();
            stepClock_.Pause(tickNow);
            ResetCursorProof();
            if (stashStage_ == StashStage::CheckTabletTooltip || stashStage_ == StashStage::WaitTabletClipboard)
                hoverPaused_ = true;
            // A Ctrl+C sent before the pause: the user's clipboard goes back now (over the game's copy,
            // or once it lands), not only when the game is in front again; the tablet is hovered again
            // after the pause anyway (HoverLost). Tick applies a settle still waiting each frame.
            if (stashStage_ == StashStage::WaitTabletClipboard && clipboardSnapshotValid_ && !clipboardSettlePending_)
                SettleClipboardSnapshot();
            if (stashStage_ == StashStage::PendingStart) {
                switch (DismissHostWindowForCycle(c)) {
                    case FocusHandoff::Focused: break;
                    case FocusHandoff::Pending:
                        status_ = Msg::TrF("status_focus_hiding");
                        return;
                    case FocusHandoff::CloseMenu:
                        status_ = Msg::TrF("status_focus_close_menu");
                        return;
                    case FocusHandoff::ClickGame:
                        status_ = Msg::TrF("status_focus_click_game");
                        return;
                    case FocusHandoff::OtherApplication:
                        status_ = Msg::TrF("status_focus_start_paused");
                        return;
                }
            }
            if (!Foreground(c)) {
                if (stashCycle_)
                    status_ = Msg::TrF("status_focus_paused");
                return;
            }
        }
        // Back in front after a pause: the confirmation windows still running get the paused time
        // back (a click delivered before the pause is judged on readings taken after it).
        const auto paused = stepClock_.Resume(tickNow);
        if (paused > Clock::duration::zero()) {
            using TabletReforgeGuards::ShiftedForPause;
            stashActionAt_ = ShiftedForPause(stashActionAt_, paused);
            clipboardDeadline_ = ShiftedForPause(clipboardDeadline_, paused);
            stashEmptyConfirmAt_ = ShiftedForPause(stashEmptyConfirmAt_, paused);
            stashMatchFailedAt_ = ShiftedForPause(stashMatchFailedAt_, paused);
            cursorProofBegan_ = ShiftedForPause(cursorProofBegan_, paused);
            cursorProofDeadline_ = ShiftedForPause(cursorProofDeadline_, paused);
            OnStashResume(tickNow);
        }
        if (stashStage_ != stepStage_) {
            stepStage_ = stashStage_;
            stepClock_.Restart(tickNow);
        } else if (stepClock_.Expired(tickNow)) {
            StopForStepTimeout(); return;
        }
        stashInputMode_ = stashStage_ == StashStage::NavigateTab ||
            stashStage_ == StashStage::NavigateCategory || stashStage_ == StashStage::NavigatePage ||
            stashStage_ == StashStage::AwaitPage || stashStage_ == StashStage::ReadPage ||
            stashStage_ == StashStage::WaitPull || stashStage_ == StashStage::CheckTabletTooltip ||
            stashStage_ == StashStage::WaitTabletClipboard || stashStage_ == StashStage::Deposit ||
            stashStage_ == StashStage::WaitDeposit;
        if (Clock::now() >= nextStashScan_) {
            // AwaitPage asks for full scans, which read the bag as well.
            if (stashStage_ != StashStage::AwaitPage) RequestScan(c, 1);
            if (stashInventoryId_ > 0 && TabletStashPanelOpen(c)) RequestScan(c, stashInventoryId_);
            nextStashScan_ = Clock::now() + std::chrono::milliseconds(125);
        }
        if (PumpInput(c)) return;
        if (PumpWorldClick(c)) return;
        // After a pause (the click that brought the game back may have picked an item up) or once the stash
        // opened for the cycle (the character walked to it): the next stash or bag click waits for fresh
        // readings of the mouse cursor (an item held, or no reading in time, stops the cycle).
        if (TabletReforgeGuards::RunPendingCursorProof(proveCursorBeforeClick_, stashInputMode_, false)) {
            if (!CursorProvenEmpty(c)) return;   // waiting (or stopped)
            proveCursorBeforeClick_ = false;
        }

        const auto now = Clock::now();
        if (now - stashActionAt_ < std::chrono::milliseconds(
            (stashStage_ == StashStage::ReadPage ||
             stashStage_ == StashStage::CheckTabletTooltip || stashStage_ == StashStage::WaitTabletClipboard ||
             stashStage_ == StashStage::WaitPull) ? 16 : 32)) return;
        if (stashStage_ == StashStage::CheckTabletTooltip &&
            now - stashActionAt_ < std::chrono::milliseconds(56)) return;
        if (stashStage_ == StashStage::CloseStashForBench) {
            if (TabletStashPanelOpen(c)) {
                if (!PressEscape(c)) { status_ = Msg::TrF("status_wait_close_stash"); return; }
                stashStage_ = StashStage::WaitStashClosed; stashActionAt_ = now; return;
            }
            stashStage_ = StashStage::FindBench;
        }
        if (stashStage_ == StashStage::WaitStashClosed) {
            if (TabletStashPanelOpen(c)) return;
            stashStage_ = StashStage::FindBench; stashActionAt_ = now;
        }
        if (stashStage_ == StashStage::FindBench) {
            // The search reads the entities and may walk the UI for the label: not on every frame.
            if (benchSearchAt_ != Clock::time_point{} && now - benchSearchAt_ < std::chrono::milliseconds(132)) return;
            benchSearchAt_ = now;
            const auto point = FindBenchScreenPoint(c);
            if (!point) { status_ = Msg::TrF("status_wait_bench"); return; }
            if (InventoryPanelSeenOpen(c)) { status_ = CloseInventoryStatus(); RequestScan(c, 1); return; }
            if (!ClickWorldPoint(c, *point, WorldTarget::Bench)) { status_ = WorldClickRefused(c, Msg::Key("status_bench_found")); return; }
            FirstWorldObjectClick(c, benchClicks_);
            stashStage_ = StashStage::WaitBenchOpen; stashActionAt_ = now;
            status_ = Msg::TrF("status_opening_bench"); return;
        }
        if (stashStage_ == StashStage::WaitBenchOpen) {
            // Give the character time to reach the prop. If the panel did not open,
            // retry the interaction after a pause instead of clicking rapidly.
            if (now - stashActionAt_ < std::chrono::milliseconds(369)) return;
            if (!AttachBench(c, directory, false) || !Ready(c)) {
                const auto point = FindBenchScreenPoint(c);
                if (point && benchClicks_.Exhausted()) {
                    Stop(Msg::TrF("stop_bench_not_open",
                        { { "count", std::to_string(TabletReforgeGuards::kMaxClickAttempts) } }));
                    return;
                }
                if (point && ClickWorldPoint(c, *point, WorldTarget::Bench)) {
                    benchClicks_.Count(PlayerWalkedSinceLastAttempt(c));
                    stashActionAt_ = now;
                    status_ = Msg::TrF("status_bench_retry");
                } else {
                    stashActionAt_ = now;
                    status_ = point ? WorldClickRefused(c, Msg::Key("status_bench_wait_available"))
                                    : Msg::TrF("status_bench_wait_available");
                }
                return;
            }
            stashInputMode_ = false; stashStage_ = StashStage::ForgePass;
            pending_ = true; area_ = c->Game.GetAreaChangeCounter();
            window_ = c->Game.GetGameWindow(); status_ = Msg::TrF("status_bench_opened");
            return;
        }
        if (stashStage_ == StashStage::CloseBenchForStash) {
            if (now - stashActionAt_ < std::chrono::milliseconds(132)) return;
            stashActionAt_ = now;
            switch (SeeBench(c)) {
                case BenchSight::Open:
                    if (!PressEscape(c)) { status_ = Msg::TrF("status_wait_close_bench"); return; }
                    targets_.reset(); benchClosedReadings_ = 0;
                    stashStage_ = StashStage::WaitBenchClosed; stashActionAt_ = now; return;
                case BenchSight::Unknown:
                    return;   // the next walk decides (the step clock bounds it); no Escape without a bench
                case BenchSight::Closed:
                    break;
            }
            targets_.reset(); stashStage_ = StashStage::FindStash;
        }
        if (stashStage_ == StashStage::WaitBenchClosed) {
            if (now - stashActionAt_ < std::chrono::milliseconds(132)) return;
            stashActionAt_ = now;
            if (SeeBench(c) != BenchSight::Closed) return;
            targets_.reset(); stashStage_ = StashStage::FindStash; stashActionAt_ = now;
        }
        if (stashStage_ == StashStage::FindStash) {
            if (TabletStashPanelOpen(c)) { stashStage_ = StashStage::WaitStashOpen; stashActionAt_ = now; }
            else {
                // A refused attempt (no object in view, a panel open, a key held) waits kWorldClickRetryMs:
                // never a stash object search and a game interface search on every frame.
                if (!worldClickThrottle_.Due(now)) return;
                worldClickThrottle_.Refused(now, TabletReforgeGuards::kWorldClickRetryMs);
                const auto point = FindOwnStashScreenPoint(c);
                if (!point) { status_ = Msg::TrF("status_wait_stash_object"); return; }
                if (InventoryPanelSeenOpen(c)) { status_ = CloseInventoryStatus(); RequestScan(c, 1); return; }
                if (!ClickWorldPoint(c, *point, WorldTarget::Stash)) { status_ = WorldClickRefused(c, Msg::Key("status_stash_found")); return; }
                worldClickThrottle_.Reset();
                FirstWorldObjectClick(c, stashClicks_);
                stashStage_ = StashStage::WaitStashOpen; stashActionAt_ = now;
                status_ = Msg::TrF("status_opening_own_stash"); return;
            }
        }
        if (stashStage_ == StashStage::WaitStashOpen) {
            // Initial interaction can send the character toward the stash. Wait for
            // that approach, then retry only if POEFixer still reports it closed.
            if (now - stashActionAt_ < std::chrono::milliseconds(369)) return;
            const auto tabs = c->Game.EnumerateStashTabs(PluginSDK::StashDomain::Own);
            if (!tabs.IsOpen()) {
                const auto point = FindOwnStashScreenPoint(c);
                if (point && stashClicks_.Exhausted()) {
                    Stop(Msg::TrF("stop_stash_not_open",
                        { { "count", std::to_string(TabletReforgeGuards::kMaxClickAttempts) } }));
                    return;
                }
                if (point && ClickWorldPoint(c, *point, WorldTarget::Stash)) {
                    stashClicks_.Count(PlayerWalkedSinceLastAttempt(c));
                    status_ = Msg::TrF("status_stash_retry");
                } else {
                    status_ = point ? WorldClickRefused(c, Msg::Key("status_stash_wait_interaction"))
                                    : Msg::TrF("status_stash_wait_interaction");
                }
                stashActionAt_ = now;
                return;
            }
            // The stash is open: the stash-object scan is not needed until it closes again.
            ReleaseScanFlags();
            stashActionAt_ = now;
            const auto* tabletTab = SelectedTabletTab(tabs);
            if (!tabletTab) { NoTabletTab(); return; }
            if (!TabletTabReady(c, tabs, *tabletTab, directory, now, false)) return;
            switch (TabletReforgeGuards::AfterStashOpened(stashStartChecked_, stashResumeForDeposit_)) {
                case TabletReforgeGuards::StashOpenedNext::StartChecks:
                    // The cycle opened the stash at Start: the same checks as a stash open at Start.
                    status_ = Msg::TrF("status_tablet_tab_selected");
                    RunStartChecks(c, now);
                    return;
                case TabletReforgeGuards::StashOpenedNext::ReturnBag:
                    stashStartChecked_ = true;   // the return step empties the bag
                    break;
                case TabletReforgeGuards::StashOpenedNext::ScanPages:
                    break;
            }
            stashInputMode_ = true; stashDepositInit_ = false;
            // The character walked to the stash since the stash object's click: the cursor is proven empty
            // again before the first stash or bag click (the return step's first Ctrl-click included).
            proveCursorBeforeClick_ = true;
            stashStage_ = StashStage::NavigateTab;
            stashUiCategory_ = stashUiPage_ = -1; stashActionAt_ = now;
            status_ = stashResumeForDeposit_
                ? Msg::TrF("status_stash_reopened")
                : Msg::TrF("status_tablet_tab_selected"); return;
        }
        if (stashStage_ == StashStage::PendingStart) {
            if (c->Game.IsHostAutomationActive()) { Stop(Msg::TrF("stop_other_automation")); return; }
            // The bag must be readable before anything is clicked; its tablets go back to the stash in
            // the start checks (RunStartChecks), none goes to the bench without the stash's checks.
            const auto initial = ReadBag(c);
            if (!initial.Supported) { Stop(Msg::TrF("stop_no_snapshots")); return; }
            if (!initial.Ready) { RequestScan(c, 1); return; }
            if (initial.AreaChangeCounter != area_) { Stop(Msg::TrF("stop_area_before_cycle")); return; }
            const auto tabs = c->Game.EnumerateStashTabs(PluginSDK::StashDomain::Own);
            if (!tabs.IsOpen()) {
                if (now - stashActionAt_ < std::chrono::milliseconds(kInitialStashOpenDelayMs)) {
                    status_ = Msg::TrF("status_wait_first_stash_click");
                    return;
                }
                // A refused attempt waits kWorldClickRetryMs (never two searches on consecutive frames).
                if (!worldClickThrottle_.Due(now)) return;
                worldClickThrottle_.Refused(now, TabletReforgeGuards::kWorldClickRetryMs);
                const auto point = FindOwnStashScreenPoint(c);
                if (!point) { status_ = Msg::TrF("status_wait_stash_object"); return; }
                if (InventoryPanelSeenOpen(c)) { status_ = CloseInventoryStatus(); RequestScan(c, 1); return; }
                if (!ClickWorldPoint(c, *point, WorldTarget::Stash)) { status_ = WorldClickRefused(c, Msg::Key("status_stash_found")); return; }
                worldClickThrottle_.Reset();
                FirstWorldObjectClick(c, stashClicks_);
                stashStage_ = StashStage::WaitStashOpen; stashResumeForDeposit_ = false;
                stashActionAt_ = now; status_ = Msg::TrF("status_opening_stash"); return;
            }
            // The stash is open: the stash-object scan is not needed until it closes again.
            ReleaseScanFlags();
            const auto* tabletTab = SelectedTabletTab(tabs);
            if (!tabletTab) { NoTabletTab(); return; }
            if (!TabletTabReady(c, tabs, *tabletTab, directory, now, true)) return;
            RunStartChecks(c, now);
            return;
        }
        if (now - stashActionAt_ < std::chrono::milliseconds(
            (stashStage_ == StashStage::ReadPage ||
             stashStage_ == StashStage::CheckTabletTooltip || stashStage_ == StashStage::WaitTabletClipboard ||
             stashStage_ == StashStage::WaitPull) ? 16 : 32)) return;
        // A refused hover (a key held, the controls republished) waits before ReadPage reads anything
        // again: never a mods read and a tooltip walk on consecutive frames.
        if (stashStage_ == StashStage::ReadPage && !hoverThrottle_.Due(now)) return;

        if (stashStage_ == StashStage::NavigateTab || stashStage_ == StashStage::NavigateCategory ||
            stashStage_ == StashStage::NavigatePage || stashStage_ == StashStage::ReadPage ||
            stashStage_ == StashStage::WaitPull ||
            stashStage_ == StashStage::Deposit || stashStage_ == StashStage::WaitDeposit) {
            // The page's UI (grid geometry and occupied cells) is walked again only when the cached
            // page is not usable (TabletReforgeGuards::StashRewalkDue): never walked for this page,
            // its controls replaced, or the page has not matched the host's inventory for a while.
            // A confirmed withdrawal updates the cached cells itself (EraseOccupiedSlot).
            bool walk = !stashTargets_;
            const bool readingPage = stashStage_ == StashStage::ReadPage && !stashPageInventorySnapshot_;
            if (!walk && readingPage) {
                const bool everWalked = stashPageRefreshAt_ != Clock::time_point{};
                const int64_t sinceWalk = everWalked ? MsBetween(stashPageRefreshAt_, now) : 0;
                if (!everWalked) {
                    walk = true;
                } else if (sinceWalk >= TabletReforgeGuards::kStashRewalkMs) {
                    const int64_t sinceFail = stashMatchFailedAt_ == Clock::time_point{}
                        ? -1 : MsBetween(stashMatchFailedAt_, now);
                    walk = TabletReforgeGuards::StashRewalkDue(true, StashCacheLive(c), sinceWalk, sinceFail);
                }
            }
            if (walk && !StashWalkDue(now)) {
                // Walked moments ago (another step): the cached page serves until the next walk may run.
                walk = false;
                if (!stashTargets_) {
                    status_ = Msg::TrF("status_wait_page_controls");
                    if (stashInventoryId_ > 0) RequestScan(c, stashInventoryId_);
                    return;
                }
            }
            if (walk) {
                const bool attached = AttachTabletStash(c, directory, false);
                if (readingPage) { stashPageRefreshAt_ = now; stashMatchFailedAt_ = {}; }
                if (!attached) {
                    // Another subtab of the Fragment tab shown (a Ctrl-click into the stash can show the
                    // pane it filled): its Tablets subtab is selected again. Otherwise no stash click until
                    // a walk finds the controls (the step's clock bounds the wait).
                    if (SelectHiddenTabletsSubtab(c, now)) return;
                    status_ = Msg::TrF("status_wait_page_controls");
                    if (stashInventoryId_ > 0) RequestScan(c, stashInventoryId_);
                    return;
                }
            }
        }
        const auto snapshot = ReadBag(c);
        if (!snapshot.Supported || !snapshot.Ready || snapshot.AreaChangeCounter != area_) {
            RequestScan(c, 1); return;
        }
        const auto& bag = Bag(c, snapshot.Value, snapshot.AreaChangeCounter, snapshot.ScanStamp);

        if (stashStage_ == StashStage::NavigateTab) {
            const auto& tab = stashTargets_->tabletTab;
            if (!Click(c, {static_cast<LONG>(tab.CenterX()), static_cast<LONG>(tab.CenterY())}, false)) {
                Stop(Msg::TrF("stop_subtab")); return;
            }
            UnbindStashPage();
            stashStage_ = stashResumeForDeposit_ ? StashStage::Deposit : StashStage::NavigateCategory;
            stashResumeForDeposit_ = false; stashActionAt_ = now;
            return;
        }
        if (stashStage_ == StashStage::NavigateCategory) {
            if (stashCategory_ >= stashCategories_.size()) { AdvanceStashPage(c); return; }
            const auto canonical = std::find_if(StashCategoryOrder.begin(), StashCategoryOrder.end(), [&](const char* key) {
                return stashCategories_[stashCategory_] == key;
            });
            if (canonical == StashCategoryOrder.end()) { Stop(Msg::TrF("stop_unknown_category")); return; }
            const auto index = static_cast<size_t>(canonical - StashCategoryOrder.begin());
            if (stashUiCategory_ != static_cast<int>(index)) {
                const auto button = stashTargets_->categories[index];
                const auto grid = stashTargets_->grid;
                // The cached button and the grid are still the live controls of the shown Tablets pane (the
                // game may show another subtab's pane after the Ctrl-clicks into the stash, with other
                // things under these points): else walked again first.
                const uintptr_t root = c->Ui.GetGameUiRoot();
                if (!LiveNode(c, button, root) || !LiveNode(c, grid, root)) { RewalkStashControls(now); return; }
                if (!ClickStashControl(c, {static_cast<LONG>(button.CenterX()), static_cast<LONG>(button.CenterY())}, false,
                                       {button, grid})) {
                    Stop(Msg::TrF("stop_category")); return;
                }
                stashUiCategory_ = static_cast<int>(index); stashUiPage_ = -1;
                UnbindStashPage(); stashActionAt_ = now; return;
            }
            stashStage_ = StashStage::NavigatePage;
        }
        if (stashStage_ == StashStage::NavigatePage) {
            if (stashUiPage_ != static_cast<int>(stashPage_)) {
                const auto button = stashTargets_->pages[stashPage_];
                const auto grid = stashTargets_->grid;
                const uintptr_t root = c->Ui.GetGameUiRoot();
                if (!LiveNode(c, button, root) || !LiveNode(c, grid, root)) { RewalkStashControls(now); return; }
                if (!ClickStashControl(c, {static_cast<LONG>(button.CenterX()), static_cast<LONG>(button.CenterY())}, false,
                                       {button, grid})) {
                    Stop(Msg::TrF("stop_page")); return;
                }
                stashUiPage_ = -2;
                UnbindStashPage();
                stashStage_ = StashStage::AwaitPage;
                stashActionAt_ = now;
                status_ = Msg::TrF("status_selecting_page", { { "page", std::to_string(stashPage_ + 1) }, { "pages", "6" } });
                return;
            }
            stashStage_ = StashStage::ReadPage;
        }
        if (stashStage_ == StashStage::AwaitPage) {
            // Bind the page the click selected to its inventory. Two pages can list the very same cells,
            // and a reading kept from the page shown before still carries that page's grid until a later
            // scan: only a reading with the grid where the walked UI draws it, measured by a full scan
            // that began after the click, binds (CycleGuards.h ScansSinceMark: the bag's stamps count the
            // scans, and that full scan stamped the bag and the page alike).
            if (inputPhase_ != InputPhase::Idle || worldClickPhase_ != WorldClickPhase::Idle) return;
            if (pageClickDoneAt_ == Clock::time_point{}) { pageClickDoneAt_ = now; return; }
            if (now - pageClickDoneAt_ < std::chrono::milliseconds(kPageSettleMs)) return;
            if (!pageBindScans_.Marked()) pageBindScans_.Mark(snapshot.ScanStamp);
            pageBindScans_.Observe(snapshot.ScanStamp);
            RequestScan(c, kFullScanId);
            if (!pageBindScans_.Ready() || stashCategory_ >= stashCategories_.size()) {
                status_ = Msg::TrF("status_wait_page_visible");
                return;
            }
            // The new page's cells: walked once the proof is ready (after the mark), again only when a walk
            // is due and the page did not match (between two walks the last one serves).
            bool walked = false;
            if ((!pageWalked_ || pageMatchFailed_) && StashWalkDue(now)) {
                pageWalked_ = AttachTabletStash(c, directory, false);
                walked = pageWalked_;
                if (!pageWalked_) {
                    if (SelectHiddenTabletsSubtab(c, now)) return;
                    status_ = Msg::TrF("status_wait_page_visible"); return;
                }
            }
            if (!pageWalked_ || !stashTargets_) return;
            // One attempt per new scan (the page's own reading must be that scan's), and after a new walk.
            if (!walked && pageTriedFresh_ == pageBindScans_.Fresh()) return;
            pageTriedFresh_ = pageBindScans_.Fresh();
            pageMatchFailed_ = true;
            const auto& category = stashCategories_[stashCategory_];
            const auto match = MatchVisibleStashPage(*stashTargets_, c->Inventory.GetAll(), category);
            if (match.state != TabletStashPageMatchState::Matched && match.state != TabletStashPageMatchState::Empty) {
                status_ = match.state == TabletStashPageMatchState::Ambiguous
                    ? Msg::TrF("status_wait_page_ambiguous") : Msg::TrF("status_wait_page_grid");
                return;
            }
            // That page's own reading, in one publication: its grid shown, from a scan begun after the click.
            const auto page = c->Inventory.ReadSnapshot(match.inventory.InventoryId);
            if (!page.Ready || page.AreaChangeCounter != area_ || !StashPageGridShown(*stashTargets_, page.Value) ||
                !pageBindScans_.BegunAfterMark(page.ScanStamp)) {
                status_ = Msg::TrF("status_wait_page_grid");
                return;
            }
            const auto bound = MatchBoundStashPage(*stashTargets_, page.Value, category, true);
            if (bound.state != TabletStashPageMatchState::Matched && bound.state != TabletStashPageMatchState::Empty) {
                status_ = Msg::TrF("status_wait_page_grid");
                return;
            }
            stashInventoryId_ = page.Value.InventoryId;
            pageSight_.Bound(page.ScanStamp);
            pageBindScans_.Reset();
            uiClickAborts_.Reset();
            stashPageInventorySnapshot_ = page.Value;
            stashUiPage_ = static_cast<int>(stashPage_);
            stashStage_ = StashStage::ReadPage;
            stashPageRefreshAt_ = now;   // the page's UI was walked after the click
            stashMatchFailedAt_ = {};
            stashActionAt_ = now;
            return;
        }
        if (stashStage_ == StashStage::ReadPage) {
            // The page is read only from the inventory AwaitPage bound to it: another page's kept
            // reading with the same cells is never taken for it. None bound: the page is selected again.
            if (stashInventoryId_ <= 0) {
                stashUiCategory_ = stashUiPage_ = -1; stashStage_ = StashStage::NavigateCategory; stashActionAt_ = now;
                return;
            }
            // Do not block page inspection on POEFixer's intermittent player-bag
            // grid loss. Empty pages can be advanced without needing a bag cell.
            TabletStashPageMatch match;
            if (stashPageInventorySnapshot_) {
                match.inventory = std::move(*stashPageInventorySnapshot_);
                stashPageInventorySnapshot_.reset();
                match.state = match.inventory.Items.empty()
                    ? TabletStashPageMatchState::Empty
                    : TabletStashPageMatchState::Matched;
            } else {
                match = ReadBoundPage(c, stashCategories_[stashCategory_]);
            }
            if (match.state == TabletStashPageMatchState::Ambiguous || match.state == TabletStashPageMatchState::Missing) {
                if (stashMatchFailedAt_ == Clock::time_point{}) stashMatchFailedAt_ = now;
                stashEmptyConfirmCategory_ = stashEmptyConfirmPage_ = -1;
                stashEmptyConfirmAt_ = {};
                status_ = match.state == TabletStashPageMatchState::Ambiguous
                    ? Msg::TrF("status_wait_page_ambiguous")
                    : Msg::TrF("status_wait_page_missing");
                if (stashInventoryId_ > 0) RequestScan(c, stashInventoryId_);
                return;
            }
            stashMatchFailedAt_ = {};
            {   // What was read of a tablet this page no longer lists is forgotten (TabletIdentity.h: the
                // game reuses a freed item's memory).
                std::unordered_set<uintptr_t> listed;
                for (const auto& item : match.inventory.Items) listed.insert(item.Address);
                modsCache_.Sweep(match.inventory.InventoryId, [&](uintptr_t address) { return listed.contains(address); });
            }
            if (match.state == TabletStashPageMatchState::Empty) {
                if (stashEmptyConfirmCategory_ != static_cast<int>(stashCategory_) ||
                    stashEmptyConfirmPage_ != static_cast<int>(stashPage_)) {
                    stashEmptyConfirmCategory_ = static_cast<int>(stashCategory_);
                    stashEmptyConfirmPage_ = static_cast<int>(stashPage_);
                    stashEmptyConfirmAt_ = now;
                    stashPageRefreshAt_ = {};
                    status_ = Msg::TrF("status_confirm_page_empty");
                    if (stashInventoryId_ > 0) RequestScan(c, stashInventoryId_);
                    return;
                }
                if (now - stashEmptyConfirmAt_ < std::chrono::milliseconds(975)) {
                    // Re-scan this active stash inventory while confirming. A
                    // transient empty page during POEFixer's page switch must
                    // not cause pages 2–6 to be skipped.
                    if (stashInventoryId_ > 0) RequestScan(c, stashInventoryId_);
                    return;
                }
                stashEmptyConfirmCategory_ = stashEmptyConfirmPage_ = -1;
                stashEmptyConfirmAt_ = {};
                AdvanceStashPage(c);
                return;
            }
            stashEmptyConfirmCategory_ = stashEmptyConfirmPage_ = -1;
            stashEmptyConfirmAt_ = {};
            std::vector<const PluginSDK::InventoryItem*> candidates;
            for (const auto& item : match.inventory.Items) {
                ParsedTablet parsed;
                const auto identity = Identity(c, match.inventory.InventoryId, item, &parsed);
                // A tablet of this page's category the cycle may take (ReforgeInputs.h): eligible, not
                // found Sanctified or produced this cycle, enough uses, not kept by the keep filter (an
                // unknown keep mod counts as present); its mods unread: left untouched.
                if (TabletCategory(identity) != stashCategories_[stashCategory_]) continue;
                // Its mods read but impossible for the tablet (ReforgeInputs.h ParseTabletMods): the reader
                // is wrong for this game version; nothing is clicked and the cycle stops.
                if (TabletModsUnreadable(identity, &parsed, stashRarityMask_, stashTypeRules_, exclusions_)) {
                    StopForUnreadableMods(); return;
                }
                // A mod of it neither the catalog nor the game data of this version has while the
                // category keeps mods: the keep filter cannot be evaluated; nothing is clicked and the
                // cycle stops. A mod only the game data has (no longer rolled, an old tablet) keeps the
                // tablet below (IsReforgeTablet false) without a stop.
                if (const auto unknown = TabletModUnknown(identity, &parsed, stashRarityMask_, stashTypeRules_, exclusions_)) {
                    StopForUnknownMod(*unknown); return;
                }
                if (!IsReforgeTablet(identity, &parsed, stashRarityMask_, stashTypeRules_, exclusions_)) continue;
                if (stashSkippedAddresses_.contains(item.Address)) continue;
                candidates.push_back(&item);
            }
            std::sort(candidates.begin(), candidates.end(), [](const auto* a, const auto* b) {
                return a->SlotY == b->SlotY ? a->SlotX < b->SlotX : a->SlotY < b->SlotY;
            });
            if (candidates.empty()) { AdvanceStashPage(c); return; }
            if (!PlayerInventoryGridReady(snapshot.Value)) {
                status_ = Msg::TrF("status_wait_bag_grid");
                RequestScan(c, 1);
                return;
            }
            if (!FirstFreeInventoryCell(snapshot.Value)) {
                if (CycleHasBatch(c, snapshot)) {
                    PauseCycleForBench(Msg::TrF("status_inventory_filled"));
                } else if (FirstBagTabletToReturn(c, snapshot)) {
                    BeginBagTabletReturn(c, Msg::TrF("status_return_filtered_free_space"));
                } else if (std::any_of(snapshot.Value.Items.begin(), snapshot.Value.Items.end(),
                               [&](const auto& entry) { return stashSessionAddresses_.contains(entry.Address); })) {
                    // Tablets this cycle withdrew fill the bag, and no trio of them fits together.
                    Stop(Msg::TrF("stop_bag_full"));
                } else {
                    // No tablet of this cycle: the bag is full of other items.
                    Stop(Msg::TrF("stop_bag_no_free_cell"));
                }
                return;
            }
            const auto* item = candidates.front();
            const auto point = TabletStashSlotCenter(*stashTargets_, item->SlotX, item->SlotY);
            if (!point) { Stop(Msg::TrF("stop_locate_cell")); return; }
            // A page that keeps republishing sends the same tablet back to ReadPage: hovering it
            // again is an input loop with a budget of its own.
            if (item->Address != hoverItem_) { hoverItem_ = item->Address; hoverTries_.Reset(); }
            if (hoverTries_.Exhausted()) {
                Stop(Msg::TrF("stop_hover_budget", { { "count", std::to_string(TabletReforgeGuards::kMaxClickAttempts) } }));
                return;
            }
            // UI controls and the bag grid can be republished between two polls, and a held key or
            // button refuses the move. No click has been sent yet: refresh and retry, kHoverRetryMs
            // later (the mods read and the tooltip walk below run only for a move that can be sent).
            const auto refuseHover = [&]() {
                status_ = Msg::TrF("status_wait_stable_controls");
                // A held key or button changes nothing on the page: only another refusal (the controls
                // republished) reads the page again.
                if (!TabletReforgeGuards::AnyKeyOrButtonHeld(ReadHeldInput())) {
                    stashPageInventorySnapshot_.reset();
                    stashPageRefreshAt_ = {};
                }
                if (stashInventoryId_ > 0) RequestScan(c, stashInventoryId_);
                hoverThrottle_.Refused(now);
            };
            if (!CursorMoveAllowed(c, *point)) { refuseHover(); return; }
            // The tablet as it is now (its mods read again): the withdrawal must bring exactly this
            // tablet into the bag (WaitPull), and it must still be a tablet the cycle may take by this
            // fresh reading (ReforgeInputs.h CheckBeforeHover: a kept reading may be another tablet's
            // that held the same memory). A refused read sends no input and tries again (the step's
            // clock bounds it); a tablet that no longer qualifies stays in the stash.
            ParsedTablet pendingParsed;
            auto pending = Identity(c, match.inventory.InventoryId, *item, &pendingParsed, nullptr, true);
            switch (CheckBeforeHover(pending, &pendingParsed, stashCategories_[stashCategory_], stashRarityMask_,
                                     stashTypeRules_, exclusions_)) {
                case HoverCheck::Skip:
                    stashSkippedAddresses_.insert(item->Address);   // never an input: the next candidate
                    return;
                case HoverCheck::ModsUnreadable:
                    StopForUnreadableMods();
                    return;
                case HoverCheck::ModUnknown:
                    StopForUnknownMod(TabletModUnknown(pending, &pendingParsed, stashRarityMask_, stashTypeRules_,
                                                       exclusions_).value_or(std::string()));
                    return;
                case HoverCheck::Wait:
                    status_ = Msg::TrF("status_wait_stable_controls");
                    if (stashInventoryId_ > 0) RequestScan(c, stashInventoryId_);
                    hoverThrottle_.Refused(now);
                    return;
                case HoverCheck::Hover:
                    break;
            }
            // What names this tablet's base before the cursor reaches it can never be its tooltip.
            TakeTooltipBaseline(c, pending.baseType);
            if (!MoveCursor(c, *point)) { tooltipJudge_.DropBaseline(); refuseHover(); return; }
            // The withdrawal click waits for a scan of the page begun after this move that shows it.
            MarkBoundPage(c);
            hoverTries_.Count();
            hoverSlotX_ = item->SlotX; hoverSlotY_ = item->SlotY;
            hoverPaused_ = false; tooltipAbsent_ = false; pendingCleared_ = false; tooltipConfirmDue_ = false;
            stashPendingItem_ = std::move(pending); stashExpectedBag_ = bag;
            stashBagStamp_ = snapshot.ScanStamp;
            stashStage_ = StashStage::CheckTabletTooltip; stashActionAt_ = now;
            status_ = Msg::TrF("status_checking_tablet");
            return;
        }
        if (stashStage_ == StashStage::WaitTabletClipboard) {
            // The game lost the focus since the Ctrl+C: the clipboard's text may be another window's
            // (the keys reached it, or the player copied there). It never decides: the clipboard is
            // settled and the tablet hovered again.
            if (hoverPaused_) { HoverLost(now); return; }
            // A change of the clipboard is recorded as the game's copy only once it was read and judged
            // the game's (below): a stop before that settles by who wrote it and what it holds
            // (SettleClipboardSnapshot), never over a sequence another program may have written.
            const DWORD sequenceNow = ::GetClipboardSequenceNumber();
            if (!stashPendingItem_ || !SameBagContents(bag, stashExpectedBag_)) {
                Stop(Msg::TrF("stop_copy_changed")); return;
            }
            if (sequenceNow == clipboardSequenceBeforeCopy_) {
                if (now < clipboardDeadline_) { status_ = Msg::TrF("status_wait_copy"); return; }
                Stop(Msg::TrF("stop_no_copy")); return;
            }
            std::wstring copiedText;
            DWORD copiedSequence = 0;
            // The writer of exactly the text read (read with it under the open clipboard).
            auto writer = TabletReforgeGuards::ClipboardWriter::Unknown;
            const auto read = ReadCopiedTabletText(copiedText, copiedSequence, writer);
            if (read == CopyRead::TooLarge) {
                // A text far larger than any item text replaced the clipboard: never the game's copy of
                // the tablet. It is the user's (or another program's): it stays, the snapshot is let go.
                DropClipboardSnapshot();
                Stop(Msg::TrF("stop_copy_foreign")); return;
            }
            if (read != CopyRead::Text) {
                // Busy (another program holds the clipboard open) or no text yet: read again until the
                // copy's deadline.
                if (now < clipboardDeadline_) { status_ = Msg::TrF("status_reading_copy"); return; }
                Stop(Msg::TrF("stop_read_copy")); return;
            }
            // The copied text is in the client's language: Unicode-normalize both sides.
            const auto copiedUtf8 = GameText::WideToUtf8(copiedText);
            const auto normalizedText = GameText::Normalize(copiedUtf8);
            const auto expectedBase = GameText::Normalize(stashPendingItem_->baseType);
            const bool baseMatches = !expectedBase.empty() &&
                normalizedText.find(expectedBase) != std::string::npos;
            const bool isSanctified = GameText::HasSanctifiedMarkerNormalized(normalizedText);
            const bool itemShape = TabletReforgeGuards::LooksLikeGameItemText(copiedUtf8);
            // The user's clipboard goes back only over the game's copy of the hovered tablet (not another
            // program's text, in the item-text shape, naming its base); any other text may be the user's
            // own copy and stays. A busy clipboard keeps the snapshot and Tick tries again.
            const auto action = TabletReforgeGuards::AfterCopiedTextRead(writer, itemShape, baseMatches);
            if (action == TabletReforgeGuards::ClipboardAction::Restore) {
                switch (RestoreClipboardSnapshot(copiedSequence)) {
                    case TabletReforgeGuards::ClipboardRestore::Busy: ScheduleClipboardRestore(copiedSequence); break;
                    case TabletReforgeGuards::ClipboardRestore::Failed: Stop(Msg::TrF("stop_clipboard_restore")); return;
                    case TabletReforgeGuards::ClipboardRestore::Restored:
                    case TabletReforgeGuards::ClipboardRestore::LeftAlone: break;
                }
            } else {
                DropClipboardSnapshot();
            }
            // The game copied the item under the cursor: the text is the hovered tablet's only while
            // the cursor stayed on it.
            if (!CursorAtHover()) { HoverLost(now); return; }
            // Only the game's own copy of this tablet decides: written by the game (or, the writer
            // unknown, in the game's item-text shape), naming its base and carrying its rarity line.
            switch (TabletReforgeGuards::JudgeCopiedText(TabletReforgeGuards::IsGameItemCopy(writer, itemShape),
                        baseMatches, GameText::CopiedTextHasRarityLine(copiedUtf8, stashPendingItem_->rarity), isSanctified)) {
                case TabletReforgeGuards::CopiedTextVerdict::Foreign:
                    Stop(Msg::TrF("stop_copy_foreign")); return;
                case TabletReforgeGuards::CopiedTextVerdict::Mismatch:
                    Stop(Msg::TrF("stop_copy_mismatch")); return;
                case TabletReforgeGuards::CopiedTextVerdict::Sanctified:
                    exclusions_.AddSanctified(*stashPendingItem_);
                    stashSkippedAddresses_.insert(stashPendingItem_->address);
                    stashPendingItem_.reset(); stashStage_ = StashStage::ReadPage; stashActionAt_ = now;
                    status_ = Msg::TrF("status_sanctified_left");
                    return;
                case TabletReforgeGuards::CopiedTextVerdict::NotSanctified:
                    break;
            }
            pendingCleared_ = true;
            // The game handled the hover (and every click sent before it) before it copied: the click waits
            // for a scan of the bound page begun after this verdict (TabletReforgeGuards::DecideWithdrawalClick).
            MarkBoundPage(c);
            stashStage_ = StashStage::CheckTabletTooltip; stashActionAt_ = now;
            status_ = Msg::TrF("status_text_verified");
            return;
        }
        if (stashStage_ == StashStage::CheckTabletTooltip) {
            if (!stashPendingItem_ || !SameBagContents(bag, stashExpectedBag_)) {
                Stop(Msg::TrF("stop_properties_changed")); return;
            }
            // The game lost the focus during the check (also after the verdict, before the click): the
            // page is selected and the tablet checked again (a look, a copy or a verdict from before the
            // pause never decides).
            if (hoverPaused_) { HoverLost(now); return; }
            // The tooltip, the copied text and the click are the hovered cell's only while the cursor is
            // there (the player took the mouse: the cycle stops).
            if (!CursorAtHover()) { HoverLost(now); return; }
            if (!pendingCleared_) {
                std::optional<bool> sanctified;
                if (tooltipConfirmDue_) {
                    // "Not Sanctified" from the first look counts only when a second one agrees.
                    if (now < tooltipConfirmAt_) return;
                    tooltipConfirmDue_ = false;
                    sanctified = ReadHoveredTabletSanctified(c, *stashPendingItem_, true).sanctified;
                    tooltipAbsent_ = !sanctified.has_value();
                } else if (!tooltipAbsent_) {
                    // Once its tooltip was not found, the copied text decides: the UI is not walked again.
                    const auto look = ReadHoveredTabletSanctified(c, *stashPendingItem_, false);
                    if (look.confirmDue) {
                        tooltipConfirmDue_ = true;
                        tooltipConfirmAt_ = now + std::chrono::milliseconds(kConfirmLookMs);
                        return;
                    }
                    sanctified = look.sanctified;
                    tooltipAbsent_ = !sanctified.has_value();
                }
                if (!sanctified) {
                    switch (BeginClipboardTabletRead(c)) {
                        case ClipboardStart::Moved:
                            HoverLost(now); return;
                        case ClipboardStart::Refused:
                            // The clipboard holds something that cannot be put back safely (a handle, too
                            // large): no Ctrl+C is sent, the user's clipboard stays as it is.
                            Stop(Msg::TrF("stop_inspection", { { "reason", clipboardReadFailure_ } })); return;
                        case ClipboardStart::Retry:
                            RequestScan(c, 1);
                            if (stashInventoryId_ > 0) RequestScan(c, stashInventoryId_);
                            if (now - stashActionAt_ < std::chrono::seconds(3)) {
                                status_ = Msg::TrF("status_wait_inspect", { { "reason", clipboardReadFailure_ } });
                                return;
                            }
                            Stop(Msg::TrF("stop_inspection", { { "reason", clipboardReadFailure_ } })); return;
                        case ClipboardStart::Started:
                            break;
                    }
                    stashStage_ = StashStage::WaitTabletClipboard; stashActionAt_ = now;
                    status_ = Msg::TrF("status_checking_text");
                    return;
                }
                if (*sanctified) {
                    exclusions_.AddSanctified(*stashPendingItem_);
                    stashSkippedAddresses_.insert(stashPendingItem_->address);
                    stashPendingItem_.reset(); stashStage_ = StashStage::ReadPage; stashActionAt_ = now;
                    status_ = Msg::TrF("status_sanctified_left");
                    return;
                }
                pendingCleared_ = true;   // proven not Sanctified: the next ticks only revalidate and click
                // The tooltip was the game's answer to the hover, so every click sent before the hover (the
                // page's button included, however late the game applied it) had taken effect: the click
                // waits for a scan of the bound page begun after this verdict.
                MarkBoundPage(c);
            }
            const auto match = ReadBoundPage(c, stashCategories_[stashCategory_]);
            const auto item = std::find_if(match.inventory.Items.begin(), match.inventory.Items.end(), [&](const auto& entry) {
                return entry.Address == stashPendingItem_->address;
            });
            // TabletReforgeGuards::DecideWithdrawalClick: the bound page shown by a scan begun after the
            // verdict (a reading from before can show a page switched away since), the checked tablet still
            // in the hovered cell, and still that tablet (its mods read again now: the game reuses the memory
            // of an item that moved).
            const bool pageReadable = match.state != TabletStashPageMatchState::Missing &&
                match.state != TabletStashPageMatchState::Ambiguous;
            const bool shownSinceVerdict = pageSight_.ShownSinceMark();
            const bool inHoveredCell = match.state == TabletStashPageMatchState::Matched &&
                item != match.inventory.Items.end() && item->SlotX == hoverSlotX_ && item->SlotY == hoverSlotY_;
            bool identityRead = false, sameTablet = false;
            if (pageReadable && shownSinceVerdict && inHoveredCell) {
                const auto current = Identity(c, match.inventory.InventoryId, *item, nullptr, &identityRead, true);
                sameTablet = identityRead && SameIdentity(current, *stashPendingItem_);
            }
            switch (TabletReforgeGuards::DecideWithdrawalClick(pageReadable, shownSinceVerdict, inHoveredCell,
                                                               identityRead, sameTablet)) {
                case TabletReforgeGuards::WithdrawalGate::Wait:
                    status_ = Msg::TrF("status_wait_revalidate");
                    if (stashInventoryId_ > 0) RequestScan(c, stashInventoryId_);
                    return;
                case TabletReforgeGuards::WithdrawalGate::ReadPageAgain:
                    // Another tablet (or none) lies in the checked cell now: the page is read again, and a
                    // tablet there is checked from the start before any click.
                    status_ = Msg::TrF("status_slot_changed");
                    stashPendingItem_.reset();
                    stashStage_ = StashStage::ReadPage;
                    stashPageInventorySnapshot_.reset();
                    stashPageRefreshAt_ = {};
                    stashActionAt_ = now;
                    if (stashInventoryId_ > 0) RequestScan(c, stashInventoryId_);
                    return;
                case TabletReforgeGuards::WithdrawalGate::Click:
                    break;
            }
            const auto point = TabletStashSlotCenter(*stashTargets_, item->SlotX, item->SlotY);
            if (!point) { Stop(Msg::TrF("stop_locate_tablet")); return; }
            // Rescans may legitimately advance POEFixer's scan stamp while the
            // hovered tooltip is being read. Start transfer verification from
            // the newest unchanged inventory snapshot.
            stashBagStamp_ = snapshot.ScanStamp;
            if (!ClickStashControl(c, *point, true, {stashTargets_->grid}, 0, kStashTabletHoverMs)) {
                Stop(Msg::TrF("stop_ctrl_click")); return;
            }
            // A retry of this withdrawal needs a scan begun after this click that shows the page.
            MarkBoundPage(c);
            pullAfterPause_ = false;
            stashPulledX_ = item->SlotX; stashPulledY_ = item->SlotY;
            stashStage_ = StashStage::WaitPull; stashPullRetries_ = 0; stashActionAt_ = now;
            status_ = Msg::TrF("status_withdrawing");
            RequestScan(c, 1); return;
        }
        if (stashStage_ == StashStage::WaitPull) {
            const bool inventoryUnchanged = SameBagContents(bag, stashExpectedBag_);
            const auto retryUnchangedWithdrawal = [&]() {
                // After a pause the shown page is unknown: no click on a stash cell, only the bag decides.
                if (pullAfterPause_ || !inventoryUnchanged || stashPullRetries_ != 0 || !stashPendingItem_) return false;
                const auto page = ReadBoundPage(c, TabletCategory(*stashPendingItem_));
                const auto stillPresent = std::find_if(page.inventory.Items.begin(), page.inventory.Items.end(),
                    [&](const auto& entry) { return entry.Address == stashPendingItem_->address; });
                const auto retryPoint = stillPresent == page.inventory.Items.end()
                    ? std::nullopt
                    : TabletStashSlotCenter(*stashTargets_, stillPresent->SlotX, stillPresent->SlotY);
                // The page shown by a scan begun after the first click; else no retry (the withdrawal is
                // judged unconfirmed when its window ends).
                if (stashInventoryId_ > 0 && !pageSight_.ShownSinceMark()) RequestScan(c, stashInventoryId_);
                if (page.state != TabletStashPageMatchState::Matched || !retryPoint || !pageSight_.ShownSinceMark())
                    return false;
                // Still the checked tablet in the cell the first click was sent to (its mods read again now).
                if (stillPresent->SlotX != stashPulledX_ || stillPresent->SlotY != stashPulledY_) return false;
                bool identityRead = false;
                const auto current = Identity(c, page.inventory.InventoryId, *stillPresent, nullptr, &identityRead, true);
                if (!identityRead || !SameIdentity(current, *stashPendingItem_)) return false;
                // A first click that picked the tablet up instead (no Ctrl reached the game) left it on
                // the cursor: the retry would put it down again. Nothing on the cursor, then retry.
                if (!CursorProvenEmpty(c)) return true;   // waiting (or stopped)
                if (!ClickStashControl(c, *retryPoint, true, {stashTargets_->grid}, 0, kStashTabletHoverMs)) return false;
                MarkBoundPage(c);
                stashPulledX_ = stillPresent->SlotX; stashPulledY_ = stillPresent->SlotY;
                ++stashPullRetries_;
                stashBagStamp_ = snapshot.ScanStamp;
                stashActionAt_ = now;
                status_ = Msg::TrF("status_retry_withdrawal");
                RequestScan(c, 1);
                return true;
            };
            if (snapshot.ScanStamp == stashBagStamp_) {
                if (now - stashActionAt_ < std::chrono::milliseconds(585)) { RequestScan(c, 1); return; }
                if (retryUnchangedWithdrawal()) return;
                if (now - stashActionAt_ < std::chrono::milliseconds(2250)) {
                    status_ = Msg::TrF("status_wait_withdrawal");
                    RequestScan(c, 1);
                    return;
                }
                Stop(stashPullRetries_ == 0
                    ? Msg::TrF("stop_withdraw_no_retry")
                    : Msg::TrF("stop_withdraw_after_retry"));
                return;
            }
            if (bag.size() != stashExpectedBag_.size() + 1) {
                if (now - stashActionAt_ < std::chrono::milliseconds(585)) {
                    RequestScan(c, 1);
                    return;
                }
                if (retryUnchangedWithdrawal()) return;
                if (now - stashActionAt_ < std::chrono::milliseconds(2250)) {
                    status_ = Msg::TrF("status_wait_withdrawal");
                    RequestScan(c, 1);
                    return;
                }
                Stop(inventoryUnchanged
                    ? (stashPullRetries_ == 0
                        ? Msg::TrF("stop_ctrl_no_transfer")
                        : Msg::TrF("stop_ctrl_no_transfer_retry"))
                    : Msg::TrF("stop_withdraw_unexpected_check"));
                return;
            }
            auto additions = bag;
            for (const auto& [address, old] : stashExpectedBag_) {
                const auto it = additions.find(address);
                if (it == additions.end() || it->second != old) { Stop(Msg::TrF("stop_withdraw_unexpected")); return; }
                additions.erase(it);
            }
            const auto& received = additions.begin()->second;
            // The bag must have received the hovered tablet itself (its mods and values), never
            // merely a tablet of the same kind. Its mods may need one more reading.
            if (!received.modsKnown && now - stashActionAt_ < std::chrono::milliseconds(2250)) {
                status_ = Msg::TrF("status_wait_withdrawal");
                RequestScan(c, 1);
                return;
            }
            if (!stashPendingItem_ || !received.identified || !SameIdentity(received, *stashPendingItem_) ||
                exclusions_.Excluded(received)) {
                Stop(Msg::TrF("stop_withdraw_mismatch")); return;
            }
            // Nothing else came onto the mouse cursor with it (readings taken since this one).
            if (!CursorProvenEmpty(c)) return;
            stashSessionAddresses_.insert(additions.begin()->first);
            // The stash cell is empty now: the cached page drops it instead of a new UI walk, and a
            // stash reading that still lists the withdrawn tablet never offers it again.
            if (stashTargets_) EraseOccupiedSlot(*stashTargets_, stashPulledX_, stashPulledY_);
            stashSkippedAddresses_.insert(stashPendingItem_->address);
            hoverItem_ = 0;   // the next tablet starts its own hover budget
            stashExpectedBag_ = bag; stashPendingItem_.reset(); stashPullRetries_ = 0; stashStage_ = StashStage::ReadPage;
            stashActionAt_ = now;
            // A pause during this withdrawal: the page shown now is selected and bound again first.
            if (pullAfterPause_) RestartStashNavigation(now);
            return;
        }

        if (stashStage_ == StashStage::Deposit || stashStage_ == StashStage::WaitDeposit) {
            if (!stashDepositInit_) { stashExpectedBag_ = bag; stashDepositInit_ = true; }
            if (stashStage_ == StashStage::WaitDeposit) {
                auto desired = stashExpectedBag_;
                const auto address = *stashDepositItem_;
                const auto selected = desired.find(address);
                if (selected == desired.end()) { Stop(Msg::TrF("stop_deposit_missing")); return; }
                desired.erase(selected);
                const bool fresh = snapshot.ScanStamp != stashBagStamp_;
                if (fresh && SameBagContents(bag, desired)) {
                    // The item left the bag: into the stash, not onto the mouse cursor (a click without
                    // Ctrl picks it up). Readings of the cursor taken since decide.
                    if (!CursorProvenEmpty(c)) return;
                    stashSessionAddresses_.erase(address);
                    stashExpectedBag_ = bag; stashDepositItem_.reset(); stashStage_ = StashStage::Deposit;
                    stashActionAt_ = now;
                    status_ = Msg::TrF("status_returning");
                } else {
                    // A newer scan may still precede the queued click/server update.
                    // Do not reject an unchanged bag or click the next tablet yet.
                    RequestScan(c, 1);
                    if (now - stashActionAt_ < std::chrono::milliseconds(2250)) return;
                    if (fresh && SameBagContents(bag, stashExpectedBag_) && stashDepositRetries_ == 0) {
                        const auto pending = std::find_if(snapshot.Value.Items.begin(), snapshot.Value.Items.end(),
                            [&](const auto& entry) { return entry.Address == address; });
                        if (pending != snapshot.Value.Items.end() && inputPhase_ == InputPhase::Idle) {
                            if (!CursorProvenEmpty(c)) return;   // waiting (or stopped)
                            // The proof's cursor scans leave the bag a kept copy without geometry: the
                            // retry's rectangle comes from a reading that measured the grid.
                            if (!bagSight_.measuredNow) { RequestScan(c, 1); return; }
                            const auto rect = ResolveItemRect(snapshot.Value, *pending, HasItemRects(snapshot.Value), true,
                                static_cast<float>(width_), static_cast<float>(height_));
                            if (rect && Click(c, {static_cast<LONG>(rect->x + rect->w / 2),
                                static_cast<LONG>(rect->y + rect->h / 2)}, true)) {
                                ++stashDepositRetries_; stashBagStamp_ = snapshot.ScanStamp; stashActionAt_ = now;
                                status_ = Msg::TrF("status_retry_deposit");
                                return;
                            }
                        }
                    }
                    Stop(Msg::TrF("stop_deposit_unconfirmed")); return;
                }
            }

            if (!PlayerInventoryGridReady(snapshot.Value)) {
                status_ = Msg::TrF("status_wait_bag_refresh");
                RequestScan(c, 1); return;
            }
            if (!Ready(c)) {
                status_ = Msg::TrF("status_refresh_stash_controls");
                if (!AttachTabletStashThrottled(c, directory, now)) SelectTabletsSubtab(c, now);
                RequestScan(c, 1); return;
            }
            const auto tablet = std::find_if(snapshot.Value.Items.begin(), snapshot.Value.Items.end(), [&](const auto& entry) {
                if (!bag.contains(entry.Address)) return false;
                // Final return empties the whole bag through the game's Ctrl-click routing.
                if (!stashDepositIneligibleOnly_) return true;
                // The tablet return (at Start, or to free space) touches only tablets: every one that is
                // not a reforge input of this cycle (BagTabletReturns).
                return BagTabletReturns(bag, entry);
            });
            if (tablet == snapshot.Value.Items.end()) {
                if (stashDepositIneligibleOnly_) {
                    stashDepositIneligibleOnly_ = false;
                    stashDepositInit_ = false;
                    stashExpectedBag_ = bag;
                    // The game may show another page, or another subtab's pane, after the Ctrl-clicks:
                    // the controls are walked again, and the page selected and bound again.
                    stashUiCategory_ = stashUiPage_ = -1;
                    UnbindStashPage();
                    stashTargets_.reset(); stashPageRefreshAt_ = {};
                    stashStage_ = StashStage::NavigateCategory;
                    stashActionAt_ = now;
                    status_ = Msg::TrF("status_filtered_returned");
                } else if (stashFromExhaustion_) {
                    stashStage_ = StashStage::Finished; stashCycle_ = false; stashInputMode_ = false;
                    ReleaseScanFlags();
                    status_ = Msg::TrF("status_finished_returned");
                } else {
                    if (stashCategory_ >= stashCategories_.size()) stashCategory_ = stashPage_ = 0;
                    stashUiCategory_ = stashUiPage_ = -1;
                    UnbindStashPage();
                    stashTargets_.reset(); stashPageRefreshAt_ = {};   // walked again after the Ctrl-clicks
                    stashStage_ = StashStage::NavigateCategory;
                    stashActionAt_ = now;
                    status_ = Msg::TrF("status_returned_continue");
                }
                return;
            }

            // Ctrl-clicking a tablet from the inventory lets the game place it
            // automatically in the open Tablet stash. No category or destination
            // page scan is needed for deposits.
            const auto rect = ResolveItemRect(snapshot.Value, *tablet, HasItemRects(snapshot.Value), true,
                static_cast<float>(width_), static_cast<float>(height_));
            if (!rect || !Click(c, {static_cast<LONG>(rect->x + rect->w / 2),
                static_cast<LONG>(rect->y + rect->h / 2)}, true)) {
                status_ = Msg::TrF("status_wait_deposit_input");
                RequestScan(c, 1);
                stashActionAt_ = now;
                return;
            }
            stashDepositRetries_ = 0;
            status_ = Msg::TrF("status_returning_count", { { "count", std::to_string(bag.size()) } });
            stashExpectedBag_ = bag; stashDepositItem_ = tablet->Address; stashBagStamp_ = snapshot.ScanStamp;
            stashStage_ = StashStage::WaitDeposit; stashActionAt_ = now; RequestScan(c, 1); return;
        }
    }
public:
    // The live debug recording's sampling interval (RecordDebugSample); the settings text names it.
    static constexpr int kDebugSampleMs = 293;
    // The pause before each tablet moved into the bench for a requested delay (the settings
    // tab's transfer speed explanation); the cycle applies the same scaling.
    static int EffectiveTransferDelayMs(int delayMs) { return FasterTransferDelayMs(delayMs); }
    // No SDK call here (the host may be unloading the DLL; it clears the scan flags itself): a held clipboard
    // snapshot is settled against the game's process recorded at the Ctrl+C, briefly
    // (SettleClipboardBeforeLeaving). Nothing here may throw (a destructor that throws ends POEFixer).
    ~TabletReforgeController() {
        try { StopDebugCapture(); } catch (...) {}
        ReleaseInput(); ReleaseWorldClick();
        ctx_ = nullptr;
        SettleClipboardBeforeLeaving();
    }
    bool DebugCaptureActive() const { return debugRecording_; }
    void StartDebugCapture(const std::filesystem::path& directory) {
        StopDebugCapture();
        try {
            const auto config = directory / "config";
            std::filesystem::create_directories(config);
            debugLog_.open(config / "tablet-reforge-live-debug.txt", std::ios::out | std::ios::trunc);
            if (!debugLog_) { status_ = Msg::TrF("status_debug_open_failed"); return; }
            debugStarted_ = Clock::now();
            debugNextSample_ = debugStarted_;
            debugRecording_ = true;
            debugLog_ << "TabletReforge live debug capture " << PluginVersion() << "\n"
                << "Started manually from Diagnostics. Samples every " << kDebugSampleMs << " ms until Stop is pressed.\n";
            status_ = Msg::TrF("status_debug_started");
        } catch (...) {
            debugRecording_ = false;
            status_ = Msg::TrF("status_debug_start_failed");
        }
    }
    void StopDebugCapture() {
        if (debugLog_.is_open()) {
            debugLog_ << "\nCapture stopped manually.\n";
            debugLog_.flush();
            debugLog_.close();
        }
        const bool wasRecording = debugRecording_;
        debugRecording_ = false;
        if (wasRecording) status_ = Msg::TrF("status_debug_saved");
    }
    bool Running() const { return phase_ != Phase::Idle; }
    bool StashCycleActive() const { return stashCycle_ && stashStage_ != StashStage::Finished; }
    bool Busy() const {
        if (pending_ || Running()) return true;
        return stashCycle_ && stashStage_ != StashStage::Idle && stashStage_ != StashStage::Finished;
    }
    // The status line; draw it with Msg::Render(Status(), PluginSDK::I18n::Tr).
    const Msg::Line& Status() const { return status_; }
    // The SDK call a refused Start found missing (nullptr: none), for the plugin's log line.
    const char* MissingHostCapability() const { return missingCapability_; }
    void Stop(Msg::Line reason) {
        // A recording keeps the last walk that found no Tablet stash targets: written now, at the stop.
        if (debugRecording_ && !failedStashWalk_.empty() && !pluginDirectory_.empty())
            WriteStashDiscoveryDump(pluginDirectory_, failedStashWalk_, failedStashWalkBudget_, "at the stop",
                                    failedStashWalkStats_, failedStashWalkVerdict_);
        failedStashWalk_.clear();
        // The user's clipboard comes back only while it still holds the game's copy.
        SettleClipboardSnapshot();
        hoverPaused_ = false; tooltipAbsent_ = false; pendingCleared_ = false;
        tooltipConfirmDue_ = false; tooltipJudge_.DropBaseline();
        ResetCursorProof(); benchClosedReadings_ = 0;
        ReleaseInput(); ReleaseWorldClick(); phase_ = Phase::Idle; pending_ = false; targets_.reset(); stashTargets_.reset();
        tabSelection_.Reset();
        pausedClick_ = TabletReforgeGuards::PausedClick::None; proveCursorBeforeClick_ = false; pullAfterPause_ = false;
        UnbindStashPage();
        stashCycle_ = false; stashInputMode_ = false; stashStage_ = StashStage::Idle; stepStage_ = StashStage::Idle;
        stashInventorySeeded_ = false; stashDepositIneligibleOnly_ = false; stashFromExhaustion_ = false;
        ReleaseScanFlags();
        scans_.Reset();
        stashPendingItem_.reset(); status_ = std::move(reason);
    }
    void Reset() { Stop(Msg::TrF(kIdleStatus)); }
    // OnEnable (disabling = false) / OnDisable (true): also clears the StashObjects scan flag on the host,
    // whatever set it. A disabled plugin gets no Tick: a copy of the game still to come is waited for here
    // briefly, as when the plugin is unloaded (SettleClipboardBeforeLeaving), then the snapshot is let go.
    void Reset(const PluginSDK::Context* c, bool disabling) {
        if (c) ctx_ = c;
        Reset();
        if (disabling) SettleClipboardBeforeLeaving();
        if (c) c->Overlay.SetEntityScanFlags(0);
    }
    void RequestStashCycle(const PluginSDK::Context* c, const std::vector<TabletHelperConfig::TypeConfig>& typeRules,
                           uint8_t rarityMask, int transferDelayMs, int pulseMs,
                           const std::string& tabletTabName = {}) {
        if (Busy() || stashCycle_) return;
        // A host older than the calls the cycle needs answers them empty or false: refuse with the
        // version to install rather than run a cycle that cannot see the stash or other automation.
        TabletReforgeGuards::HostCapabilities capabilities;
        capabilities.inventorySnapshots = c->Inventory.ReadSnapshot(1).Supported;
        capabilities.stashTabs = c->Game.HasStashTabs();
        capabilities.stashObjects = c->Game.HasStashObjects();
        capabilities.entityScanFlags = c->Overlay.HasEntityScanFlags();
        capabilities.controlNames = c->Ui.HasControlNames();
        capabilities.automationFlag = c->Game.HasHostAutomationFlag();
        capabilities.infoWindows = c->Overlay.HasInfoWindows();
        missingCapability_ = TabletReforgeGuards::FirstMissingCapability(capabilities);
        if (missingCapability_) {
            status_ = Msg::TrF("stop_host_too_old",
                { { "version", std::to_string(TabletReforgeGuards::kRequiredHostVersion) } });
            return;
        }
        stashCategories_.clear();
        for (const auto* key : StashCategoryOrder) {
            const auto rule = std::find_if(typeRules.begin(), typeRules.end(), [&](const auto& item) {
                return item.key == key && item.enabled;
            });
            if (rule != typeRules.end()) stashCategories_.emplace_back(key);
        }
        if (stashCategories_.empty() || rarityMask == 0) {
            status_ = Msg::TrF("status_select_category"); return;
        }
        stashCycle_ = true; stashStage_ = StashStage::PendingStart;
        stashInventorySeeded_ = false; stashStartChecked_ = false; stashActionAt_ = Clock::now();
        UnbindStashPage();
        stashPageRefreshAt_ = {}; stashMatchFailedAt_ = {};
        stashSessionAddresses_.clear(); stashSkippedAddresses_.clear();
        exclusions_.Clear();
        modsCache_.Clear();
        sweptBagStamp_ = 0; bagDeparted_.clear(); overtakenBagStamp_ = 0;
        identityCacheArea_ = ~0ull; identityCacheStamp_ = 0;
        tooltipJudge_.Forget();
        hoverPaused_ = false; tooltipAbsent_ = false; pendingCleared_ = false; tooltipConfirmDue_ = false;
        ResetCursorProof();
        stashWalkAt_ = {}; benchSearchAt_ = {}; benchClosedReadings_ = 0;
        scans_.Reset();
        bagMemo_.Reset(); bagSight_ = {}; hoverThrottle_.Reset(); worldClickThrottle_.Reset();
        stashTypeRules_ = typeRules;
        stashTabName_ = tabletTabName;
        stashResumeForDeposit_ = false;
        stashRarityMask_ = rarityMask; stashCategory_ = stashPage_ = 0;
        stashPendingItem_.reset(); stashFromExhaustion_ = false;
        stashDepositIneligibleOnly_ = false; stashDepositInit_ = false; stashDepositItem_.reset();
        inputTransferDelayMs_ = FasterTransferDelayMs(transferDelayMs);
        inputPulseMs_ = std::clamp(pulseMs, 12, 40);
        area_ = c->Game.GetAreaChangeCounter(); window_ = c->Game.GetGameWindow();
        ctx_ = c;
        stepStage_ = StashStage::Idle;   // the first TickStash starts the step clock
        pausedClick_ = TabletReforgeGuards::PausedClick::None; proveCursorBeforeClick_ = false; pullAfterPause_ = false;
        hoverItem_ = 0;
        benchClicks_.Reset(); stashClicks_.Reset(); tabSelection_.Reset(); hoverTries_.Reset();
        subtabClicks_.Reset(); uiClickAborts_.Reset(); subtabClickAt_ = {}; tabletsSubtabButton_.reset();
        lastTabletWalk_ = TabletReforgeGuards::TabletWalk::Unjudged;
        stashDiscoveryWritten_ = false;
        rejectedTabs_.clear(); failedStashWalk_.clear(); lastStashWalk_ = {};
        RequestStashObjectScan(c);
        const HWND gameWindow = c->Game.GetGameWindow();
        const HWND foreground = ::GetForegroundWindow();
        DWORD foregroundProcess = 0;
        if (foreground && foreground != gameWindow)
            ::GetWindowThreadProcessId(foreground, &foregroundProcess);
        bool closeRequested = false;
        // The Escape closes a POEFixer window in front, never while host automation drives the
        // game's input (the cycle's own gates then hold the start) and never with a key or button
        // held (Alt+Esc, Ctrl+Esc). The stop key ignores it (SendEscape).
        if (foreground && TabletReforgeGuards::ShouldSendMenuEscape(foreground == gameWindow,
                foregroundProcess == ::GetCurrentProcessId(), c->Game.IsHostAutomationActive()) &&
            !TabletReforgeGuards::AnyKeyOrButtonHeld(ReadHeldInput()))
            closeRequested = SendEscape();
        status_ = closeRequested
            ? Msg::TrF("status_closing_window")
            : Msg::TrF("status_starting");
    }
    void Tick(const PluginSDK::Context* c, const std::filesystem::path& directory) {
        ctx_ = c;
        if (pluginDirectory_ != directory) pluginDirectory_ = directory;
        if (clipboardSettlePending_) ApplyClipboardSettle();   // a stopped check's copy still to come
        RecordDebugSample(c);
        // Every frame of a cycle sees the bag's latest reading first (the memo tells a kept copy from
        // the scan it copies only when it saw that scan).
        if (Busy() && c->Game.IsInGame()) ReadBag(c);
        PumpScans(c);
        const auto now = Clock::now();
        // Esc held by the user stops the cycle; the plugin's own Esc (closing the stash, the bench or
        // a POEFixer window) is not the user's.
        const bool escDown = (::GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        if (!escDown) escUpSinceOwnEscape_ = true;
        if (Busy() && TabletReforgeGuards::IsUserEscape(escDown, ownEscapeSent_, MsBetween(ownEscapeAt_, now),
                                                        escUpSinceOwnEscape_)) {
            Stop(Msg::TrF("stop_esc")); return;
        }
        if (Busy() && (!c->Game.IsInGame() || c->Game.GetAreaChangeCounter() != area_ || c->Game.GetGameWindow() != window_)) {
            Stop(Msg::TrF("stop_window_area")); return;
        }
        // Another POEFixer automation (memory trade, Manual Buy, the auto-stash trip, trade recovery,
        // the lobby login) drives the game's input: the cycle stops at once rather than resume later
        // on a bag, a stash page and a bench that automation may have changed.
        if (Busy() && c->Game.IsHostAutomationActive()) { Stop(Msg::TrF("stop_other_automation")); return; }
        if (!c->Game.IsInGame()) return;
        if (stashCycle_ && stashStage_ != StashStage::Idle && stashStage_ != StashStage::ForgePass &&
            stashStage_ != StashStage::Finished) {
            TickStash(c, directory); return;
        }
        // Idle: nothing is scanned or read (every host read here costs the render thread).
        if (!Busy()) return;
        // The bench pass. The POEFixer settings window can take foreground focus while the game
        // stays attached: a pass in progress stops (a pending start waits for the game's focus).
        if (!Foreground(c)) {
            if (Running()) Stop(Msg::TrF("stop_focus_lost"));
            return;
        }
        if (PumpInput(c)) return;
        if (now >= nextScan_) {
            RequestScan(c, 1);
            nextScan_ = now + std::chrono::milliseconds(Running() ? 25 : 100);
        }
        if (pending_) {
            pending_ = false;
            if (c->Game.IsHostAutomationActive()) { Stop(Msg::TrF("stop_other_automation")); return; }
            if (!AttachBench(c, directory) || !Ready(c)) {
                Stop(Msg::TrF("stop_bench_controls")); return;
            }
            const auto snapshot = ReadBag(c);
            if (!snapshot.Supported) { Stop(Msg::TrF("stop_no_snapshots")); return; }
            // The character walked to the bench since the bench's click (and a pause while it opened may
            // have ended with a click in the game): the cursor is proven empty before the first transfer.
            proveCursorBeforeClick_ = true;
            Wait(c, Phase::InitialScan, snapshot.ScanStamp);
            status_ = Msg::TrF("status_reading_inventory"); return;
        }
        if (!Running()) return;
        if (!Ready(c)) { Stop(Msg::TrF("stop_bench_closed")); return; }
        if (now > deadline_) { Stop(Msg::TrF("stop_no_confirmation")); return; }
        const int phaseDelayMs = phase_ == Phase::WaitForge ? kForgeResultReadyPauseMs
            : ((phase_ == Phase::Transfer || phase_ == Phase::WaitTransfer)
                ? inputTransferDelayMs_ : kActionDelayMs);
        if (now - actionAt_ < std::chrono::milliseconds(phaseDelayMs)) return;
        const auto snapshot = ReadBag(c);
        if (!snapshot.Ready || snapshot.ScanStamp == stamp_) return;
        if (snapshot.AreaChangeCounter != area_) { Stop(Msg::TrF("stop_stale_inventory")); return; }
        const auto& inv = snapshot.Value;
        if (inv.TotalBoxesX != 12 || inv.TotalBoxesY != 5) { Stop(Msg::TrF("stop_grid_hidden")); return; }
        // The grid as the scan that took this stamp measured it: a cursor scan publishes the bag as a
        // kept copy without geometry (CycleGuards.h BagReadingMemo), which hides nothing. Only a scan
        // of the bag that found its grid hidden stops the pass.
        if (bagSight_.panel == TabletReforgeGuards::BagPanel::Unknown) { RequestScan(c, 1); return; }
        if (bagSight_.panel != TabletReforgeGuards::BagPanel::Open || !bagSight_.drawn) {
            Stop(Msg::TrF("stop_grid_hidden")); return;
        }
        const auto& bag = Bag(c, inv, snapshot.AreaChangeCounter, snapshot.ScanStamp);
        if (phase_ == Phase::InitialScan) {
            std::vector<ReforgeItem> candidates;
            for (const auto& [address, identity] : bag) {
                (void)address;
                if (ReforgeCandidate(identity, stashRarityMask_, stashTypeRules_)) candidates.push_back(identity);
            }
            batches_ = PlanReforge(std::move(candidates));
            expected_ = bag; batch_ = item_ = 0;
            if (batches_.empty()) {
                WriteScanDiagnostic(c, inv, bag, directory);
                stashFromExhaustion_ = true;
                PauseCycleForStash(Msg::TrF("status_no_trio_bag_returning"));
                return;
            }
            phase_ = Phase::Transfer;
        }
        if (phase_ == Phase::Transfer) {
            if (!SameBagContents(bag, expected_)) { Stop(Msg::TrF("stop_changed_outside")); return; }
            // A pending cursor proof (the pass began): an item held would be swapped by the Ctrl-click.
            if (TabletReforgeGuards::RunPendingCursorProof(proveCursorBeforeClick_, false, true)) {
                if (!CursorProvenEmpty(c)) return;   // waiting (or stopped); deadline_ bounds the pass
                proveCursorBeforeClick_ = false;
            }
            const auto target = batches_[batch_][item_];
            auto item = std::find_if(inv.Items.begin(), inv.Items.end(), [&](const auto& i) {
                const auto found = bag.find(i.Address);
                return i.Address == target.address && found != bag.end() &&
                    SameTabletProperties(found->second, target) &&
                    ReforgeCandidate(found->second, stashRarityMask_, stashTypeRules_, false);
            });
            if (item == inv.Items.end()) {
                item = std::find_if(inv.Items.begin(), inv.Items.end(), [&](const auto& i) {
                    const auto found = bag.find(i.Address);
                    return found != bag.end() && i.SlotX == target.x && i.SlotY == target.y &&
                        SameTabletProperties(found->second, target) &&
                        ReforgeCandidate(found->second, stashRarityMask_, stashTypeRules_, false);
                });
            }
            if (item == inv.Items.end()) {
                item = std::find_if(inv.Items.begin(), inv.Items.end(), [&](const auto& i) {
                    const auto found = bag.find(i.Address);
                    return found != bag.end() && SameTabletProperties(found->second, target) &&
                        ReforgeCandidate(found->second, stashRarityMask_, stashTypeRules_, false);
                });
            }
            if (item == inv.Items.end()) { Stop(Msg::TrF("stop_tablet_missing")); return; }
            // The click's rectangle comes from a reading that measured the grid now (never a kept copy).
            if (!bagSight_.measuredNow) { RequestScan(c, 1); return; }   // the next reading (deadline_)
            // The tablet the click moves, its mods read again now: exactly the planned one.
            const auto current = Identity(c, kBagInventoryId, *item, nullptr, nullptr, true);
            if (!current.modsKnown) { RequestScan(c, 1); return; }   // refused read: the next reading (deadline_)
            if (!SameIdentity(current, target)) { Stop(Msg::TrF("stop_tablet_changed")); return; }
            const auto rect = ResolveItemRect(inv, *item, HasItemRects(inv), true,
                static_cast<float>(width_), static_cast<float>(height_));
            if (!rect || !Click(c, {static_cast<LONG>(rect->x + rect->w / 2), static_cast<LONG>(rect->y + rect->h / 2)}, true, inputPulseMs_)) {
                Stop(Msg::TrF("stop_input_not_sent")); return;
            }
            status_ = Msg::TrF("status_reforging_batch",
                { { "batch", std::to_string(batch_ + 1) }, { "total", std::to_string(batches_.size()) } });
            Wait(c, Phase::WaitTransfer, snapshot.ScanStamp); return;
        }
        if (phase_ == Phase::WaitTransfer) {
            auto desired = expected_;
            const auto& transferred = batches_[batch_][item_];
            // The bag must lose the planned tablet itself, never another one like it.
            const auto expectedItem = std::find_if(desired.begin(), desired.end(), [&](const auto& entry) {
                return SameIdentity(entry.second, transferred);
            });
            if (expectedItem == desired.end()) { Stop(Msg::TrF("stop_plan_mismatch")); return; }
            desired.erase(expectedItem);
            if (SameBagContents(bag, expected_)) return;
            // A reading that cannot tell the planned tablet from a tablet like it proves nothing.
            if (!ReadingCanProve(bag, transferred)) { RequestScan(c, 1); return; }
            if (!SameBagContents(bag, desired)) {
                if (transferMismatchAt_ == Clock::time_point{}) {
                    transferMismatchAt_ = now;
                    if (debugRecording_ && debugLog_) {
                        debugLog_ << "\nTRANSFER_MISMATCH batch=" << batch_ + 1 << " input=" << item_ + 1
                            << " expected_count=" << desired.size() << " observed_count=" << bag.size()
                            << " mods_unavailable=" << identityReadMisses_ << " carried=" << identityCarried_ << "\n";
                        auto dump = [&](const char* label, const auto& contents) {
                            for (const auto& [address, identity] : contents)
                                debugLog_ << label << " address=" << address << " slot=" << identity.x << "," << identity.y
                                    << " rarity=" << identity.rarity << " level=" << identity.level
                                    << " identified=" << identity.identified << " corrupted=" << identity.corrupted
                                    << " sanctified=" << identity.sanctified << " stack=" << identity.stack
                                    << " mods_known=" << identity.modsKnown << " path=" << identity.path << "\n";
                        };
                        dump("expected", desired); dump("observed", bag); debugLog_.flush();
                    }
                }
                if (transferMismatchStamp_ != snapshot.ScanStamp) {
                    transferMismatchStamp_ = snapshot.ScanStamp; ++transferMismatchScans_;
                }
                RequestScan(c, 1);
                if (now - transferMismatchAt_ < std::chrono::milliseconds(1000) || transferMismatchScans_ < 3) return;
                Stop(Msg::TrF("stop_transfer_mismatch")); return;
            }
            // The tablet left the bag: into the bench, not onto the mouse cursor (a click whose Ctrl
            // did not reach the game picks it up).
            if (!CursorProvenEmpty(c)) return;
            transferMismatchAt_ = {}; transferMismatchScans_ = 0;
            expected_ = std::move(desired);
            phase_ = ++item_ == 3 ? Phase::Forge : Phase::Transfer;
            actionAt_ = now; deadline_ = now + std::chrono::seconds(6); return;
        }
        if (phase_ == Phase::Forge) {
            const auto& button = targets_->button;
            if (!SameBagContents(bag, expected_) || !Click(c, {static_cast<LONG>(button.CenterX()), static_cast<LONG>(button.CenterY())}, false)) {
                Stop(Msg::TrF("stop_before_reforge")); return;
            }
            Wait(c, Phase::WaitForge, snapshot.ScanStamp); return;
        }
        if (phase_ == Phase::WaitForge) {
            const auto& output = targets_->output;
            if (!SameBagContents(bag, expected_) || !Click(c, {static_cast<LONG>(output.CenterX()), static_cast<LONG>(output.CenterY())}, true)) {
                Stop(Msg::TrF("stop_before_collect")); return;
            }
            status_ = Msg::TrF("status_picking_result");
            Wait(c, Phase::WaitResult, snapshot.ScanStamp); return;
        }
        if (phase_ == Phase::WaitResult) {
            if (SameBagContents(bag, expected_)) return;
            auto additions = bag;
            for (const auto& [address, identity] : expected_) {
                (void)address;
                const auto item = std::find_if(additions.begin(), additions.end(), [&](const auto& entry) {
                    return SameTabletProperties(entry.second, identity);
                });
                if (item == additions.end()) { Stop(Msg::TrF("stop_unexpected_contents")); return; }
                additions.erase(item);
            }
            if (additions.size() != 1) { Stop(Msg::TrF("stop_unexpected_result")); return; }
            // The result is remembered by its mods so it never becomes an input again this cycle,
            // even if the game returned it identified. Its mods are read again now, never taken from a
            // kept reading (the game reuses a consumed input's memory for the result): wait for a
            // reading that has them (deadline_), and for the bag's own reading to agree with them.
            const auto resultEntry = std::find_if(inv.Items.begin(), inv.Items.end(), [&](const auto& i) {
                return i.Address == additions.begin()->first;
            });
            if (resultEntry == inv.Items.end()) { Stop(Msg::TrF("stop_unexpected_result")); return; }
            const auto result = Identity(c, kBagInventoryId, *resultEntry, nullptr, nullptr, true);
            if (!result.modsKnown) { RequestScan(c, 1); return; }
            if (!SameIdentity(result, additions.begin()->second)) { RequestScan(c, 1); return; }
            if (TabletCategory(result) != TabletCategory(batches_[batch_][0]) ||
                result.rarity != batches_[batch_][0].rarity) {
                Stop(Msg::TrF("stop_unexpected_result")); return;
            }
            if (!CursorProvenEmpty(c)) return;   // nothing else came onto the mouse cursor
            exclusions_.AddResult(result);
            for (const auto& tablet : batches_[batch_]) stashSessionAddresses_.erase(tablet.address);
            stashSessionAddresses_.insert(additions.begin()->first);
            expected_ = bag;
            if (++batch_ == batches_.size()) {
                PauseCycleForStash(Msg::TrF("status_pass_complete"));
                return;
            }
            item_ = 0; phase_ = Phase::Transfer; actionAt_ = now; deadline_ = now + std::chrono::seconds(6);
        }
    }
private:
    const char* missingCapability_ = nullptr;
};
} // namespace TabletReforge
