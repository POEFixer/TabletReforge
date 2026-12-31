#pragma once
// The automatic stash -> Reforging Bench -> stash cycle, run on the render thread from the plugin's DrawUI
// (Tick). Every host read costs frame time, so idle ticks read nothing and the cycle keeps its readings per
// item (mods) and per page (the Tablet stash UI). Every input goes through SendInput behind the guards of
// CycleGuards.h.
// A relic run (CycleKind::BagRelics, RelicReforge.h) is the same machine without the stash: the relics of the
// bag into the bench and the results back into the bag.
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
#include "RelicReforge.h"
#include "RelicTexts.h"
#include "ReforgeDefaults.h"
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
using TabletHelper::GridDrawn;
using TabletHelper::HasItemRects;
using TabletHelper::NormalizeIdentifier;
using TabletHelper::ParsedTablet;
using TabletHelper::ParseTypeOnly;
using TabletHelper::ResolveItemRect;
namespace Msg = TabletReforgeText;
class TabletReforgeController {
    using Clock = std::chrono::steady_clock;
    // For the diagnostic file headers: POEFIXER_PLUGIN_INFO in TabletReforge.cpp is the one source.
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
    enum class Phase { Idle, InitialScan, Transfer, WaitTransfer, Forge, WaitForge, WaitResult,
        RelicStart, RelicHover, RelicCheck, RelicCopy, RelicClick, RelicAccept };   // a relic run only
    enum class StashStage { Idle, PendingStart, NavigateTab, NavigateCategory, NavigatePage, AwaitPage,
        ReadPage, WaitPull, CheckTabletTooltip, WaitTabletClipboard, Deposit, WaitDeposit, Finished,
        CloseStashForBench, WaitStashClosed, FindBench, WaitBenchOpen, ForgePass,
        CloseBenchForStash, WaitBenchClosed, FindStash, WaitStashOpen };
    Phase phase_ = Phase::Idle;
    uint64_t identityCacheArea_ = ~0ull, identityCacheStamp_ = 0;
    std::map<uintptr_t, ReforgeItem> identityCache_;
    std::map<uintptr_t, ParsedTablet> parsedCache_;
    std::map<uintptr_t, RelicReading> relicCache_;   // the bag's relics, in a relic run
    // What one read of an item's mods gives the cycle, kept per item (ItemReadCache): the bag and the stash
    // pages are read every scan, their mods once per item.
    struct ModsReading {
        int rarity = 0, level = 0;
        bool identified = false, corrupted = false, sanctifiedMarker = false;
        ParsedTablet parsed;
        RelicReading relic;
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
    // What the running cycle reforges (after it ended: the last one).
    CycleKind cycleKind_ = CycleKind::Tablets;
    // A relic run: the player's choice, the trios done, when the step at the bench began, the scan stamps of the
    // bench's inventories at that moment (only a newer reading counts), and whether the Reforge button was off
    // with the bench empty (RelicReforge.h DecideTrioStart).
    RelicRules relicRules_;
    int relicTrios_ = 0;
    Clock::time_point relicStepAt_{}, benchWalkAt_{};
    uint64_t benchInputMark_ = 0, benchOutputMark_ = 0;
    bool benchOffWhenEmpty_ = false;
    // The click in flight presses Reforge for relics: its button goes down only while the game's is still on.
    bool pressNeedsButtonOn_ = false;
    // The tooltip of the item under the cursor is looked at this long after the cursor reached it, and the last
    // one's is gone this long after its item left the bag.
    static constexpr int kRelicTooltipMs = 96, kRelicNextHoverMs = 60;
    uint64_t area_ = 0, stamp_ = 0;
    HWND window_ = nullptr;
    LONG width_ = 0, height_ = 0;
    std::optional<BenchTargets> targets_;
    std::optional<TabletStashTargets> stashTargets_;
    StashStage stashStage_ = StashStage::Idle;
    bool stashCycle_ = false, stashInputMode_ = false, stashDepositInit_ = false;
    // The start checks (the bag's tablets returned, a full bag refused) ran this cycle.
    bool stashStartChecked_ = false;
    static constexpr int kInitialStashOpenDelayMs = 224;
    // The pause after a click on the stash or the bench, and between two looks whether it opened.
    static constexpr int kOpenLookMs = 369;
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
    std::unordered_set<uintptr_t> stashSkippedAddresses_;   // on the bound page (UnbindStashPage clears it)
    int stashUiCategory_ = -1, stashUiPage_ = -1;
    // The shown page's inventory (0: none bound). Bound only by AwaitPage, from a reading with the page's
    // grid by a full scan begun after the page click (pageBindScans_); dropped at every page, category or
    // subtab click and after a pause. pageSight_ judges each later reading of it.
    int stashInventoryId_ = 0;
    TabletReforgeGuards::ScansSinceMark pageBindScans_;
    TabletReforgeGuards::PageSight pageSight_;
    TabletReforgeGuards::BoundPageLoss pageLoss_;
    // When AwaitPage first saw the page click done ({}: not yet); the proof begins kPageSettleMs later.
    // pageWalked_: the page's UI was walked after the proof became ready (its cells); pageTriedFresh_: the
    // scan count the last binding attempt saw (one attempt per new scan, whatever the walk throttle).
    Clock::time_point pageClickDoneAt_{};
    bool pageWalked_ = false, pageMatchFailed_ = false;
    int pageTriedFresh_ = -1;
    static constexpr int kPageSettleMs = 100;
    // The host's full scan measures every inventory shown: the only one that measures a page whose inventory
    // is not known yet.
    static constexpr int kFullScanId = -1;
    uint64_t stashBagStamp_ = 0;
    std::optional<PluginSDK::Inventory> stashPageInventorySnapshot_;
    int stashPullRetries_ = 0, stashDepositRetries_ = 0;
    // Since when the bound page has read empty ({}: it has not); confirmed kEmptyPageConfirmMs later.
    Clock::time_point stashEmptyConfirmAt_{};
    static constexpr int kEmptyPageConfirmMs = 975;
    // stashPageRefreshAt_: when the bound page's UI was last walked ({}: walk at the next read); stashWalkAt_
    // below is the last walk of any step. stashMatchFailedAt_: since when the page has not matched the host's
    // inventory ({}: it matches).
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
    static constexpr int kActionDelayMs = 142;
    int inputTransferDelayMs_ = 142;
    // The bench needs this long to produce its result before the pickup click.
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
    // A world click's button goes down only after fresh readings show no item on the mouse cursor (a click on
    // the floor would drop it) and, for the stash or the bench object, after fresh bag readings found the
    // inventory panel closed.
    TabletReforgeGuards::CursorHoldCheck worldCursorCheck_;
    bool worldCursorVerified_ = false;
    TabletReforgeGuards::PanelClosedCheck worldPanelCheck_;
    bool worldPanelVerified_ = false;
    Clock::time_point worldCursorDeadline_{};
    // Every bag reading goes through bagMemo_ (CycleGuards.h BagReadingMemo); bagSight_ is what the latest
    // one shows (ReadBag).
    TabletReforgeGuards::BagReadingMemo bagMemo_;
    TabletReforgeGuards::BagSight bagSight_;
    TabletReforgeGuards::ScanSequencer scans_;

    // The pending UI or item click: the screen point the cursor was moved to, and how far the last one had
    // got when a focus change interrupted it (never sent again: OnStashResume decides the step).
    POINT inputScreen_{};
    // The stash controls the click in flight is meant for (a category or page button, the stash grid): each
    // must still be the live, visible control right before the click's Ctrl or button goes down (PumpInput),
    // else the stash is selected again (AbortStashUiClick). Empty: no such check (the bench, the bag).
    std::vector<BenchNode> inputLiveTargets_;
    TabletReforgeGuards::PausedClick pausedClick_ = TabletReforgeGuards::PausedClick::None;
    // proveCursorBeforeClick_: the next stash, bag or bench click waits for a cursor proof
    // (TabletReforgeGuards::RunPendingCursorProof). pullAfterPause_: a pause during a withdrawal that may
    // have reached the game: it is only confirmed (no retry click), and the page is selected again after it.
    bool proveCursorBeforeClick_ = false, pullAfterPause_ = false;

    // The step watchdog (kStepTimeoutMs with the game in front) and the budgets of the loops that send input
    // (kMaxClickAttempts each).
    TabletReforgeGuards::StepClock stepClock_;
    StashStage stepStage_ = StashStage::Idle;
    TabletReforgeGuards::AttemptBudget benchClicks_, stashClicks_, hoverTries_;
    // The Tablet stash tab's clicks and confirmed pane, one stash visit's worth (CycleGuards.h
    // TabletTabSelection).
    TabletReforgeGuards::TabletTabSelection tabSelection_;
    // Clicks on the Tablets subtab while another subtab of the Fragment tab is shown (reset once the Tablets
    // pane is found), and stash UI clicks dropped because their control changed before the press (reset once
    // a page is bound).
    TabletReforgeGuards::AttemptBudget subtabClicks_, uiClickAborts_;
    // The Tablets subtab button the last walk found while the Tablets pane was hidden, and the last click on
    // it: the next one waits kSubtabClickSettleMs (the walks in between find the pane once the game shows
    // it).
    std::optional<BenchNode> tabletsSubtabButton_;
    Clock::time_point subtabClickAt_{};
    static constexpr int kSubtabClickSettleMs = 600;
    // What the last walk of the stash interface found (AttachTabletStash).
    TabletReforgeGuards::TabletWalk lastTabletWalk_ = TabletReforgeGuards::TabletWalk::Unjudged;
    uintptr_t hoverItem_ = 0;
    float lastLookX_ = 0, lastLookY_ = 0;   // where the player stood (PlayerWalkedSinceLastLook)
    bool lastLookValid_ = false;

    // The StashObjects entity scan, held while the cycle looks for the stash object.
    TabletReforgeGuards::ScanFlagLease scanFlags_;
    const PluginSDK::Context* ctx_ = nullptr;
    bool stashDiscoveryWritten_ = false;   // tablet-stash-discovery.txt: once per cycle start
    // The automatic tab choices this cycle found to show no Tablets subtab, by the host's tab index and name:
    // SelectedTabletTab skips the tab with both, so another tab of the same name is still tried.
    std::vector<std::pair<int, std::string>> rejectedTabs_;
    // The last Tablet stash walk for the debug recording: node count, budget left, visible nodes the depth
    // limit dropped (ReadUi), and the UI scale of its pixel floors.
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

    // The plugin's own Escape: the stop key ignores it until the key was read up once after it
    // (TabletReforgeGuards::IsUserEscape).
    bool ownEscapeSent_ = false;
    bool escUpSinceOwnEscape_ = true;
    Clock::time_point ownEscapeAt_{};

    TooltipJudge tooltipJudge_;
    // The stash tablet being checked: the screen point and the stash cell the cursor was moved to. The
    // tooltip and the copied text are that tablet's only while the cursor is still there (CursorAtHover).
    // hoverPaused_: the game lost the focus since the hover, so the tablet is hovered again instead of the
    // cycle stopping.
    POINT hoverScreen_{};
    int hoverSlotX_ = -1, hoverSlotY_ = -1;
    bool hoverPaused_ = false;
    // tooltipAbsent_: its tooltip was not found, so the copied text decides and the UI is not walked again
    // for it. pendingCleared_: it was proven not Sanctified (tooltip or copied text).
    bool tooltipAbsent_ = false, pendingCleared_ = false;

    // The item on the mouse cursor (inventory 13), proven empty by two readings taken since the proof began:
    // at the start checks and before a withdrawal, a deposit, a bench transfer or a result is taken as done.
    // Any input the plugin sends ends a running proof.
    TabletReforgeGuards::CursorHoldCheck cursorProof_;
    bool cursorProofActive_ = false;
    Clock::time_point cursorProofBegan_{}, cursorProofDeadline_{};
    // An empty proof stands while no input was sent since (TabletReforgeGuards::CursorProofStands).
    bool cursorProven_ = false;
    Clock::time_point cursorProvenAt_{};
    // A proof usually takes two scans (tens of ms): the status line names it only when it lasts.
    static constexpr int kCursorProofStatusMs = 300;

    // The last walk of the Tablet stash UI by any step (StashWalkDue).
    Clock::time_point stashWalkAt_{};
    // The last search for the Reforging Bench in the world (entities, then its label in the UI).
    Clock::time_point benchSearchAt_{};
    // The last bench walk (AttachBench) found the bench's window but not its controls, and the count of such
    // walks in WaitBenchOpen.
    bool benchWindowShown_ = false;
    TabletReforgeGuards::UnknownBench unknownBench_;
    // Consecutive walks that found no open Reforging Bench (SeeBench): closed only after two.
    int benchClosedReadings_ = 0;
    // What the world click in flight targets; CheckWorldTarget proves it right before the button goes down.
    // Stash, Bench: the object in the world, projected to worldClickClient_. UiButton: a walked control
    // (worldClickNode_, the Tablets subtab). StashTab: a stash tab button or the list toggle the host names
    // (worldClickTab_). None: nothing goes down.
    enum class WorldTarget { None, Stash, Bench, UiButton, StashTab };
    static bool IsWorldObject(WorldTarget target) { return target == WorldTarget::Stash || target == WorldTarget::Bench; }
    WorldTarget worldClickTarget_ = WorldTarget::None;
    POINT worldClickClient_{};
    BenchNode worldClickNode_;
    struct StashTabClick { bool toggle = false; int index = -1; std::string name; };
    StashTabClick worldClickTab_;
    // A refused attempt waits before the next: ReadPage's hover, and the search and click of the stash object
    // in PendingStart and FindStash (kWorldClickRetryMs).
    TabletReforgeGuards::HoverThrottle hoverThrottle_, worldClickThrottle_;
    // The tooltip said "not Sanctified" once: a second look at tooltipConfirmAt_ must agree
    // (TooltipCheck.h TooltipJudge::Confirm).
    bool tooltipConfirmDue_ = false;
    Clock::time_point tooltipConfirmAt_{};

    bool debugRecording_ = false;
    std::ofstream debugLog_;
    Clock::time_point debugStarted_{};
    TabletReforgeGuards::DebugPace debugPace_;
    // The recording's own line (Diagnostics): status_ stays the cycle's, its stop reason included.
    Msg::Line debugStatus_;
    bool debugFailed_ = false;
    std::string lastTooltipScanSummary_ = "not run";
    std::string lastTooltipBaselineSummary_ = "not run";
    struct ClipboardFormatSnapshot { UINT format = 0; std::vector<unsigned char> bytes; };
    std::vector<ClipboardFormatSnapshot> clipboardBackup_;
    DWORD clipboardSequenceBeforeCopy_ = 0;
    DWORD clipboardSequenceAfterCopy_ = 0;   // of the game's copy once it was judged, else 0
    Clock::time_point clipboardDeadline_{};
    // Until when a busy restore or a busy read of the copied text is tried again.
    Clock::time_point clipboardRetryDeadline_{};
    // A snapshot kept after the check ended, waiting for the game's copy (ApplyClipboardSettle); when the
    // clipboard was first seen changed since the Ctrl+C; the hovered tablet's normalized base name at the
    // Ctrl+C (only a copied text naming it is ever restored over).
    bool clipboardSettlePending_ = false, clipboardChangeSeen_ = false;
    Clock::time_point clipboardChangeSeenAt_{};
    std::string clipboardSettleBase_;
    // Until when the snapshot waits for a late copy (kClipboardLateCopyMs after the Ctrl+C), and the game's
    // process at the Ctrl+C: kept so that the clipboard can be settled without an SDK call while the plugin
    // is disabled or destroyed.
    Clock::time_point clipboardLateDeadline_{};
    DWORD clipboardGamePid_ = 0;
    bool clipboardSnapshotValid_ = false;
    Msg::Line clipboardReadFailure_;
    Clock::time_point nextStashScan_{};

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
    // No POEFixer window and no other program lies under the mouse cursor: a button that goes down now lands
    // in the game.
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

    // The one way the plugin reads the bag (inventory 1): every reading goes through the memo, which tells a
    // kept copy from a measured one.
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
    // Whether another inventory that a targeted scan reads was scanned at or after the bag's scan `stamp`, so
    // that a bag reading first seen now may be a kept copy without its geometry (CycleGuards.h
    // BagReadingMemo, kForeignScanFirstId). Only small inventories are read, once per new bag stamp without a
    // grid; stamps only grow, so a bag stamp found overtaken stays so.
    bool NewerScanElsewhere(const PluginSDK::Context* c, uint64_t stamp) {
        if (stamp != 0 && stamp == overtakenBagStamp_) return true;
        std::vector<uint64_t> stamps;
        const auto add = [&](int id) {
            const auto reading = c->Inventory.ReadSnapshot(id);
            if (reading.Ready) stamps.push_back(reading.ScanStamp);
        };
        for (int id = TabletReforgeGuards::kForeignScanFirstId; id <= TabletReforgeGuards::kForeignScanLastId; ++id) add(id);
        add(TabletReforgeGuards::kRitualShopInventoryId);
        if (RelicCycle()) { add(kBenchInputInventoryId); add(kBenchOutputInventoryId); }
        if (stashInventoryId_ > 0) add(stashInventoryId_);
        const bool newer = TabletReforgeGuards::AnyScanAtOrAfter(stamps, stamp);
        if (newer) overtakenBagStamp_ = stamp;
        return newer;
    }
    // The game reuses a freed item's memory (TabletIdentity.h ItemReadCache): once per new bag reading, what
    // was read of an address it no longer lists is forgotten, so the next item there (a reforge result where
    // an input was) is read, never answered with the item before it.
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
    // The stamp that answers a scan request of `inventoryId`. A full scan has no inventory of its own: the
    // bag's stamp answers it (every full scan reads the bag while the open stash shows its panel).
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

    void ResetCursorProof() { cursorProofActive_ = false; cursorProven_ = false; }
    // Two readings of inventory 13 taken since the proof began; it begins at the first call after the
    // plugin's last input. Waiting for kCursorCheckTimeoutMs at most; Held as soon as a fresh reading shows
    // an item.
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
    // For a step about to accept its input as done or to send the next one: true once proven; false while it
    // waits (the status names it) or after it stopped the cycle.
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
    // The inventory panel as the latest bag reading's own scan saw it. Only Closed lets a click on the stash
    // or the bench object start: it could land on an open panel and pick an item up. The button itself waits
    // for fresh readings (PumpWorldClick).
    TabletReforgeGuards::BagPanel InventoryPanelState(const PluginSDK::Context* c) {
        ReadBag(c);
        return bagSight_.panel;
    }
    bool InventoryPanelSeenOpen(const PluginSDK::Context* c) {
        return InventoryPanelState(c) == TabletReforgeGuards::BagPanel::Open;
    }

    // Moved: the cursor left the hovered tablet before the Ctrl+C (none was sent).
    enum class ClipboardStart { Started, Retry, Refused, Moved };
    // OpenClipboard fails while another program holds the clipboard open, usually for microseconds: a few
    // tries in a row, no wait.
    static bool OpenClipboardRetrying() {
        for (int attempt = 0; attempt < 3; ++attempt)
            if (::OpenClipboard(nullptr)) return true;
        return false;
    }
    // Closes the clipboard when the scope ends, also when a copy throws: left open it would block every
    // program's copy and paste.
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
        // An earlier check's copy has not landed yet and the user's snapshot is still held: a new one would
        // hold that copy instead of the user's content.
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
            if (TabletReforgeGuards::ClassifyClipboardFormat(format, dibAvailable) == ClipboardFormatKind::Synthesized)
                continue;
            HANDLE handle = ::GetClipboardData(format);
            const SIZE_T size = handle ? ::GlobalSize(static_cast<HGLOBAL>(handle)) : 0;
            const ScopedGlobalLock lock(size ? handle : nullptr);
            const auto* data = static_cast<const unsigned char*>(lock.Data());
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
        // Another program wrote the clipboard after the snapshot, which is no longer the user's latest
        // content: take a new one.
        if (::GetClipboardSequenceNumber() != sequenceAtSnapshot) {
            clipboardBackup_.clear();
            clipboardReadFailure_ = Msg::TrF("clipboard_busy");
            return ClipboardStart::Retry;
        }
        clipboardSnapshotValid_ = true;
        clipboardSequenceBeforeCopy_ = sequenceAtSnapshot;
        clipboardChangeSeen_ = false; clipboardChangeSeenAt_ = {};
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
            // Nothing reached the game: the clipboard still holds the user's content.
            if (sent == 0) { DropClipboardSnapshot(); return ClipboardStart::Retry; }
            // Part of the Ctrl+C reached the game, which may still copy: the snapshot waits for that copy
            // like a stopped check's.
            SettleClipboardSnapshot();
            clipboardReadFailure_ = Msg::TrF("clipboard_late_copy");
            return ClipboardStart::Retry;
        }
        return ClipboardStart::Started;
    }
    // NoNewCopy: the clipboard still holds the content of the snapshot. Busy: another program holds it open,
    // or its owner is hung; try again. TooLarge: over kCopiedTextLimitBytes, not read. The sequence and the
    // writer are read while the clipboard is open, so both name exactly the content read.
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
        // As in the snapshot: a hung owner of delay-rendered text would stall this frame.
        const HWND owner = ::GetClipboardOwner();
        if (owner && ::IsHungAppWindow(owner)) return CopyRead::Busy;
        // Only CF_UNICODETEXT (Windows synthesizes it from a CF_TEXT copy), never an ANSI code page that
        // would lose non-Latin text.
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
    // TabletReforgeGuards::IsHoveredTabletCopy for a text read with its writer, against the base recorded at
    // the Ctrl+C.
    bool CopiedTextIsHoveredTablet(TabletReforgeGuards::ClipboardWriter writer, const std::string& utf8) const {
        const bool namesBase = !clipboardSettleBase_.empty() &&
            GameText::Normalize(utf8).find(clipboardSettleBase_) != std::string::npos;
        return TabletReforgeGuards::IsHoveredTabletCopy(writer, TabletReforgeGuards::LooksLikeGameItemText(utf8), namesBase);
    }
    // Puts the user's snapshot back while the clipboard still holds the content `expectedSequence` names.
    // Busy (another program holds the clipboard open, or no memory now) keeps the snapshot for a later try;
    // LeftAlone: a newer change is the user's.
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
        // Nothing has changed yet when the clipboard refuses to be emptied: the snapshot is kept for another
        // try.
        if (!::EmptyClipboard()) {
            clipboard.Close();
            freeAll();
            return ClipboardRestore::Busy;
        }
        // One refused format does not stop the others: as much of the user's content as Windows takes goes
        // back, and Failed names the loss.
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
    // Against the game's process at the Ctrl+C.
    TabletReforgeGuards::ClipboardWriter CurrentClipboardWriter() const {
        DWORD ownerPid = 0;
        if (const HWND owner = ::GetClipboardOwner()) ::GetWindowThreadProcessId(owner, &ownerPid);
        return TabletReforgeGuards::ClassifyClipboardWriter(ownerPid, clipboardGamePid_);
    }
    // Restoring over the hovered tablet's copy `copiedSequence` (already judged) found the clipboard busy:
    // Tick tries again until kClipboardRestoreRetryMs passed, only while the clipboard still holds exactly
    // that copy.
    void ScheduleClipboardRestore(DWORD copiedSequence) {
        clipboardSequenceAfterCopy_ = copiedSequence;
        clipboardRetryDeadline_ = Clock::now() + std::chrono::milliseconds(TabletReforgeGuards::kClipboardRestoreRetryMs);
        clipboardSettlePending_ = true;
    }
    // The check ended early with the user's snapshot still held: DecideClipboardSettle says what becomes of
    // it. A busy clipboard is tried again until the retry deadline, which counts again from a late copy.
    void SettleClipboardSnapshot() {
        clipboardSettlePending_ = false;
        if (!clipboardSnapshotValid_) return;
        const auto now = Clock::now();
        clipboardRetryDeadline_ = (std::max)(clipboardDeadline_, now) +
            std::chrono::milliseconds(TabletReforgeGuards::kClipboardRestoreRetryMs);
        ApplyClipboardSettle();
    }
    // One decision on the held snapshot; a Wait or a busy clipboard leaves it held, and Tick asks again each
    // frame.
    void ApplyClipboardSettle() {
        using TabletReforgeGuards::ClipboardSettle;
        using TabletReforgeGuards::ClipboardWriter;
        clipboardSettlePending_ = false;
        if (!clipboardSnapshotValid_) return;
        const auto now = Clock::now();
        DWORD sequenceNow = ::GetClipboardSequenceNumber();
        // A late copy gets its own busy retries, counted from when it is first seen, not from the stop.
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
        // Recorded only once the game's copy was read and judged the hovered tablet's.
        const bool recorded = clipboardSequenceAfterCopy_ != 0 && clipboardSequenceAfterCopy_ != clipboardSequenceBeforeCopy_;
        // The text, its sequence and its writer are read together under the open clipboard, so they decide.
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
    // The plugin is disabled or unloaded and no Tick follows: a copy still to come is waited for here,
    // kClipboardLeaveSettleMs at most, then the snapshot is let go. Never throws: a failure leaves the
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
        reading.relic = ReadRelic(mods);
        reading.signature = ModsSignature(mods);
        return reading;
    }
    bool RelicCycle() const { return cycleKind_ == CycleKind::BagRelics; }
    // The items this cycle reforges, whose mods it therefore reads.
    bool ReadsMods(const std::string& path, const std::string& base) const {
        return RelicCycle() ? LooksLikeRelic(path) : LooksLikeTablet(path, base);
    }
    // The item as the cycle compares it. A tablet's (in a relic run: a relic's) rarity, level, identification, corruption, Sanctified
    // marker and mods come from its mods read (some POEFixer hosts leave the snapshot's fields unset), once
    // per item and inventory (`where`: kBagInventoryId or a stash page's id). fresh: read again now (the item
    // the next click acts on, a reforge result). Any other item keeps the snapshot's fields.
    ReforgeItem Identity(const PluginSDK::Context* c, int where, const PluginSDK::InventoryItem& i,
                         ParsedTablet* parsed = nullptr, bool* modsReady = nullptr, bool fresh = false,
                         RelicReading* relic = nullptr) {
        if (modsReady) *modsReady = false;
        ReforgeItem result{i.Address, i.Path, i.BaseTypeName, i.Rarity, i.ItemLevel, i.SlotX, i.SlotY,
            i.IsIdentified, i.IsCorrupted};
        result.stack = i.StackCount;
        result.sanctified = ContainsSanctifiedText(i.Path) || ContainsSanctifiedText(i.BaseTypeName);
        if (!c || !i.Address) return result;
        if (!ReadsMods(i.Path, i.BaseTypeName)) {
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
            if (relic) *relic = mods->relic;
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
            auto previousRelics = std::move(relicCache_);
            if (identityCacheArea_ != area) {
                previous.clear(); previousParsed.clear(); previousRelics.clear(); modsCache_.Clear(); bagDeparted_.clear();
            }
            identityCache_.clear();
            parsedCache_.clear();
            relicCache_.clear();
            identityReadMisses_ = identityCarried_ = 0;
            for (const auto& item : inv.Items) {
                if (item.Address) {
                    ParsedTablet parsed;
                    RelicReading relic;
                    bool modsReady = false;
                    auto identity = Identity(c, kBagInventoryId, item, &parsed, &modsReady, false, &relic);
                    if (!modsReady && ReadsMods(item.Path, item.BaseTypeName)) {
                        ++identityReadMisses_;
                        const auto known = previous.find(item.Address);
                        // Carry only an item of the immediately preceding scan of this area with the same
                        // path, base and stack, never one whose address some bag reading since showed empty
                        // (bagDeparted_): the game reuses a freed item's memory.
                        if (known != previous.end() && !bagDeparted_.contains(item.Address) &&
                            known->second.path == identity.path &&
                            known->second.baseType == identity.baseType && known->second.stack == identity.stack) {
                            identity = known->second;
                            identity.x = item.SlotX; identity.y = item.SlotY;
                            const auto knownParsed = previousParsed.find(item.Address);
                            if (knownParsed != previousParsed.end()) parsed = knownParsed->second;
                            const auto knownRelic = previousRelics.find(item.Address);
                            if (knownRelic != previousRelics.end()) relic = knownRelic->second;
                            ++identityCarried_;
                        }
                    }
                    identityCache_.emplace(item.Address, std::move(identity));
                    parsedCache_.emplace(item.Address, std::move(parsed));
                    if (RelicCycle()) relicCache_.emplace(item.Address, std::move(relic));
                }
            }
            identityCacheArea_ = area;
            identityCacheStamp_ = stamp;
            bagDeparted_.clear();
        }
        return identityCache_;
    }
    // IsReforgeInput with the cycle's own inputs: the tablets it withdrew after their Sanctified check and
    // its results (stashSessionAddresses_).
    bool ReforgeCandidate(const ReforgeItem& item, uint8_t rarityMask,
                          const std::vector<TabletHelperConfig::TypeConfig>& typeRules) const {
        const auto parsed = parsedCache_.find(item.address);
        return IsReforgeInput(stashSessionAddresses_.contains(item.address), item, parsed == parsedCache_.end() ? nullptr : &parsed->second,
                              rarityMask, typeRules, exclusions_);
    }
    // config/tablet-scan.txt: the bag's tablets as the cycle judged them, during a debug recording only.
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

        RECT windowRect{}, gameClient{};
        POINT gameOrigin{};
        const bool layered = (::GetWindowLongPtrW(hostWindow, GWL_EXSTYLE) & WS_EX_LAYERED) != 0;
        const bool rectsValid = ::GetWindowRect(hostWindow, &windowRect) &&
            ::GetClientRect(gameWindow, &gameClient) && ::ClientToScreen(gameWindow, &gameOrigin);
        const TabletReforgeGuards::ScreenRect window{windowRect.left, windowRect.top, windowRect.right, windowRect.bottom};
        const TabletReforgeGuards::ScreenRect game{gameOrigin.x, gameOrigin.y,
            gameOrigin.x + gameClient.right, gameOrigin.y + gameClient.bottom};
        if (!TabletReforgeGuards::MayMinimizeHostWindow(layered, rectsValid, window, game)) {
            // The open POEFixer menu is the user's to close; with it closed only the focus goes back to the
            // game.
            if (c->Game.IsMenuVisible()) return FocusHandoff::CloseMenu;
            ::AllowSetForegroundWindow(gamePid);
            ::SetForegroundWindow(gameWindow);
            return ::GetForegroundWindow() == gameWindow ? FocusHandoff::Focused : FocusHandoff::ClickGame;
        }

        // The separate menu window: minimized (the plugin stays loaded) and the focus handed to the game.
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
    // A depth-first walk of the visible UI from `root` into `nodes` (parents by index), at most `budget`
    // elements and 24 levels. complete goes false when the walk did not read the whole visible tree: the
    // budget ran out with elements left, or a visible element lay deeper. The rectangles are read after the
    // tree in one call, so the host reads each ancestor once, not once per node below it.
    void ReadUi(const PluginSDK::Context* c, uintptr_t root, int& budget, std::vector<BenchNode>& nodes,
                bool* complete = nullptr) {
        CollectUi(c, root, -1, 0, budget, nodes, complete);
        std::vector<uintptr_t> addresses;
        addresses.reserve(nodes.size());
        for (const auto& node : nodes) addresses.push_back(node.address);
        const auto rects = c->Ui.ComputeScreenRects(addresses);
        for (size_t i = 0; i < nodes.size(); ++i) {
            const auto& rect = rects[i];
            auto& node = nodes[i];
            node.x = rect.x; node.y = rect.y; node.w = rect.w; node.h = rect.h;
            if (!rect.ok || !std::isfinite(rect.x) || !std::isfinite(rect.y) || !std::isfinite(rect.w) || !std::isfinite(rect.h))
                node.w = node.h = 0;
        }
    }
    // ReadUi's tree: addresses, parents, names and texts.
    void CollectUi(const PluginSDK::Context* c, uintptr_t address, int parent,
                   int depth, int& budget, std::vector<BenchNode>& nodes, bool* complete) {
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
        const int index = static_cast<int>(nodes.size());
        nodes.push_back(std::move(node));
        for (uintptr_t child : c->Ui.GetChildren(address)) {
            if (budget <= 0) {
                if (complete) *complete = false;
                break;
            }
            CollectUi(c, child, index, depth + 1, budget, nodes, complete);
        }
    }
    void RecordDebugSample(const PluginSDK::Context* c) {
        if (!debugRecording_) return;
        const auto now = Clock::now();
        if (!debugPace_.SampleDue(Busy(), now)) return;
        try {
            WriteDebugSample(c, now);
        } catch (...) {
            debugLog_ << "sample_error=exception\n";
        }
        debugLog_.flush();
        if (!debugLog_)
            EndDebugCapture("", Msg::TrF("status_debug_write_failed"), true);
        else if (debugLog_.tellp() >= std::streamoff{TabletReforgeGuards::kDebugFileLimitBytes})
            EndDebugCapture("Capture stopped at the size limit.", Msg::TrF("status_debug_size_limit",
                { { "mb", std::to_string(TabletReforgeGuards::kDebugFileLimitMb) } }));
    }
    void WriteDebugSample(const PluginSDK::Context* c, Clock::time_point now) {
        POINT screen{};
        const bool cursorValid = ::GetCursorPos(&screen) != FALSE;
        POINT client = screen;
        const HWND gameWindow = c->Game.GetGameWindow();
        const bool clientValid = cursorValid && gameWindow && ::ScreenToClient(gameWindow, &client);
        const HWND foreground = ::GetForegroundWindow();
        DWORD foregroundPid = 0;
        if (foreground) ::GetWindowThreadProcessId(foreground, &foregroundPid);
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - debugStarted_).count();
        const auto englishText = [this](const char* key) { return Msg::EnglishText(TextKey(key)); };
        debugLog_ << "\n--- sample +" << elapsed << " ms ---\n"
            << "status=[" << Msg::Render(status_, englishText) << "] phase=" << static_cast<int>(phase_)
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
        if (!c->Game.IsInGame()) { debugLog_ << "not in game\n"; return; }
        const auto player = c->Inventory.ReadSnapshot(1);
        debugLog_ << "player_inventory_snapshot supported=" << player.Supported
            << " ready=" << player.Ready << " id=" << player.Value.InventoryId
            << " grid=" << player.Value.Grid.Valid << ":" << player.Value.Grid.GridScreenX
            << "," << player.Value.Grid.GridScreenY << "," << player.Value.Grid.CellSize
            << " size=" << player.Value.TotalBoxesX << "x" << player.Value.TotalBoxesY
            << " items=" << player.Value.Items.size()
            << " has_free_cell=" << (player.Ready && FirstFreeInventoryCell(player.Value).has_value()) << "\n";
        if (RelicCycle()) WriteRelicSample(c);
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
        // The host's whole view of the tab list, the tab the setting picks, and what the cycle's own walk
        // found.
        const auto* chosenTab = tabs.IsOpen() ? SelectedTabletTab(tabs) : nullptr;
        debugLog_ << "stash_tabs supported=" << tabs.Supported << " status=" << tabs.Status
            << " listed=" << tabs.Tabs.size() << " chosen_index=" << (chosenTab ? chosenTab->Index : -1)
            << " tab_clicks=" << tabSelection_.ClicksUsed() << " pane_confirmed=" << tabSelection_.Confirmed()
            << " click_owed=" << tabSelection_.ClickOwed()
            << " subtab_clicks=" << subtabClicks_.Used()
            << " last_walk=" << TabletWalkName(lastTabletWalk_)
            << " toggle_on_screen=" << tabs.Toggle.OnScreen << " toggle_rect=" << tabs.Toggle.X << ","
            << tabs.Toggle.Y << " " << tabs.Toggle.W << "x" << tabs.Toggle.H << "\n";
        // The cycle's own last walk (a budget of 8000 nodes), not the sample's short one below.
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
        ReadUi(c, c->Ui.GetGameUiRoot(), budget, nodes);
        size_t written = 0;
        for (const auto& node : nodes) {
            if (written >= 60) break;
            const bool overlapsCursor = clientValid && client.x >= node.x && client.y >= node.y &&
                client.x < node.x + node.w && client.y < node.y + node.h;
            const bool nearby = clientValid && node.w > 0 && node.h > 0 &&
                std::abs(node.CenterX() - client.x) <= 420 && std::abs(node.CenterY() - client.y) <= 300;
            const auto normalized = GameText::Normalize(node.text + " " + node.name);
            const bool relevant = overlapsCursor || nearby ||
                normalized.find("tablet") != std::string::npos ||
                GameText::MentionsTabletNormalized(normalized) ||
                GameText::HasSanctifiedMarkerNormalized(normalized) ||
                normalized.find("tooltip") != std::string::npos;
            if (!relevant || (node.text.empty() && node.name.empty())) continue;
            auto clean = [](std::string value) {
                std::replace(value.begin(), value.end(), '\r', ' ');
                std::replace(value.begin(), value.end(), '\n', ' ');
                return value;
            };
            debugLog_ << "ui [" << clean(node.name) << "] text=[" << clean(node.text)
                << "] rect=" << node.x << "," << node.y
                << " " << node.w << "x" << node.h << " cursor_overlap=" << overlapsCursor << "\n";
            ++written;
        }
        debugLog_ << "ui_nodes=" << nodes.size() << " remaining_budget=" << budget
            << " relevant_nodes_written=" << written << "\n";
    }
    void EndDebugCapture(const char* lastLine, Msg::Line status, bool failed = false) {
        if (debugLog_.is_open()) {
            debugLog_ << "\n" << lastLine << "\n";
            debugLog_.close();
        }
        if (debugRecording_) { debugStatus_ = std::move(status); debugFailed_ = failed; }
        debugRecording_ = false;
    }

    bool AttachBench(const PluginSDK::Context* c, const std::filesystem::path& directory, bool writeDiagnostic = true) {
        window_ = c->Game.GetGameWindow();
        RECT client{};
        if (!::GetClientRect(window_, &client)) return false;
        width_ = client.right; height_ = client.bottom;
        std::vector<BenchNode> nodes;
        int budget = 4000;
        ReadUi(c, c->Ui.GetGameUiRoot(), budget, nodes);
        // A truncated scan cannot establish that the targets are unambiguous.
        targets_ = budget > 0 ? DiscoverBench(nodes, static_cast<float>(width_), static_cast<float>(height_)) : std::nullopt;
        benchWindowShown_ = !targets_ && BenchWindowShown(nodes);
        if (targets_) return true;
        if (!writeDiagnostic) return false;
        // For support: control names (locale-independent ids) and only the texts that are the bench's own.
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
            // The placed prop's path is MiscellaneousObjects/Hideout/ReforgingBench, the placeable item's
            // Items/Hideout/HideoutReforgingBench.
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

        // Fallback when the host's entity snapshot lacks the prop: its name label over the world, in the UI
        // tree.
        std::vector<BenchNode> nodes;
        int budget = 2000;
        ReadUi(c, c->Ui.GetGameUiRoot(), budget, nodes);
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
    // Asked for while the cycle looks for the stash (EnumerateStashObjects); ReleaseScanFlags clears it.
    void RequestStashObjectScan(const PluginSDK::Context* c) {
        scanFlags_.Set([c](uint32_t flags) { c->Overlay.SetEntityScanFlags(flags); },
            PluginSDK::EntityScan::StashObjects);
    }
    void ReleaseScanFlags() {
        const auto* c = ctx_;
        if (c) scanFlags_.Release([c](uint32_t flags) { c->Overlay.SetEntityScanFlags(flags); });
    }
    // The player moved since the last look (WaitStashOpen, WaitBenchOpen): the last click's walk still goes
    // on, so no other click is sent. One more would only aim the walk again, and its hover could meet the
    // panel the walk opens.
    bool PlayerWalkedSinceLastLook(const PluginSDK::Context* c) {
        const auto player = c->Entities.GetPlayer();
        const bool walked = player.IsValid && lastLookValid_ &&
            TabletReforgeGuards::Walked(lastLookX_, lastLookY_, player.WorldX, player.WorldY);
        lastLookValid_ = player.IsValid;
        if (player.IsValid) { lastLookX_ = player.WorldX; lastLookY_ = player.WorldY; }
        return walked;
    }
    // The first click on the stash or the bench: its budget starts with it.
    void FirstWorldObjectClick(const PluginSDK::Context* c, TabletReforgeGuards::AttemptBudget& budget) {
        budget.Reset();
        budget.Count();
        lastLookValid_ = false;
        PlayerWalkedSinceLastLook(c);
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
    // Whether the Reforging Bench is open, from this walk alone. Unknown when the walk was cut short, and
    // until kBenchClosedReadings walks in a row found none: a walk taken while the bench republishes its
    // controls can miss it once.
    enum class BenchSight { Open, Closed, Unknown };
    static constexpr int kBenchClosedReadings = 2;
    BenchSight SeeBench(const PluginSDK::Context* c) {
        window_ = c->Game.GetGameWindow();
        RECT client{};
        if (!window_ || !::GetClientRect(window_, &client)) return BenchSight::Unknown;
        width_ = client.right; height_ = client.bottom;
        std::vector<BenchNode> nodes;
        int budget = 4000;
        ReadUi(c, c->Ui.GetGameUiRoot(), budget, nodes);
        if (budget <= 0) { benchClosedReadings_ = 0; return BenchSight::Unknown; }
        targets_ = DiscoverBench(nodes, static_cast<float>(width_), static_cast<float>(height_));
        if (targets_) { benchClosedReadings_ = 0; return BenchSight::Open; }
        return ++benchClosedReadings_ >= kBenchClosedReadings ? BenchSight::Closed : BenchSight::Unknown;
    }
    // The stash tab the cycle works in (GameText::SelectTabletStashTab: the "tablet stash tab name" setting,
    // else a tab named like Tablets, else like Fragments, in any client language); nullptr when none. The
    // name alone never allows an item click: every stash click needs the localized Tablets subtab under the
    // tab (AttachTabletStash, Ready).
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
    // SelectedTabletTab gave none; every case waits with a line, which the step's watchdog bounds: the
    // setting names a tab the stash does not list; a tab was already rejected and the host's list on this
    // frame lacks the next candidate (with none left the cycle stops at the rejection); or no tab is named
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
    // A walked Tablets pane as TabletTabSelection compares it. Not by the outer pages_container (`panel`):
    // that is one element for every stash tab, so any Fragment tab's pane would pass for the confirmed one.
    static TabletReforgeGuards::TabletPaneId PaneIdOf(const TabletStashTargets& targets) {
        return {targets.pageArea, targets.subtabRow};
    }
    bool TabletTabNotRefused(const PluginSDK::StashTabList& tabs) const {
        const auto* tab = tabs.IsOpen() ? SelectedTabletTab(tabs) : nullptr;
        return tab && TabletReforgeGuards::TabletTabNotRefused(tab->IsActive);
    }
    bool TabletStashPanelOpen(const PluginSDK::Context* c) const {
        return c->Game.EnumerateStashTabs(PluginSDK::StashDomain::Own).IsOpen();
    }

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
    // The target checks right before the button (CycleGuards.h DecideWorldPress). Stash or bench object: the
    // inventory panel not seen open, no game panel over the world, and the object still where the cursor was
    // moved. A UI button: still the live, visible control. A stash tab button or the list toggle:
    // StashTabStill.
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
        if (!IsWorldObject(worldClickTarget_)) return WorldTargetCheck::Retry;
        // The inventory or a game panel opened over the world during the hover: the click could land on it.
        // The step looks again and its status names the panels.
        if (InventoryPanelSeenOpen(c) || GamePanelOpen(c)) return WorldTargetCheck::Retry;
        const auto target = WorldTargetNow(c);
        return TabletReforgeGuards::WorldTargetStill(target.has_value(), target ? target->x : 0, target ? target->y : 0,
                                                     worldClickClient_.x, worldClickClient_.y)
            ? WorldTargetCheck::Ready : WorldTargetCheck::Retry;
    }
    // What the player does right before the button (DecideWorldPress): only cheap reads, no game interface
    // search.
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
            // A plain left click on the floor drops an item held on the mouse cursor.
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
            // Readings of the bag taken since the move must prove the inventory panel closed
            // (PanelClosedCheck).
            using TabletReforgeGuards::PanelVerdict;
            RequestScan(c, 1);
            ReadBag(c);
            switch (worldPanelCheck_.Observe(bagSight_, now >= worldCursorDeadline_)) {
                case PanelVerdict::Open:
                    // The stash or the bench an earlier click opened shows the inventory too, or the player
                    // opened it: the click is dropped (nothing went down) and the step looks at once.
                    ReleaseWorldClick(); stashActionAt_ = {}; return true;
                case PanelVerdict::TimedOut: Stop(Msg::TrF("stop_inventory_unknown")); return true;
                case PanelVerdict::Closed: worldPanelVerified_ = true; break;
                case PanelVerdict::Waiting: break;
            }
        }
        if (now < worldClickDue_) return true;
        if (worldClickPhase_ == WorldClickPhase::Hover) {
            // The cursor and the panel readings are due (bounded above).
            if (!worldCursorVerified_ || !worldPanelVerified_) return true;
            // A Retry drops the click (nothing went down) and its step clicks again from a fresh move.
            using TabletReforgeGuards::WorldPress;
            switch (TabletReforgeGuards::DecideWorldPress([&] { return CheckWorldTarget(c); },
                                                          [&] { return ReadWorldPressNow(c); })) {
                case WorldPress::Press: break;
                case WorldPress::Retry:
                    // Nothing went down: the delivered click is still owed.
                    if (worldClickTarget_ == WorldTarget::StashTab) tabSelection_.ClickEnded(now, false);
                    ReleaseWorldClick(); return true;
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
        // A click on the list toggle only opens the list: the tab's own click is still owed.
        if (worldClickTarget_ == WorldTarget::StashTab) tabSelection_.ClickEnded(now, !worldClickTab_.toggle);
        RequestScan(c, 1);
        return true;
    }
    // A plain left click at a client point: moves the cursor there; PumpWorldClick proves the target and
    // presses. The stash and the bench object are refused while the inventory panel is not known closed.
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
        // The passive tree, the game menu or the character panel would take the click.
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
    // A plain left click on a walked control (the Tablets subtab).
    bool ClickUiButton(const PluginSDK::Context* c, const BenchNode& button) {
        if (!button.address || !(button.w > 0) || !(button.h > 0)) return false;
        worldClickNode_ = button;
        return ClickWorldPoint(c, POINT{static_cast<LONG>(std::lround(button.CenterX())),
                                        static_cast<LONG>(std::lround(button.CenterY()))}, WorldTarget::UiButton);
    }
    // A game panel that would take a plain left click on the world (CycleGuards.h kGameMenuControl). It
    // searches the game UI, so ClickWorldPoint asks only after its cheap refusals. A panel found open is
    // checked again alone (openPanelElement_) until it closes, so a panel left open costs no further
    // searches.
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
    // The status after ClickWorldPoint refused a click on the stash or the bench: it names the panel in the
    // way, else `otherwise`.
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
    // Closes the stash or the bench. The stop key ignores this Esc (SendEscape).
    bool PressEscape(const PluginSDK::Context* c) {
        if (!Foreground(c) || c->Game.IsHostAutomationActive() ||
            (::GetAsyncKeyState(VK_ESCAPE) & 0x8000) ||
            TabletReforgeGuards::AnyKeyOrButtonHeld(ReadHeldInput())) return false;
        return SendEscape();
    }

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
        ReadUi(c, c->Ui.GetGameUiRoot(), budget, nodes);
        const float uiScale = UiScaleForHeight(static_cast<float>(height_));
        lastStashWalk_ = {nodes.size(), budget, walkDepthCut_, uiScale};
        // The host cannot tell the shown tab: the subtab is picked strictly (TabletStashDiscovery.h
        // StrictSubtabPick), and once a pane is confirmed this visit only that pane, or a subtab button of
        // its row, counts.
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
        // Another subtab of the Fragment tab is shown (its Tablets pane is hidden, so not walked): the
        // Tablets subtab button for SelectTabletsSubtab. A walk that shows the pane but found no targets (a
        // control not drawn yet) gives none: that subtab is already shown.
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
        // Once per cycle start here; Stop writes the last failing walk again.
        if (!writeDiagnostic ||
            !TabletReforgeGuards::ShouldWriteDiscoveryDump(debugRecording_, stashDiscoveryWritten_)) return false;
        stashDiscoveryWritten_ = true;
        WriteStashDiscoveryDump(directory, nodes, budget, "failed", lastStashWalk_, lastTabletWalk_);
        return false;
    }
    // A walk without Tablet stash targets, kept while a recording runs with its own figures and verdict:
    // lastTabletWalk_ is set before this is called.
    void KeepFailedStashWalk(const std::vector<BenchNode>& nodes, int budget) {
        if (!debugRecording_) return;
        failedStashWalk_ = nodes;
        failedStashWalkBudget_ = budget;
        failedStashWalkStats_ = lastStashWalk_;
        failedStashWalkVerdict_ = lastTabletWalk_;
    }
    // config/tablet-stash-discovery.txt: every walked node, with what the walk found and how it was cut.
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
    bool StashWalkDue(Clock::time_point now) const {
        return TabletReforgeGuards::WalkDue(stashWalkAt_ != Clock::time_point{}, MsBetween(stashWalkAt_, now));
    }
    // AttachTabletStash when a walk is due; else whether the cached page is there.
    bool AttachTabletStashThrottled(const PluginSDK::Context* c, const std::filesystem::path& directory,
                                    Clock::time_point now, bool writeDiagnostic = false) {
        if (!StashWalkDue(now)) return stashTargets_.has_value();
        return AttachTabletStash(c, directory, writeDiagnostic);
    }
    // Clicks the Tablets subtab button the last walk found, never sooner than kSubtabClickSettleMs after the
    // last click and kMaxClickAttempts times in a row at most (then the cycle stops). True when the step is
    // handled (a click started, settling or refused, or a stop); false: no such button, the caller waits with
    // its own status.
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
    // A walk found the Tablets pane hidden but its subtab button: a step that selects or reads the page
    // starts again from the category, because the page shown once the subtab is back is not known. The return
    // steps go on: a Ctrl-click from the bag lands in the Fragment tab whatever subtab it shows.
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
    // The cached Tablet stash page no longer names the live controls a click needs: the UI is walked again
    // before any stash click.
    void RewalkStashControls(Clock::time_point now) {
        stashTargets_.reset();
        stashPageRefreshAt_ = {};
        stashActionAt_ = now;
        status_ = Msg::TrF("status_wait_page_controls");
    }
    // The cached page's grid and Tablets subtab are still the same elements, visible, at the same place.
    bool StashCacheLive(const PluginSDK::Context* c) const {
        if (!stashTargets_) return false;
        const uintptr_t root = c->Ui.GetGameUiRoot();
        return LiveNode(c, stashTargets_->grid, root) && LiveNode(c, stashTargets_->tabletTab, root);
    }

    // The header of an element's text (a std::wstring), to tell an empty text from one the host does not read
    // (TooltipCheck.h UiTextUnread). UiTextOffset: where the text lies in the element, the same for every
    // element; 0: unknown, so no header can be read.
    struct UiTextHeader { uint64_t buffer[2]; int64_t length; int64_t capacity; };
    static uintptr_t UiTextOffset(const PluginSDK::Context* c, uintptr_t element) {
        const auto read = c->Ui.Read(element);
        if (!read.Valid || read.StringIdAddress <= element || read.StringIdAddress - element > 0x4000) return 0;
        return read.StringIdAddress - element;
    }
    // The UI walks the tooltip judge reads (TooltipCheck.h): each root's visible nodes with their texts
    // normalized. A node reached from an earlier root is read once: its text stays empty here, and the judge
    // counts it at its first place. During a debug recording, the nodes near the cursor or naming the base,
    // the marker or a tooltip go to `trace`.
    std::vector<TooltipWalk> WalkTooltipRoots(const PluginSDK::Context* c, const std::vector<uintptr_t>& roots,
                                              const std::string& expectedBase, POINT cursor,
                                              std::vector<std::string>& trace, std::string& summary) {
        std::vector<TooltipWalk> walks;
        std::unordered_set<uintptr_t> read, walkedRoots;
        for (const auto root : roots) {
            TooltipWalk walk;
            if (!root || !walkedRoots.insert(root).second) { walks.push_back(std::move(walk)); continue; }
            int budget = 8000;
            ReadUi(c, root, budget, walk.nodes, &walk.complete);
            const uintptr_t textOffset = walk.nodes.empty() ? 0 : UiTextOffset(c, root);
            walk.texts.reserve(walk.nodes.size());
            for (const auto& node : walk.nodes) {
                if (!read.insert(node.address).second) { walk.texts.emplace_back(); continue; }
                if (node.text.empty()) {
                    UiTextHeader header{};
                    const bool headerRead = textOffset != 0 &&
                        c->Memory.Read(node.address + textOffset, &header, sizeof(header));
                    NoteNodeText(walk, true, headerRead, header.length);
                }
                walk.texts.push_back(GameText::Normalize(node.text) + " " +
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
                if (!(overlapsCursor || nearby || keyword) || (node.text.empty() && node.name.empty()))
                    continue;
                auto clean = [](std::string value) {
                    std::replace(value.begin(), value.end(), '\r', ' ');
                    std::replace(value.begin(), value.end(), '\n', ' ');
                    return value;
                };
                trace.push_back("ui [" + clean(node.name) + "] text=[" + clean(node.text) +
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
    // The window the tooltip judge keeps apart is known.
    bool TooltipSceneKnown() const { return RelicCycle() ? targets_.has_value() : stashTargets_.has_value(); }
    // What the tooltip judge keeps apart from the tooltip: the Tablet stash's page area, grid and controls; in a
    // relic run the bench's window (by its element alone: a relic's tooltip may lie over it).
    TooltipScene TooltipSceneNow(const PluginSDK::Context* c) const {
        TooltipScene scene;
        scene.gameUiRoot = c->Ui.GetGameUiRoot();
        if (RelicCycle()) {
            if (targets_) scene.stashGrid.address = targets_->panel.address;
            return scene;
        }
        if (!stashTargets_) return scene;
        scene.stashPanel = stashTargets_->panel;
        scene.stashGrid = stashTargets_->grid;
        if (stashTargets_->tabletTab.address) scene.stashControls.push_back(stashTargets_->tabletTab.address);
        for (const auto& node : stashTargets_->categories) if (node.address) scene.stashControls.push_back(node.address);
        for (const auto& node : stashTargets_->pages) if (node.address) scene.stashControls.push_back(node.address);
        return scene;
    }
    // Right BEFORE the cursor is moved onto a stash tablet: a text naming its base already on screen can
    // never stand for its tooltip.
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
    // Whether the hovered stash tablet is Sanctified by its tooltip (TooltipCheck.h TooltipJudge). sanctified
    // nullopt: the look cannot prove that it read this tablet's own tooltip, and the caller copies the item
    // text instead. confirmDue: it says "not Sanctified", which counts only when a second look (confirm =
    // true, kConfirmLookMs later) agrees.
    struct TooltipLook { std::optional<bool> sanctified; bool confirmDue = false; };
    TooltipLook ReadHoveredTabletSanctified(const PluginSDK::Context* c, const ReforgeItem& item, bool confirm) {
        const auto expectedBase = GameText::Normalize(item.baseType);
        POINT cursor{};
        RECT client{};
        if (expectedBase.empty() || !window_ || !TooltipSceneKnown() || !::GetCursorPos(&cursor) ||
            !::ScreenToClient(window_, &cursor) || !::GetClientRect(window_, &client)) {
            lastTooltipScanSummary_ = expectedBase.empty() ? "invalid_item_base" :
                (!TooltipSceneKnown() ? "window_unknown" : "cursor_unavailable");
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
    // The Sanctified check of the item under the cursor (stashPendingItem_), one step per call: its tooltip, else
    // its copied text. Pending: a later tick goes on (the status says what it waits for). Copying: the Ctrl+C was
    // sent, ReadCopiedItem decides. Moved: the cursor left the item. Stopped: the cycle ended with its reason.
    // `since`: when the item was hovered.
    enum class HoverVerdict { Pending, Copying, Moved, Stopped, NotSanctified, Sanctified };
    HoverVerdict LookAtHoveredItem(const PluginSDK::Context* c, Clock::time_point now, Clock::time_point since) {
        std::optional<bool> sanctified;
        if (tooltipConfirmDue_) {
            // "Not Sanctified" from the first look counts only when a second one agrees.
            if (now < tooltipConfirmAt_) return HoverVerdict::Pending;
            tooltipConfirmDue_ = false;
            sanctified = ReadHoveredTabletSanctified(c, *stashPendingItem_, true).sanctified;
            tooltipAbsent_ = !sanctified.has_value();
        } else if (!tooltipAbsent_) {
            // Once its tooltip was not found, the copied text decides: the UI is not walked again.
            const auto look = ReadHoveredTabletSanctified(c, *stashPendingItem_, false);
            if (look.confirmDue) {
                tooltipConfirmDue_ = true;
                tooltipConfirmAt_ = now + std::chrono::milliseconds(kConfirmLookMs);
                return HoverVerdict::Pending;
            }
            sanctified = look.sanctified;
            tooltipAbsent_ = !sanctified.has_value();
        }
        if (sanctified) return *sanctified ? HoverVerdict::Sanctified : HoverVerdict::NotSanctified;
        switch (BeginClipboardTabletRead(c)) {
            case ClipboardStart::Moved:
                return HoverVerdict::Moved;
            case ClipboardStart::Refused:
                // The clipboard holds something that cannot be put back safely: no Ctrl+C is sent.
                Stop(Msg::TrF("stop_inspection", { { "reason", clipboardReadFailure_ } }));
                return HoverVerdict::Stopped;
            case ClipboardStart::Retry:
                RequestScan(c, 1);
                if (stashInventoryId_ > 0) RequestScan(c, stashInventoryId_);
                if (now - since < std::chrono::seconds(3)) {
                    status_ = Msg::TrF("status_wait_inspect", { { "reason", clipboardReadFailure_ } });
                    return HoverVerdict::Pending;
                }
                Stop(Msg::TrF("stop_inspection", { { "reason", clipboardReadFailure_ } }));
                return HoverVerdict::Stopped;
            case ClipboardStart::Started:
                break;
        }
        status_ = Msg::TrF("status_checking_text");
        return HoverVerdict::Copying;
    }
    // After the Ctrl+C: whether the game's copy of the hovered item (stashPendingItem_) says Sanctified. The
    // user's clipboard is put back. Never Copying.
    HoverVerdict ReadCopiedItem(Clock::time_point now) {
        // A stop before the text is judged settles by what the clipboard holds (SettleClipboardSnapshot), so its
        // sequence is never recorded here: it may be another program's write.
        if (::GetClipboardSequenceNumber() == clipboardSequenceBeforeCopy_) {
            if (now < clipboardDeadline_) { status_ = Msg::TrF("status_wait_copy"); return HoverVerdict::Pending; }
            Stop(Msg::TrF("stop_no_copy")); return HoverVerdict::Stopped;
        }
        std::wstring copiedText;
        DWORD copiedSequence = 0;
        auto writer = TabletReforgeGuards::ClipboardWriter::Unknown;
        const auto read = ReadCopiedTabletText(copiedText, copiedSequence, writer);
        if (read == CopyRead::TooLarge) {
            // Never the game's copy of the item: the text stays and the snapshot is let go.
            DropClipboardSnapshot();
            Stop(Msg::TrF("stop_copy_foreign")); return HoverVerdict::Stopped;
        }
        if (read != CopyRead::Text) {
            if (now < clipboardDeadline_) { status_ = Msg::TrF("status_reading_copy"); return HoverVerdict::Pending; }
            Stop(Msg::TrF("stop_read_copy")); return HoverVerdict::Stopped;
        }
        // The copied text is in the client's language: Unicode-normalize both sides.
        const auto copiedUtf8 = GameText::WideToUtf8(copiedText);
        const auto normalizedText = GameText::Normalize(copiedUtf8);
        const auto expectedBase = GameText::Normalize(stashPendingItem_->baseType);
        const bool baseMatches = !expectedBase.empty() &&
            normalizedText.find(expectedBase) != std::string::npos;
        const bool isSanctified = GameText::HasSanctifiedMarkerNormalized(normalizedText);
        const bool itemShape = TabletReforgeGuards::LooksLikeGameItemText(copiedUtf8);
        // A busy clipboard keeps the snapshot and Tick tries again.
        const auto action = TabletReforgeGuards::AfterCopiedTextRead(writer, itemShape, baseMatches);
        if (action == TabletReforgeGuards::ClipboardAction::Restore) {
            switch (RestoreClipboardSnapshot(copiedSequence)) {
                case TabletReforgeGuards::ClipboardRestore::Busy: ScheduleClipboardRestore(copiedSequence); break;
                case TabletReforgeGuards::ClipboardRestore::Failed:
                    Stop(Msg::TrF("stop_clipboard_restore")); return HoverVerdict::Stopped;
                case TabletReforgeGuards::ClipboardRestore::Restored:
                case TabletReforgeGuards::ClipboardRestore::LeftAlone: break;
            }
        } else {
            DropClipboardSnapshot();
        }
        // The text is the hovered item's only while the cursor stayed on it.
        if (!CursorAtHover()) return HoverVerdict::Moved;
        switch (TabletReforgeGuards::JudgeCopiedText(TabletReforgeGuards::IsGameItemCopy(writer, itemShape),
                    baseMatches, GameText::CopiedTextHasRarityLine(copiedUtf8, stashPendingItem_->rarity), isSanctified)) {
            case TabletReforgeGuards::CopiedTextVerdict::Foreign:
                Stop(Msg::TrF("stop_copy_foreign")); return HoverVerdict::Stopped;
            case TabletReforgeGuards::CopiedTextVerdict::Mismatch:
                Stop(Msg::TrF("stop_copy_mismatch")); return HoverVerdict::Stopped;
            case TabletReforgeGuards::CopiedTextVerdict::Sanctified:
                return HoverVerdict::Sanctified;
            case TabletReforgeGuards::CopiedTextVerdict::NotSanctified:
                break;
        }
        return HoverVerdict::NotSanctified;
    }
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
    bool InputTargetsLive(const PluginSDK::Context* c) const {
        const uintptr_t root = c->Ui.GetGameUiRoot();
        return std::all_of(inputLiveTargets_.begin(), inputLiveTargets_.end(),
                           [&](const BenchNode& node) { return LiveNode(c, node, root); });
    }
    // The game is in front as the cycle found it: the same window, area and size, no other automation.
    bool FocusReady(const PluginSDK::Context* c) const {
        RECT client{};
        return Foreground(c) && c->Game.GetGameWindow() == window_ && c->Game.GetAreaChangeCounter() == area_ &&
            !c->Game.IsHostAutomationActive() &&
            ::GetClientRect(window_, &client) && client.right == width_ && client.bottom == height_;
    }
    bool ControlsReady(const PluginSDK::Context* c) const {
        if (stashInputMode_) {
            // The host's "cannot tell" is no refusal: the walk's live Tablets subtab proves the Fragment tab
            // shown.
            return stashTargets_ && TabletTabNotRefused(c->Game.EnumerateStashTabs(PluginSDK::StashDomain::Own)) &&
                LiveNode(c, stashTargets_->tabletTab, c->Ui.GetGameUiRoot());
        }
        // Reforging replaces child controls as tablets enter or leave the bench: the panel is the stable
        // anchor.
        return targets_ && LiveNode(c, targets_->panel, c->Ui.GetGameUiRoot());
    }
    bool Ready(const PluginSDK::Context* c) const { return FocusReady(c) && ControlsReady(c); }

    // Checked before the work a hover needs (ReadPage) and again by MoveCursor.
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
        pressNeedsButtonOn_ = false;   // likewise (PressReforge)
        inputScreen_ = screen;
        pausedClick_ = TabletReforgeGuards::PausedClick::None;
        queuedCtrl_ = ctrl; ownedCtrl_ = ownedButton_ = false;
        inputPhase_ = InputPhase::Hover;
        // Only the bag-to-bench clicks pass pulseMs (the transfer speed), only the stash tablet clicks
        // hoverMs.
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
        inputLiveTargets_.clear(); pressNeedsButtonOn_ = false;
    }
    // Click() on the stash that goes down only while every control in `live` is still the live, visible one.
    bool ClickStashControl(const PluginSDK::Context* c, POINT point, bool ctrl, std::vector<BenchNode> live,
                           int pulseMs = 0, int hoverMs = 0) {
        if (!Click(c, point, ctrl, pulseMs, hoverMs)) return false;
        inputLiveTargets_ = std::move(live);
        return true;
    }
    // A stash UI click whose control changed before its press (another subtab's pane shown, the page
    // republished): nothing more goes down, and the stash tab, subtab, category and page are selected and
    // bound again before any stash click. kMaxClickAttempts in a row stop the cycle.
    void AbortStashUiClick(Clock::time_point now) {
        ReleaseInput();
        if (uiClickAborts_.Exhausted()) { Stop(Msg::TrF("stop_stash_controls")); return; }
        uiClickAborts_.Count();
        RestartStashNavigation(now);
        status_ = Msg::TrF("status_controls_moved");
    }
    // The UI or item click in flight has sent its button (also when it is up again).
    bool InputButtonWentDown() const {
        return inputPhase_ == InputPhase::ButtonDown || inputPhase_ == InputPhase::ButtonUp ||
            inputPhase_ == InputPhase::ModifierUp;
    }
    bool PumpInput(const PluginSDK::Context* c) {
        if (inputPhase_ == InputPhase::Idle) return false;
        if (!TabletReforgeGuards::ClickGoesOn(InputButtonWentDown(), FocusReady(c), [&] { return ControlsReady(c); })) {
            Stop(Msg::TrF("stop_click_focus")); return true;
        }
        const auto now = Clock::now();
        if (now < inputDue_) return true;
        if (inputPhase_ == InputPhase::Hover || inputPhase_ == InputPhase::ModifierDown) {
            // Read before the cursor and key checks below, which stay the last readings before the press.
            if (!inputLiveTargets_.empty() && !InputTargetsLive(c)) { AbortStashUiClick(now); return true; }
            if (pressNeedsButtonOn_ && ReforgeButton(c, now) != ButtonState::On) {
                Stop(Msg::TrF("stop_relic_refused")); return true;
            }
            // A player who took the mouse must not get a click elsewhere.
            POINT cursor{};
            if (!::GetCursorPos(&cursor) ||
                !TabletReforgeGuards::CursorWithin(cursor.x, cursor.y, inputScreen_.x, inputScreen_.y)) {
                Stop(Msg::TrF("stop_mouse_moved")); return true;
            }
            const auto held = ReadHeldInput();
            if (TabletReforgeGuards::ForeignInputHeld(held, ownedCtrl_, ownedButton_)) {
                Stop(Msg::TrF("stop_user_input")); return true;
            }
            if (TabletReforgeGuards::OwnCtrlLost(held, ownedCtrl_)) {
                Stop(Msg::TrF("stop_user_input")); return true;
            }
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
    // The game lost the focus, or the plugin is not drawn for now (DrawingStopped): nothing this plugin holds
    // stays down meanwhile. How far a UI or item click got decides what the step does when the game is back
    // (OnStashResume); a world click is dropped and its step clicks again.
    void ReleaseHeldInputForPause() {
        if (inputPhase_ != InputPhase::Idle) {
            pausedClick_ = TabletReforgeGuards::DecidePausedClick(true, InputButtonWentDown());
            ReleaseInput();
        }
        if (worldClickPhase_ != WorldClickPhase::Idle) ReleaseWorldClick();
    }
    // Nothing read of the page before counts for the next binding.
    void UnbindStashPage() {
        stashInventoryId_ = 0;
        pageSight_.Reset();
        pageLoss_.Unbound();
        pageBindScans_.Reset();
        pageClickDoneAt_ = {};
        pageWalked_ = pageMatchFailed_ = false;
        pageTriedFresh_ = -1;
        stashPageInventorySnapshot_.reset();
        // A page read empty is confirmed again under a new binding. An address is skipped only while the page
        // stays bound, when a reading from before the withdrawal can still list the tablet: the next binding
        // comes from a later scan, and the game may have given that memory to another tablet.
        stashEmptyConfirmAt_ = {};
        stashSkippedAddresses_.clear();
    }
    // Back to the stash tab after a pause (or a hover lost to it): the tab, subtab, category and page are
    // selected and bound again before any stash click, and the tablet is hovered and checked again from
    // there.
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
    // The game is in front again after a pause in any stash step (TabletReforgeGuards::AfterAnyStashPause).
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
    // The cursor left the stash tablet being checked before its tooltip or text was read
    // (TabletReforgeGuards::DecideHoverLost).
    void HoverLost(Clock::time_point now) {
        if (TabletReforgeGuards::DecideHoverLost(hoverPaused_) == TabletReforgeGuards::HoverLoss::Stop) {
            Stop(Msg::TrF("stop_hover_moved"));
            return;
        }
        RestartStashNavigation(now);
        status_ = Msg::TrF("status_hover_again");
    }
    // The checked stash tablet is Sanctified: it stays there for the whole cycle, and the page's next one is read.
    void LeaveSanctifiedTablet(Clock::time_point now) {
        exclusions_.AddSanctified(*stashPendingItem_);
        stashSkippedAddresses_.insert(stashPendingItem_->address);
        stashPendingItem_.reset(); stashStage_ = StashStage::ReadPage; stashActionAt_ = now;
        status_ = Msg::TrF("status_sanctified_left");
    }
    // The bound page as it reads now: its own inventory only, judged by pageSight_, never by its cells alone.
    TabletStashPageMatch ReadBoundPage(const PluginSDK::Context* c, const std::string& category) {
        if (stashInventoryId_ <= 0 || !stashTargets_) return {};
        const auto reading = c->Inventory.ReadSnapshot(stashInventoryId_);
        const bool answered = reading.Ready && reading.AreaChangeCounter == area_;
        pageLoss_.Observe(answered, Clock::now());
        if (!answered) return {};
        const auto view = pageSight_.Observe(reading.ScanStamp, StashPageGridShown(*stashTargets_, reading.Value));
        return MatchBoundStashPage(*stashTargets_, reading.Value, category, view == TabletReforgeGuards::PageView::Shown);
    }
    // A step waits for the bound page and the host has it no more (CycleGuards.h BoundPageLoss): the page is
    // selected and bound again, and the tablet is hovered and checked again, before any click on a cell.
    bool ReselectGonePage(Clock::time_point now) {
        if (!pageLoss_.Reselect(now)) return false;
        RestartStashNavigation(now);
        status_ = Msg::TrF("status_controls_moved");
        return true;
    }
    // From now on only a scan of the bound page begun after this moment shows it (CycleGuards.h
    // PageSight::Mark).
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

    // The stash visit ends: the next one selects the Tablet stash tab and confirms its pane anew
    // (tabSelection_). A return that stays at the open stash (Deposit) keeps the visit's confirmed pane.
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
    // The bench is open with its controls found: Tick runs the pass (pending_).
    void EnterBenchPass(const PluginSDK::Context* c) {
        stashInputMode_ = false; stashStage_ = StashStage::ForgePass;
        pending_ = true; area_ = c->Game.GetAreaChangeCounter();
        window_ = c->Game.GetGameWindow(); status_ = Msg::TrF("status_bench_opened");
    }

    // ---- the relic run (RelicReforge.h) ----
    // The bag's relics that may be used now.
    std::vector<ReforgeItem> UsableRelics(const std::map<uintptr_t, ReforgeItem>& bag) const {
        std::vector<ReforgeItem> usable;
        for (const auto& [address, item] : bag) {
            const auto reading = relicCache_.find(address);
            if (JudgeRelic(item, reading == relicCache_.end() ? nullptr : &reading->second, relicRules_, exclusions_) ==
                RelicUse::Use) usable.push_back(item);
        }
        return usable;
    }
    // The end of a run without a trio: how many relics were usable and why the others were kept.
    Msg::Line NoRelicTrio(const std::map<uintptr_t, ReforgeItem>& bag) const {
        RelicTally tally;
        for (const auto& [address, item] : bag) {
            const auto reading = relicCache_.find(address);
            tally.Count(JudgeRelic(item, reading == relicCache_.end() ? nullptr : &reading->second, relicRules_, exclusions_));
        }
        return Msg::TrF("status_relic_no_trio", { { "usable", std::to_string(tally.usable) },
            { "filtered", std::to_string(tally.filtered) }, { "unidentified", std::to_string(tally.unidentified) },
            { "unknown", std::to_string(tally.unknownMod) }, { "unreadable", std::to_string(tally.unreadable) },
            { "other", std::to_string(tally.other) } });
    }
    // The first step: nothing is opened for a bag without a trio. The bench may be open already; else it is found
    // and clicked as in the tablet cycle (an open stash is closed first).
    void StartRelics(const PluginSDK::Context* c, const std::filesystem::path& directory, Clock::time_point now) {
        const auto snapshot = ReadBag(c);
        if (!snapshot.Supported) { Stop(Msg::TrF("stop_no_snapshots")); return; }
        if (!snapshot.Ready) { RequestScan(c, 1); return; }
        if (snapshot.AreaChangeCounter != area_) { Stop(Msg::TrF("stop_area_before_cycle")); return; }
        const auto& bag = Bag(c, snapshot.Value, snapshot.AreaChangeCounter, snapshot.ScanStamp);
        // A mods read the host refused is tried again for a moment; after that such a relic is only left out.
        const bool unread = std::any_of(bag.begin(), bag.end(), [](const auto& entry) {
            return LooksLikeRelic(entry.second.path) && !entry.second.modsKnown;
        });
        if (unread && now - stashActionAt_ < std::chrono::milliseconds(1500)) { RequestScan(c, 1); return; }
        if (PlanRelics(UsableRelics(bag)).empty()) { Stop(NoRelicTrio(bag)); return; }
        // The look walks the UI: not on every frame.
        if (benchSearchAt_ != Clock::time_point{} && now - benchSearchAt_ < std::chrono::milliseconds(132)) return;
        benchSearchAt_ = now;
        if (AttachBench(c, directory, false)) {
            if (Ready(c)) EnterBenchPass(c);
            return;   // open, not ready on this frame: the step's clock bounds the wait
        }
        unknownBench_.Reset(); benchClicks_.Reset();
        stashStage_ = benchWindowShown_ ? StashStage::WaitBenchOpen : StashStage::CloseStashForBench;
        stashActionAt_ = now;
    }
    int PhaseDelayMs() const {
        switch (phase_) {
            case Phase::WaitForge: return kForgeResultReadyPauseMs;
            case Phase::Transfer: case Phase::WaitTransfer: case Phase::RelicClick: return inputTransferDelayMs_;
            case Phase::RelicHover: return (std::max)(inputTransferDelayMs_, kRelicNextHoverMs);
            case Phase::RelicCheck: return kRelicTooltipMs;
            case Phase::RelicStart: case Phase::RelicCopy: case Phase::RelicAccept: return 0;
            default: return kActionDelayMs;
        }
    }
    static uint64_t StampOf(const PluginSDK::InventorySnapshot& reading) { return reading.Ready ? reading.ScanStamp : 0; }
    // A step that needs no newer bag reading than the one at hand (stamp_). It reads the bench anew.
    void EnterRelicStep(const PluginSDK::Context* c, Phase step, Clock::time_point now) {
        phase_ = step; stamp_ = 0;
        actionAt_ = relicStepAt_ = now;
        deadline_ = now + std::chrono::seconds(6);
        benchInputMark_ = StampOf(c->Inventory.ReadSnapshot(kBenchInputInventoryId));
        benchOutputMark_ = StampOf(c->Inventory.ReadSnapshot(kBenchOutputInventoryId));
        transferMismatchAt_ = {}; transferMismatchStamp_ = 0; transferMismatchScans_ = 0;
    }
    // The next trio of the bag as it is now (the results are excluded), or the end of the run.
    void NextRelicTrio(const PluginSDK::Context* c, const std::map<uintptr_t, ReforgeItem>& bag, Clock::time_point now) {
        batches_ = PlanRelics(UsableRelics(bag));
        batch_ = item_ = 0;
        benchOffWhenEmpty_ = false;
        if (batches_.empty()) {
            Stop(relicTrios_ == 0 ? NoRelicTrio(bag)
                                  : Msg::TrF("status_relic_finished", { { "count", std::to_string(relicTrios_) } }));
            return;
        }
        EnterRelicStep(c, Phase::RelicStart, now);
    }
    // The Reforge button as the client switched it. The bench replaces its controls when items enter or leave it:
    // a label that is not the live one any more is looked for again, and the state is Unknown until then.
    ButtonState ReforgeButton(const PluginSDK::Context* c, Clock::time_point now) {
        if (!targets_) return ButtonState::Unknown;
        const auto label = c->Ui.Read(targets_->button.address);
        if (targets_->buttonElement == 0 || !label.Valid || label.ParentAddress != targets_->buttonElement ||
            !LiveNode(c, targets_->button, c->Ui.GetGameUiRoot())) {
            if (benchWalkAt_ == Clock::time_point{} || now - benchWalkAt_ >= std::chrono::milliseconds(120)) {
                benchWalkAt_ = now;
                std::vector<BenchNode> nodes;
                int budget = 4000;
                ReadUi(c, c->Ui.GetGameUiRoot(), budget, nodes);
                auto found = budget > 0 ? DiscoverBench(nodes, static_cast<float>(width_), static_cast<float>(height_))
                                        : std::nullopt;
                if (found) targets_ = std::move(found);
            }
            return ButtonState::Unknown;
        }
        const auto button = c->Ui.Read(targets_->buttonElement);
        return ReadButtonState(button.Valid, button.IsVisible, button.Flags);
    }
    // What a bench inventory holds by a reading newer than this step.
    BenchContents BenchHolds(const PluginSDK::Context* c, int id, const ReforgeBatch* trio) {
        RequestScan(c, id);
        const bool input = id == kBenchInputInventoryId;
        const auto reading = c->Inventory.ReadSnapshot(id);
        const bool fresh = reading.Ready && reading.AreaChangeCounter == area_ &&
            reading.ScanStamp != (input ? benchInputMark_ : benchOutputMark_);
        const bool sized = reading.Value.TotalBoxesX == (input ? kBenchInputWidth : kBenchSlotWidth) &&
            reading.Value.TotalBoxesY == (input ? kBenchInputHeight : kBenchSlotHeight);
        std::vector<ReforgeItem> items;
        if (fresh && sized)
            for (const auto& item : reading.Value.Items) items.push_back(Identity(c, id, item, nullptr, nullptr, true));
        return JudgeBenchContents(fresh, sized, items, trio);
    }
    // The planned relic of this step in the bag, read again now: exactly the planned one, still usable, and its
    // centre. nullopt: this tick waits for a reading, or the run was stopped.
    struct RelicAt { ReforgeItem item; int slotX = -1, slotY = -1; POINT point{}; };
    std::optional<RelicAt> LocatePlannedRelic(const PluginSDK::Context* c, const PluginSDK::Inventory& inv,
                                              const std::map<uintptr_t, ReforgeItem>& bag) {
        const auto& target = batches_[batch_][item_];
        const ReforgeItem* planned = FindPlannedTablet(bag, target);
        const auto item = std::find_if(inv.Items.begin(), inv.Items.end(),
            [&](const auto& i) { return planned && i.Address == planned->address; });
        if (item == inv.Items.end()) { Stop(Msg::TrF("stop_tablet_missing")); return std::nullopt; }
        // The rectangle comes from a reading that measured the grid, never a kept copy.
        if (!bagSight_.measuredNow) { RequestScan(c, 1); return std::nullopt; }
        RelicReading reading;
        const auto current = Identity(c, kBagInventoryId, *item, nullptr, nullptr, true, &reading);
        if (!current.modsKnown) { RequestScan(c, 1); return std::nullopt; }
        if (!SameIdentity(current, target) || JudgeRelic(current, &reading, relicRules_, exclusions_) != RelicUse::Use) {
            Stop(Msg::TrF("stop_tablet_changed")); return std::nullopt;
        }
        const auto rect = ResolveItemRect(inv, *item, HasItemRects(inv), true,
            static_cast<float>(width_), static_cast<float>(height_));
        if (!rect) { Stop(Msg::TrF("stop_input_not_sent")); return std::nullopt; }
        return RelicAt{current, item->SlotX, item->SlotY,
            {static_cast<LONG>(rect->x + rect->w / 2), static_cast<LONG>(rect->y + rect->h / 2)}};
    }
    // The relic under the cursor was judged by its tooltip or its copied text.
    void RelicVerdict(const PluginSDK::Context* c, HoverVerdict verdict, const std::map<uintptr_t, ReforgeItem>& bag,
                      uint64_t bagStamp, Clock::time_point now) {
        switch (verdict) {
            case HoverVerdict::Pending: case HoverVerdict::Stopped:
                return;   // deadline_ bounds the wait
            case HoverVerdict::Moved:
                Stop(Msg::TrF("stop_hover_moved"));
                return;
            case HoverVerdict::Copying:
                phase_ = Phase::RelicCopy;
                return;
            case HoverVerdict::Sanctified:
                exclusions_.AddSanctified(*stashPendingItem_);
                stashPendingItem_.reset();
                // With relics already in the bench the trio cannot be changed any more.
                if (item_ == 0) NextRelicTrio(c, bag, now);
                else Stop(Msg::TrF("stop_relic_sanctified"));
                return;
            case HoverVerdict::NotSanctified:
                EnterRelicStep(c, Phase::RelicClick, now);
                stamp_ = bagStamp;   // the click waits for a bag reading taken after this verdict
                RequestScan(c, 1);
                return;
        }
    }
    // The steps of a trio before and after its three transfers (WaitTransfer, WaitForge and WaitResult are the
    // tablets'). True: this tick is done. The caller has checked the focus, the bench's window, the area, the bag's
    // grid and the deadline.
    bool TickRelics(const PluginSDK::Context* c, const PluginSDK::InventorySnapshot& snapshot,
                    const std::map<uintptr_t, ReforgeItem>& bag, Clock::time_point now) {
        const auto waited = MsBetween(relicStepAt_, now);
        switch (phase_) {
            case Phase::InitialScan:
                expected_ = bag;
                NextRelicTrio(c, bag, now);
                return true;
            case Phase::RelicStart: {
                if (!SameBagContents(bag, expected_)) { Stop(Msg::TrF("stop_changed_outside")); return true; }
                // An item held on the cursor would be swapped by the Ctrl-click.
                if (TabletReforgeGuards::RunPendingCursorProof(proveCursorBeforeClick_, false, true)) {
                    if (!CursorProvenEmpty(c)) return true;   // waiting (or stopped)
                    proveCursorBeforeClick_ = false;
                    EnterRelicStep(c, Phase::RelicStart, now);   // the bench's own wait begins here
                    return true;
                }
                status_ = Msg::TrF("status_relic_bench_check");
                const auto button = ReforgeButton(c, now);
                const auto input = BenchHolds(c, kBenchInputInventoryId, nullptr);
                const auto output = BenchHolds(c, kBenchOutputInventoryId, nullptr);
                switch (DecideTrioStart(button, input, output, waited)) {
                    case TrioStart::Wait: return true;
                    case TrioStart::Occupied: Stop(Msg::TrF("stop_relic_bench_occupied")); return true;
                    case TrioStart::ButtonUnknown: Stop(Msg::TrF("stop_relic_button_unknown")); return true;
                    case TrioStart::Go: break;
                }
                benchOffWhenEmpty_ = true;
                EnterRelicStep(c, Phase::RelicHover, now);
                return true;
            }
            case Phase::RelicHover: {
                if (!SameBagContents(bag, expected_)) { Stop(Msg::TrF("stop_changed_outside")); return true; }
                auto relic = LocatePlannedRelic(c, snapshot.Value, bag);
                if (!relic) return true;
                TakeTooltipBaseline(c, relic->item.baseType);
                if (!MoveCursor(c, relic->point)) {
                    tooltipJudge_.DropBaseline();
                    Stop(Msg::TrF("stop_input_not_sent"));
                    return true;
                }
                hoverSlotX_ = relic->slotX; hoverSlotY_ = relic->slotY;
                hoverPaused_ = false; tooltipAbsent_ = false; tooltipConfirmDue_ = false;
                stashPendingItem_ = std::move(relic->item);
                EnterRelicStep(c, Phase::RelicCheck, now);
                status_ = Msg::TrF("status_checking_tablet");
                return true;
            }
            case Phase::RelicCheck: case Phase::RelicCopy:
                if (!stashPendingItem_ || !SameBagContents(bag, expected_)) {
                    Stop(Msg::TrF("stop_properties_changed")); return true;
                }
                if (!CursorAtHover()) { Stop(Msg::TrF("stop_hover_moved")); return true; }
                RelicVerdict(c, phase_ == Phase::RelicCopy ? ReadCopiedItem(now) : LookAtHoveredItem(c, now, relicStepAt_),
                             bag, snapshot.ScanStamp, now);
                return true;
            case Phase::RelicClick: {
                if (!stashPendingItem_ || !SameBagContents(bag, expected_)) {
                    Stop(Msg::TrF("stop_properties_changed")); return true;
                }
                if (!CursorAtHover()) { Stop(Msg::TrF("stop_hover_moved")); return true; }
                const auto relic = LocatePlannedRelic(c, snapshot.Value, bag);
                if (!relic) return true;
                // Still the checked relic, in the cell the cursor is on.
                if (!SameIdentity(relic->item, *stashPendingItem_) || relic->slotX != hoverSlotX_ || relic->slotY != hoverSlotY_) {
                    Stop(Msg::TrF("stop_tablet_changed")); return true;
                }
                if (!Click(c, relic->point, true, inputPulseMs_, kStashTabletHoverMs)) {
                    Stop(Msg::TrF("stop_input_not_sent")); return true;
                }
                stashPendingItem_.reset();
                status_ = Msg::TrF("status_reforging_batch", { { "batch", std::to_string(relicTrios_ + 1) },
                    { "total", std::to_string(relicTrios_ + batches_.size()) } });
                Wait(c, Phase::WaitTransfer, snapshot.ScanStamp);
                return true;
            }
            case Phase::RelicAccept: {
                if (!SameBagContents(bag, expected_)) { Stop(Msg::TrF("stop_before_reforge")); return true; }
                status_ = Msg::TrF("status_relic_wait_accept");
                const auto button = ReforgeButton(c, now);
                switch (DecidePress(benchOffWhenEmpty_, button, BenchHolds(c, kBenchInputInventoryId, &batches_[batch_]), waited)) {
                    case PressDecision::Wait: return true;
                    case PressDecision::Refused: Stop(Msg::TrF("stop_relic_refused")); return true;
                    case PressDecision::WrongContents: Stop(Msg::TrF("stop_relic_wrong_contents")); return true;
                    case PressDecision::ButtonUnknown: Stop(Msg::TrF("stop_relic_button_unknown")); return true;
                    case PressDecision::Press: break;
                }
                // The result is as large as one of the three relics.
                const auto& base = kRelicBases[static_cast<size_t>(RelicBaseIndex(batches_[batch_][0].path))];
                std::vector<BagRect> taken;
                for (const auto& item : snapshot.Value.Items) taken.push_back({item.SlotX, item.SlotY, item.Width, item.Height});
                if (!BagHasRoom(snapshot.Value.TotalBoxesX, snapshot.Value.TotalBoxesY, taken, base.width, base.height)) {
                    Stop(Msg::TrF("stop_relic_no_room")); return true;
                }
                const auto& label = targets_->button;
                if (!Click(c, {static_cast<LONG>(label.CenterX()), static_cast<LONG>(label.CenterY())}, false)) {
                    Stop(Msg::TrF("stop_before_reforge")); return true;
                }
                pressNeedsButtonOn_ = true;
                Wait(c, Phase::WaitForge, snapshot.ScanStamp);
                return true;
            }
            default:
                return false;
        }
    }
    // The recording of a relic run: the button's raw flags, the two bench inventories, and how each relic of the
    // bag reads.
    void WriteRelicSample(const PluginSDK::Context* c) {
        const auto element = targets_ ? targets_->buttonElement : 0;
        const auto button = element ? c->Ui.Read(element) : PluginSDK::UiElement{};
        debugLog_ << "relic_bench button=" << element << " valid=" << button.Valid << " visible=" << button.IsVisible
            << " flags=0x" << std::hex << button.Flags << std::dec
            << " state=" << static_cast<int>(ReadButtonState(button.Valid, button.IsVisible, button.Flags))
            << " off_when_empty=" << benchOffWhenEmpty_ << " trios_done=" << relicTrios_ << " item=" << item_ << "\n";
        for (const int id : {kBenchInputInventoryId, kBenchOutputInventoryId}) {
            const auto reading = c->Inventory.ReadSnapshot(id);
            debugLog_ << "relic_bench inventory=" << id << " ready=" << reading.Ready << " stamp=" << reading.ScanStamp
                << " size=" << reading.Value.TotalBoxesX << "x" << reading.Value.TotalBoxesY << " items=";
            for (const auto& item : reading.Value.Items)
                debugLog_ << "[" << item.SlotX << "," << item.SlotY << " " << item.Path << "]";
            debugLog_ << "\n";
        }
        for (const auto& [address, item] : identityCache_) {
            if (!LooksLikeRelic(item.path)) continue;
            const auto reading = relicCache_.find(address);
            const auto* relic = reading == relicCache_.end() ? nullptr : &reading->second;
            debugLog_ << "  relic slot=" << item.x << "," << item.y << " use="
                << static_cast<int>(JudgeRelic(item, relic, relicRules_, exclusions_)) << " rarity=" << item.rarity
                << " identified=" << item.identified << " corrupted=" << item.corrupted
                << " mirrored=" << (relic && relic->mirrored) << " mods_known=" << item.modsKnown << " path=[" << item.path << "]";
            if (relic) for (const auto& id : relic->affixes) debugLog_ << " mod=" << id;
            debugLog_ << "\n";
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
    // At Start this is every tablet of the bag: none was checked for Sanctified, so each is taken out again,
    // with the stash checks, if it qualifies (ReforgeInputs.h ReturnsToStash).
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
    // Runs once the Tablet stash is open with its Tablets subtab found, whether it was open at Start or the
    // cycle opened it: every bag tablet goes back to the stash before the scan, and a bag without a free cell
    // is refused. Returns without a change of step while the bag's reading or grid is not there yet.
    void RunStartChecks(const PluginSDK::Context* c, Clock::time_point now) {
        const auto snapshot = ReadBag(c);
        if (!snapshot.Supported) { Stop(Msg::TrF("stop_no_snapshots")); return; }
        if (!snapshot.Ready) { RequestScan(c, 1); return; }
        if (snapshot.AreaChangeCounter != area_) { Stop(Msg::TrF("stop_area_before_scan")); return; }
        // An item held on the mouse cursor would be placed or swapped by the first stash click.
        if (!CursorProvenEmpty(c)) return;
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
        // No tablet is left in the bag here: it is full of other items.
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
        // The category stays selected through its six pages; only a new category resets it.
        stashUiPage_ = -1;
        UnbindStashPage();
        pageLoss_.Reset();
        stashPageRefreshAt_ = {};
        stashMatchFailedAt_ = {};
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
    // One click per call on the selected tab, or on the toggle of a collapsed tab list; TabletTabReady keeps
    // the budget.
    void SelectTabletTab(const PluginSDK::Context* c, const PluginSDK::StashTabList& tabs,
                         const PluginSDK::StashTab& tabletTab, Clock::time_point now) {
        const auto clickTab = tabletTab.OnScreen
            ? std::optional<POINT>(POINT{static_cast<LONG>(tabletTab.CenterX()), static_cast<LONG>(tabletTab.CenterY())})
            : (tabs.Toggle.OnScreen ? std::optional<POINT>(POINT{static_cast<LONG>(tabs.Toggle.CenterX()),
                static_cast<LONG>(tabs.Toggle.CenterY())}) : std::nullopt);
        worldClickTab_ = tabletTab.OnScreen ? StashTabClick{false, tabletTab.Index, tabletTab.Name}
                                            : StashTabClick{true, -1, std::string()};
        if (clickTab && ClickWorldPoint(c, *clickTab, WorldTarget::StashTab)) { tabSelection_.ClickSent(); stashActionAt_ = now; }
        status_ = Msg::TrF("status_selecting_tab");
    }
    // With the stash open: true once the tab the setting picks is shown and the walk found its Tablets pane
    // with every target. False: this step clicked the tab or the subtab, waits with its status, or stopped.
    // CycleGuards.h TabletTabSelection decides; a step that calls this again while its start checks wait
    // never clicks the tab again. A walk that is not due yet tells only what the last one found, never that
    // the pane is missing.
    bool TabletTabReady(const PluginSDK::Context* c, const PluginSDK::StashTabList& tabs,
                        const PluginSDK::StashTab& tabletTab, const std::filesystem::path& directory,
                        Clock::time_point now, bool writeDiagnostic) {
        using TabletReforgeGuards::TabletTabStep;
        using TabletReforgeGuards::TabletWalk;
        // SelectTabletTab's click points.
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
                // Not the Fragment stash tab. A tab the setting names: the cycle stops with its name.
                // Automatic: the next tab named like Tablets or Fragments is tried as a fresh visit.
                if (GameText::TabNameConfigured(stashTabName_)) {
                    Stop(Msg::TrF("stop_tab_no_tablets_subtab", { { "tab", tabletTab.Name } }));
                    return false;
                }
                rejectedTabs_.emplace_back(tabletTab.Index, tabletTab.Name);
                // No candidate left on the list that proved this one wrong.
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
        // PaneOnly: that subtab is already shown, so the line names the page controls, not the subtab.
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
    // ReforgeInputs.h TabletModsUnreadable: the tablet stays in the stash.
    void StopForUnreadableMods() {
        const std::string category = stashCategory_ < stashCategories_.size() ? stashCategories_[stashCategory_] : std::string();
        Stop(Msg::TrF("stop_mods_unreadable", { { "category", Msg::TrF(TabletHelper::TypeNameKey(category)) },
            { "page", std::to_string(stashPage_ + 1) } }));
    }
    // ReforgeInputs.h TabletModUnknown: the tablet stays in the stash.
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
            // Paused: what this plugin holds goes up before anything else. A cursor proof starts again after
            // the pause, and a tablet being checked is hovered again rather than judged where the player left
            // the mouse.
            ReleaseHeldInputForPause();
            stepClock_.Pause(tickNow);
            ResetCursorProof();
            if (stashStage_ == StashStage::CheckTabletTooltip || stashStage_ == StashStage::WaitTabletClipboard)
                hoverPaused_ = true;
            // A Ctrl+C sent before the pause is settled now, not only when the game is in front again: the
            // tablet is hovered again after the pause anyway (HoverLost).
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
        // Back in front after a pause: the windows still running get the paused time back (ShiftedForPause).
        const auto paused = stepClock_.Resume(tickNow);
        if (paused > Clock::duration::zero()) {
            using TabletReforgeGuards::ShiftedForPause;
            stashActionAt_ = ShiftedForPause(stashActionAt_, paused);
            clipboardDeadline_ = ShiftedForPause(clipboardDeadline_, paused);
            stashMatchFailedAt_ = ShiftedForPause(stashMatchFailedAt_, paused);
            cursorProofBegan_ = ShiftedForPause(cursorProofBegan_, paused);
            cursorProofDeadline_ = ShiftedForPause(cursorProofDeadline_, paused);
            OnStashResume(tickNow);
        }
        if (stashStage_ != stepStage_) {
            stepStage_ = stashStage_;
            stepClock_.Restart(tickNow);
        } else if (stepClock_.Expired(tickNow)) {
            // An inventory panel open all that time may be the bench's, its window not recognized at all:
            // config/reforge-ui.txt then shows what the walk saw.
            if (stashStage_ == StashStage::WaitBenchOpen && bagSight_.panel == TabletReforgeGuards::BagPanel::Open)
                AttachBench(c, directory);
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
            unknownBench_.Reset();
            stashStage_ = StashStage::WaitBenchOpen; stashActionAt_ = now;
            status_ = Msg::TrF("status_opening_bench"); return;
        }
        if (stashStage_ == StashStage::WaitBenchOpen) {
            // Time for the character to reach the bench; another click only once he stands and the bench is
            // still closed.
            if (now - stashActionAt_ < std::chrono::milliseconds(kOpenLookMs)) return;
            const bool attached = AttachBench(c, directory, false);
            if (!attached || !Ready(c)) {
                stashActionAt_ = now;
                if (attached) return;   // the bench is open: the next look finds it ready (the step's clock)
                const bool inventoryOpen = bagSight_.panel == TabletReforgeGuards::BagPanel::Open;
                if (unknownBench_.Observe(benchWindowShown_, inventoryOpen, now)) {
                    // A last walk, written to config/reforge-ui.txt when it does not find them either.
                    if (!AttachBench(c, directory)) Stop(Msg::TrF("stop_bench_controls"));
                    return;
                }
                if (benchWindowShown_ && inventoryOpen) return;   // no click: the bench is open
                if (PlayerWalkedSinceLastLook(c)) return;   // the step's clock bounds the walk
                const auto point = FindBenchScreenPoint(c);
                if (point && benchClicks_.Exhausted()) {
                    Stop(Msg::TrF("stop_bench_not_open",
                        { { "count", std::to_string(TabletReforgeGuards::kMaxClickAttempts) } }));
                    return;
                }
                if (point && ClickWorldPoint(c, *point, WorldTarget::Bench)) {
                    benchClicks_.Count();
                    status_ = Msg::TrF("status_bench_retry");
                } else {
                    status_ = point ? WorldClickRefused(c, Msg::Key("status_bench_wait_available"))
                                    : Msg::TrF("status_bench_wait_available");
                }
                return;
            }
            EnterBenchPass(c);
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
                // A refused attempt (no object in view, a panel open, a key held) waits kWorldClickRetryMs.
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
            // The click can send the character toward the stash first: another click only once he stands and
            // the stash is still closed. With the stash open the steps below run on every frame, as in
            // PendingStart.
            if (now - stashActionAt_ < std::chrono::milliseconds(kOpenLookMs)) return;
            const auto tabs = c->Game.EnumerateStashTabs(PluginSDK::StashDomain::Own);
            if (!tabs.IsOpen()) {
                stashActionAt_ = now;
                if (PlayerWalkedSinceLastLook(c)) return;   // the step's clock bounds the walk
                const auto point = FindOwnStashScreenPoint(c);
                if (point && stashClicks_.Exhausted()) {
                    Stop(Msg::TrF("stop_stash_not_open",
                        { { "count", std::to_string(TabletReforgeGuards::kMaxClickAttempts) } }));
                    return;
                }
                if (point && ClickWorldPoint(c, *point, WorldTarget::Stash)) {
                    stashClicks_.Count();
                    status_ = Msg::TrF("status_stash_retry");
                } else {
                    status_ = point ? WorldClickRefused(c, Msg::Key("status_stash_wait_interaction"))
                                    : Msg::TrF("status_stash_wait_interaction");
                }
                return;
            }
            // The stash is open: the stash-object scan is not needed until it closes again.
            ReleaseScanFlags();
            const auto* tabletTab = SelectedTabletTab(tabs);
            if (!tabletTab) { NoTabletTab(); return; }
            if (!TabletTabReady(c, tabs, *tabletTab, directory, now, false)) return;
            switch (TabletReforgeGuards::AfterStashOpened(stashStartChecked_, stashResumeForDeposit_)) {
                case TabletReforgeGuards::StashOpenedNext::StartChecks:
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
            // The character walked to the stash since the stash object's click.
            proveCursorBeforeClick_ = true;
            stashStage_ = StashStage::NavigateTab;
            stashUiCategory_ = stashUiPage_ = -1; stashActionAt_ = now;
            status_ = stashResumeForDeposit_
                ? Msg::TrF("status_stash_reopened")
                : Msg::TrF("status_tablet_tab_selected"); return;
        }
        if (stashStage_ == StashStage::PendingStart && RelicCycle()) { StartRelics(c, directory, now); return; }
        if (stashStage_ == StashStage::PendingStart) {
            if (c->Game.IsHostAutomationActive()) { Stop(Msg::TrF("stop_other_automation")); return; }
            // The bag must be readable before anything is clicked.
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
                // As in FindStash.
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
            ReleaseScanFlags();
            const auto* tabletTab = SelectedTabletTab(tabs);
            if (!tabletTab) { NoTabletTab(); return; }
            if (!TabletTabReady(c, tabs, *tabletTab, directory, now, true)) return;
            RunStartChecks(c, now);
            return;
        }
        // A refused hover waits before ReadPage reads anything again (TabletReforgeGuards::kHoverRetryMs).
        if (stashStage_ == StashStage::ReadPage && !hoverThrottle_.Due(now)) return;

        if (stashStage_ == StashStage::NavigateTab || stashStage_ == StashStage::NavigateCategory ||
            stashStage_ == StashStage::NavigatePage || stashStage_ == StashStage::ReadPage ||
            stashStage_ == StashStage::WaitPull ||
            stashStage_ == StashStage::Deposit || stashStage_ == StashStage::WaitDeposit) {
            // The page's UI is walked again only when the cached page is not usable
            // (TabletReforgeGuards::StashRewalkDue).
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
                // Another step walked moments ago: the cached page serves until the next walk may run.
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
                    // A Ctrl-click into the stash can show the subtab whose pane it filled: the Tablets
                    // subtab is selected again. Otherwise no stash click until a walk finds the controls.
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
                // After the Ctrl-clicks into the stash the game may show another subtab's pane, with other
                // things under these points.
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
            // Binds the page the click selected to its inventory: only a reading with the grid where the
            // walked UI draws it, by a full scan that began after the click (CycleGuards.h ScansSinceMark). A
            // reading kept from the page shown before still carries that page's grid until a later scan.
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
            // The new page's cells are walked once the proof is ready, again only when a walk is due and the
            // page did not match.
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
            // None bound: the page is selected again.
            if (stashInventoryId_ <= 0) {
                stashUiCategory_ = stashUiPage_ = -1; stashStage_ = StashStage::NavigateCategory; stashActionAt_ = now;
                return;
            }
            // The bag's grid is not needed here: an empty page can be passed while a bag reading lacks it.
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
                stashEmptyConfirmAt_ = {};
                if (ReselectGonePage(now)) return;
                status_ = match.state == TabletStashPageMatchState::Ambiguous
                    ? Msg::TrF("status_wait_page_ambiguous")
                    : Msg::TrF("status_wait_page_missing");
                if (stashInventoryId_ > 0) RequestScan(c, stashInventoryId_);
                return;
            }
            stashMatchFailedAt_ = {};
            {   // as ForgetDepartedBagItems, for this page
                std::unordered_set<uintptr_t> listed;
                for (const auto& item : match.inventory.Items) listed.insert(item.Address);
                modsCache_.Sweep(match.inventory.InventoryId, [&](uintptr_t address) { return listed.contains(address); });
            }
            if (match.state == TabletStashPageMatchState::Empty) {
                if (stashEmptyConfirmAt_ == Clock::time_point{}) {
                    stashEmptyConfirmAt_ = now;
                    stashPageRefreshAt_ = {};
                    status_ = Msg::TrF("status_confirm_page_empty");
                    if (stashInventoryId_ > 0) RequestScan(c, stashInventoryId_);
                    return;
                }
                if (now - stashEmptyConfirmAt_ < std::chrono::milliseconds(kEmptyPageConfirmMs)) {
                    // A page can read empty for a moment while it is being switched: scanned again until
                    // confirmed, or pages 2 to 6 would be skipped.
                    if (stashInventoryId_ > 0) RequestScan(c, stashInventoryId_);
                    return;
                }
                AdvanceStashPage(c);
                return;
            }
            stashEmptyConfirmAt_ = {};
            std::vector<const PluginSDK::InventoryItem*> candidates;
            for (const auto& item : match.inventory.Items) {
                ParsedTablet parsed;
                const auto identity = Identity(c, match.inventory.InventoryId, item, &parsed);
                if (TabletCategory(identity) != stashCategories_[stashCategory_]) continue;
                if (TabletModsUnreadable(identity, &parsed, stashRarityMask_, stashTypeRules_, exclusions_)) {
                    StopForUnreadableMods(); return;
                }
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
            // A page that keeps republishing sends the same tablet back to ReadPage: hovering it again is an
            // input loop with a budget of its own.
            if (item->Address != hoverItem_) { hoverItem_ = item->Address; hoverTries_.Reset(); }
            if (hoverTries_.Exhausted()) {
                Stop(Msg::TrF("stop_hover_budget", { { "count", std::to_string(TabletReforgeGuards::kMaxClickAttempts) } }));
                return;
            }
            // UI controls and the bag grid can be republished between two polls, and a held key refuses the
            // move. Nothing was clicked: read again kHoverRetryMs later.
            const auto refuseHover = [&]() {
                status_ = Msg::TrF("status_wait_stable_controls");
                // A held key or button changes nothing on the page: only another refusal reads the page
                // again.
                if (!TabletReforgeGuards::AnyKeyOrButtonHeld(ReadHeldInput())) {
                    stashPageInventorySnapshot_.reset();
                    stashPageRefreshAt_ = {};
                }
                if (stashInventoryId_ > 0) RequestScan(c, stashInventoryId_);
                hoverThrottle_.Refused(now);
            };
            if (!CursorMoveAllowed(c, *point)) { refuseHover(); return; }
            // The tablet as it is now (its mods read again): the withdrawal must bring exactly this one into
            // the bag (WaitPull). A refused read sends no input and tries again; the step's clock bounds it.
            ParsedTablet pendingParsed;
            auto pending = Identity(c, match.inventory.InventoryId, *item, &pendingParsed, nullptr, true);
            switch (CheckBeforeHover(pending, &pendingParsed, stashCategories_[stashCategory_], stashRarityMask_,
                                     stashTypeRules_, exclusions_)) {
                case HoverCheck::Skip:
                    stashSkippedAddresses_.insert(item->Address);   // the next candidate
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
            TakeTooltipBaseline(c, pending.baseType);
            if (!MoveCursor(c, *point)) { tooltipJudge_.DropBaseline(); refuseHover(); return; }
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
            // The game lost the focus since the Ctrl+C: the text may be another window's (the keys reached
            // it, or the player copied there) and never decides.
            if (hoverPaused_) { HoverLost(now); return; }
            if (!stashPendingItem_ || !SameBagContents(bag, stashExpectedBag_)) {
                Stop(Msg::TrF("stop_copy_changed")); return;
            }
            switch (ReadCopiedItem(now)) {
                case HoverVerdict::Pending: case HoverVerdict::Copying: case HoverVerdict::Stopped: return;
                case HoverVerdict::Moved: HoverLost(now); return;
                case HoverVerdict::Sanctified: LeaveSanctifiedTablet(now); return;
                case HoverVerdict::NotSanctified: break;
            }
            pendingCleared_ = true;
            // The withdrawal click waits for a scan of the bound page begun after this verdict
            // (TabletReforgeGuards::DecideWithdrawalClick).
            MarkBoundPage(c);
            stashStage_ = StashStage::CheckTabletTooltip; stashActionAt_ = now;
            status_ = Msg::TrF("status_text_verified");
            return;
        }
        if (stashStage_ == StashStage::CheckTabletTooltip) {
            if (!stashPendingItem_ || !SameBagContents(bag, stashExpectedBag_)) {
                Stop(Msg::TrF("stop_properties_changed")); return;
            }
            // Also after the verdict, before the click: a look, a copy or a verdict from before the pause
            // never decides.
            if (hoverPaused_) { HoverLost(now); return; }
            if (!CursorAtHover()) { HoverLost(now); return; }
            if (!pendingCleared_) {
                switch (LookAtHoveredItem(c, now, stashActionAt_)) {
                    case HoverVerdict::Pending: case HoverVerdict::Stopped: return;
                    case HoverVerdict::Moved: HoverLost(now); return;
                    case HoverVerdict::Copying:
                        stashStage_ = StashStage::WaitTabletClipboard; stashActionAt_ = now;
                        return;
                    case HoverVerdict::Sanctified: LeaveSanctifiedTablet(now); return;
                    case HoverVerdict::NotSanctified: break;
                }
                pendingCleared_ = true;   // proven not Sanctified: the next ticks only revalidate and click
                // As after the copied text: the click waits for a scan begun after this verdict.
                MarkBoundPage(c);
            }
            const auto match = ReadBoundPage(c, stashCategories_[stashCategory_]);
            const auto item = std::find_if(match.inventory.Items.begin(), match.inventory.Items.end(), [&](const auto& entry) {
                return entry.Address == stashPendingItem_->address;
            });
            // The tablet's mods are read again now: the game reuses the memory of an item that moved.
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
                    if (ReselectGonePage(now)) return;
                    status_ = Msg::TrF("status_wait_revalidate");
                    if (stashInventoryId_ > 0) RequestScan(c, stashInventoryId_);
                    return;
                case TabletReforgeGuards::WithdrawalGate::ReadPageAgain:
                    // Another tablet (or none) lies in the checked cell now: whatever is there is checked
                    // from the start.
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
            // The scan stamp can advance while the tooltip is read: the transfer is judged from the newest
            // unchanged bag.
            stashBagStamp_ = snapshot.ScanStamp;
            if (!ClickStashControl(c, *point, true, {stashTargets_->grid}, 0, kStashTabletHoverMs)) {
                Stop(Msg::TrF("stop_ctrl_click")); return;
            }
            // A retry of this withdrawal needs a scan begun after this click.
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
                // No retry without the page shown by a scan begun after the first click.
                if (stashInventoryId_ > 0 && !pageSight_.ShownSinceMark()) RequestScan(c, stashInventoryId_);
                if (page.state != TabletStashPageMatchState::Matched || !retryPoint || !pageSight_.ShownSinceMark())
                    return false;
                // Still the checked tablet, in the cell the first click was sent to.
                if (stillPresent->SlotX != stashPulledX_ || stillPresent->SlotY != stashPulledY_) return false;
                bool identityRead = false;
                const auto current = Identity(c, page.inventory.InventoryId, *stillPresent, nullptr, &identityRead, true);
                if (!identityRead || !SameIdentity(current, *stashPendingItem_)) return false;
                // A first click that reached the game without its Ctrl picked the tablet up: the retry would
                // put it down again.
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
            // The bag must have received the hovered tablet itself, never merely one of the same kind. Its
            // mods may need one more reading.
            if (!received.modsKnown && now - stashActionAt_ < std::chrono::milliseconds(2250)) {
                status_ = Msg::TrF("status_wait_withdrawal");
                RequestScan(c, 1);
                return;
            }
            if (!stashPendingItem_ || !received.identified || !SameIdentity(received, *stashPendingItem_) ||
                exclusions_.Excluded(received)) {
                Stop(Msg::TrF("stop_withdraw_mismatch")); return;
            }
            if (!CursorProvenEmpty(c)) return;
            stashSessionAddresses_.insert(additions.begin()->first);
            // The cached page drops the emptied cell instead of a new UI walk, and a stash reading that still
            // lists the withdrawn tablet never offers it again.
            if (stashTargets_) EraseOccupiedSlot(*stashTargets_, stashPulledX_, stashPulledY_);
            stashSkippedAddresses_.insert(stashPendingItem_->address);
            hoverItem_ = 0;   // the next tablet starts its own hover budget
            stashExpectedBag_ = bag; stashPendingItem_.reset(); stashPullRetries_ = 0; stashStage_ = StashStage::ReadPage;
            stashActionAt_ = now;
            // A pause during this withdrawal: the page shown now is not known.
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
                    // Into the stash, not onto the mouse cursor (a click without Ctrl picks the item up).
                    if (!CursorProvenEmpty(c)) return;
                    stashSessionAddresses_.erase(address);
                    stashExpectedBag_ = bag; stashDepositItem_.reset(); stashStage_ = StashStage::Deposit;
                    stashActionAt_ = now;
                    status_ = Msg::TrF("status_returning");
                } else {
                    // A newer scan may still precede the queued click or the server's update: an unchanged
                    // bag is no refusal yet.
                    RequestScan(c, 1);
                    if (now - stashActionAt_ < std::chrono::milliseconds(2250)) return;
                    if (fresh && SameBagContents(bag, stashExpectedBag_) && stashDepositRetries_ == 0) {
                        const auto pending = std::find_if(snapshot.Value.Items.begin(), snapshot.Value.Items.end(),
                            [&](const auto& entry) { return entry.Address == address; });
                        if (pending != snapshot.Value.Items.end() && inputPhase_ == InputPhase::Idle) {
                            if (!CursorProvenEmpty(c)) return;   // waiting (or stopped)
                            // The proof's cursor scans leave the bag a kept copy without geometry: the
                            // retry's rectangle needs a measured one.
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
                // The final return empties the whole bag, other items included.
                if (!stashDepositIneligibleOnly_) return true;
                return BagTabletReturns(bag, entry);
            });
            if (tablet == snapshot.Value.Items.end()) {
                if (stashDepositIneligibleOnly_) {
                    stashDepositIneligibleOnly_ = false;
                    stashDepositInit_ = false;
                    stashExpectedBag_ = bag;
                    // After the Ctrl-clicks the game may show another page or another subtab's pane.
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

            // The game places a Ctrl-clicked item in the open stash by itself: no category or page needs to
            // be selected here.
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
    // No SDK call here: the host may be unloading the DLL, and it clears the scan flags itself. Nothing may
    // throw (a destructor that throws ends POEFixer).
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
            debugFailed_ = !debugLog_;
            if (debugFailed_) { debugStatus_ = Msg::TrF("status_debug_open_failed"); return; }
            debugStarted_ = Clock::now();
            debugPace_.Begin();
            debugRecording_ = true;
            debugLog_ << "TabletReforge live debug capture " << PluginVersion() << "\n"
                << "Started manually from Diagnostics. Samples every " << TabletReforgeGuards::kDebugSampleMs
                << " ms while a cycle runs and shortly after it, else every " << TabletReforgeGuards::kDebugIdleSampleMs
                << " ms, until Stop is pressed or the file holds " << TabletReforgeGuards::kDebugFileLimitMb << " MB.\n";
            debugStatus_ = Msg::TrF("status_debug_started");
        } catch (...) {
            debugRecording_ = false;
            debugFailed_ = true;
            debugStatus_ = Msg::TrF("status_debug_start_failed");
        }
    }
    void StopDebugCapture() { EndDebugCapture("Capture stopped manually.", Msg::TrF("status_debug_saved")); }
    // No key: no recording was started.
    const Msg::Line& DebugStatus() const { return debugStatus_; }
    bool DebugFailed() const { return debugFailed_; }
    bool Running() const { return phase_ != Phase::Idle; }
    bool StashCycleActive() const { return stashCycle_ && stashStage_ != StashStage::Finished; }
    bool Busy() const {
        if (pending_ || Running()) return true;
        return stashCycle_ && stashStage_ != StashStage::Idle && stashStage_ != StashStage::Finished;
    }
    // Draw it with Msg::Render(Status(), lookup), the lookup asking for TextKey(key).
    const Msg::Line& Status() const { return status_; }
    // The key whose text the running (or last) cycle shows for a status key (RelicTexts.h).
    const char* TextKey(const char* key) const { return RelicCycle() ? Msg::RelicKey(key) : key; }
    CycleKind Kind() const { return cycleKind_; }
    // The SDK call a refused Start found missing (nullptr: none), for the plugin's log line.
    const char* MissingHostCapability() const { return missingCapability_; }
    int NeededHostVersion() const { return RelicCycle() ? kRelicHostVersion : TabletReforgeGuards::kRequiredHostVersion; }
    void Stop(Msg::Line reason) {
        if (debugRecording_ && !failedStashWalk_.empty() && !pluginDirectory_.empty())
            WriteStashDiscoveryDump(pluginDirectory_, failedStashWalk_, failedStashWalkBudget_, "at the stop",
                                    failedStashWalkStats_, failedStashWalkVerdict_);
        failedStashWalk_.clear();
        SettleClipboardSnapshot();
        hoverPaused_ = false; tooltipAbsent_ = false; pendingCleared_ = false;
        tooltipConfirmDue_ = false; tooltipJudge_.DropBaseline();
        ResetCursorProof(); benchClosedReadings_ = 0;
        ReleaseInput(); ReleaseWorldClick(); phase_ = Phase::Idle; pending_ = false; targets_.reset(); stashTargets_.reset();
        tabSelection_.Reset();
        pausedClick_ = TabletReforgeGuards::PausedClick::None; proveCursorBeforeClick_ = false; pullAfterPause_ = false;
        UnbindStashPage();
        stashCycle_ = false; stashInputMode_ = false; stashStage_ = StashStage::Idle; stepStage_ = StashStage::Idle;
        stepClock_.Reset();
        stashDepositIneligibleOnly_ = false; stashFromExhaustion_ = false;
        ReleaseScanFlags();
        scans_.Reset();
        stashPendingItem_.reset(); status_ = std::move(reason);
    }
    void Reset() { Stop(Msg::TrF(kIdleStatus)); cycleKind_ = CycleKind::Tablets; }
    // OnEnable (disabling = false) / OnDisable (true). It also clears the StashObjects scan flag on the host,
    // whatever set it.
    void Reset(const PluginSDK::Context* c, bool disabling) {
        if (c) ctx_ = c;
        Reset();
        if (disabling) SettleClipboardBeforeLeaving();
        if (c) c->Overlay.SetEntityScanFlags(0);
    }
    // Every frame of a cycle whose drawing has stopped (CycleGuards.h DrawingWatch): Tick does not run, so
    // what a click in flight holds goes up here. A stash step then goes on when Tick runs again, as after a
    // lost focus (TickStash, OnStashResume); a bench pass ends by its deadline_. Esc stops the cycle, as in
    // Tick.
    void DrawingStopped() {
        const auto now = Clock::now();
        if (inputPhase_ != InputPhase::Idle || worldClickPhase_ != WorldClickPhase::Idle) {
            ReleaseHeldInputForPause();
            if (stashStage_ != StashStage::ForgePass) {
                stepClock_.Pause(now);
                ResetCursorProof();
            }
        }
        const bool escDown = (::GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        if (!escDown) escUpSinceOwnEscape_ = true;
        if (Busy() && TabletReforgeGuards::IsUserEscape(escDown, ownEscapeSent_, MsBetween(ownEscapeAt_, now),
                                                        escUpSinceOwnEscape_))
            Stop(Msg::TrF("stop_esc"));
    }
    void RequestStashCycle(const PluginSDK::Context* c, const std::vector<TabletHelperConfig::TypeConfig>& typeRules,
                           uint8_t rarityMask, int transferDelayMs, int pulseMs,
                           const std::string& tabletTabName = {}) {
        if (Busy() || stashCycle_) return;
        cycleKind_ = CycleKind::Tablets;
        if (!HostCanRun(c)) return;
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
        BeginCycle(c, transferDelayMs, pulseMs);
        stashTypeRules_ = typeRules;
        stashTabName_ = tabletTabName;
        stashRarityMask_ = rarityMask;
        RequestStashObjectScan(c);
        // A POEFixer window in front is hidden, or the player asked to close it, by the first tick
        // (DismissHostWindowForCycle).
        status_ = Msg::TrF("status_starting");
    }
    // The relics of the bag, by `rules`: no stash, no entity scan. The speed setting is the tablets'.
    void RequestRelicCycle(const PluginSDK::Context* c, const RelicRules& rules, int transferDelayMs, int pulseMs) {
        if (Busy() || stashCycle_) return;
        cycleKind_ = CycleKind::BagRelics;
        if (!HostCanRun(c)) return;
        if (!AnyRelicKind(rules)) { status_ = Msg::TrF("status_relic_select_kind"); return; }
        BeginCycle(c, transferDelayMs, pulseMs);
        relicRules_ = rules;
        relicTrios_ = 0;
        status_ = Msg::TrF("status_starting");
    }
private:
    // The host has every call the cycle needs and a character is in the game; else the status says what is
    // missing.
    bool HostCanRun(const PluginSDK::Context* c) {
        TabletReforgeGuards::HostCapabilities capabilities;
        capabilities.inventorySnapshots = c->Inventory.ReadSnapshot(1).Supported;
        capabilities.stashTabs = c->Game.HasStashTabs();
        capabilities.stashObjects = c->Game.HasStashObjects();
        capabilities.entityScanFlags = c->Overlay.HasEntityScanFlags();
        capabilities.controlNames = c->Ui.HasControlNames();
        capabilities.automationFlag = c->Game.HasHostAutomationFlag();
        capabilities.infoWindows = c->Overlay.HasInfoWindows();
        missingCapability_ = TabletReforgeGuards::FirstMissingCapability(capabilities);
        // An older host says "not mirrored" of every item (RelicReforge.h kRelicHostVersion).
        if (!missingCapability_ && RelicCycle() && !c->Inventory.HasAllModValues())
            missingCapability_ = "Inventory.ReadItemMods with the mirrored flag";
        if (missingCapability_) {
            status_ = Msg::TrF("stop_host_too_old", { { "version", std::to_string(NeededHostVersion()) } });
            return false;
        }
        if (!c->Game.IsInGame() || !c->Game.GetGameWindow()) {
            status_ = Msg::TrF("status_start_needs_game");
            return false;
        }
        return true;
    }
    // Everything a cycle of either kind starts from; the caller sets its own choices after it.
    void BeginCycle(const PluginSDK::Context* c, int transferDelayMs, int pulseMs) {
        stashCycle_ = true; stashStage_ = StashStage::PendingStart;
        stashStartChecked_ = false; stashActionAt_ = Clock::now();
        UnbindStashPage();
        pageLoss_.Reset();
        stashPageRefreshAt_ = {}; stashMatchFailedAt_ = {};
        stashSessionAddresses_.clear();   // never seeded from the bag (ReforgeInputs.h)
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
        stashResumeForDeposit_ = false;
        stashCategory_ = stashPage_ = 0;
        stashPendingItem_.reset(); stashFromExhaustion_ = false;
        stashDepositIneligibleOnly_ = false; stashDepositInit_ = false; stashDepositItem_.reset();
        inputTransferDelayMs_ = TabletReforgeDefaults::EffectiveTransferDelayMs(transferDelayMs);
        inputPulseMs_ = std::clamp(pulseMs, 12, 40);
        area_ = c->Game.GetAreaChangeCounter(); window_ = c->Game.GetGameWindow();
        ctx_ = c;
        stepStage_ = StashStage::Idle; stepClock_.Reset();   // the first TickStash starts the step clock
        pausedClick_ = TabletReforgeGuards::PausedClick::None; proveCursorBeforeClick_ = false; pullAfterPause_ = false;
        hoverItem_ = 0;
        benchClicks_.Reset(); stashClicks_.Reset(); tabSelection_.Reset(); hoverTries_.Reset();
        subtabClicks_.Reset(); uiClickAborts_.Reset(); subtabClickAt_ = {}; tabletsSubtabButton_.reset();
        lastTabletWalk_ = TabletReforgeGuards::TabletWalk::Unjudged;
        stashDiscoveryWritten_ = false;
        rejectedTabs_.clear(); failedStashWalk_.clear(); lastStashWalk_ = {};
        benchWalkAt_ = {}; benchOffWhenEmpty_ = false;
    }
public:
    void Tick(const PluginSDK::Context* c, const std::filesystem::path& directory) {
        ctx_ = c;
        if (pluginDirectory_ != directory) pluginDirectory_ = directory;
        if (clipboardSettlePending_) ApplyClipboardSettle();   // a stopped check's copy still to come
        RecordDebugSample(c);
        // Every frame of a cycle sees the bag's latest reading first: the memo tells a kept copy from the
        // scan it copies only when it saw that scan.
        if (Busy() && c->Game.IsInGame()) ReadBag(c);
        PumpScans(c);
        const auto now = Clock::now();
        const bool escDown = (::GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        if (!escDown) escUpSinceOwnEscape_ = true;
        if (Busy() && TabletReforgeGuards::IsUserEscape(escDown, ownEscapeSent_, MsBetween(ownEscapeAt_, now),
                                                        escUpSinceOwnEscape_)) {
            Stop(Msg::TrF("stop_esc")); return;
        }
        if (Busy() && (!c->Game.IsInGame() || c->Game.GetAreaChangeCounter() != area_ || c->Game.GetGameWindow() != window_)) {
            Stop(Msg::TrF("stop_window_area")); return;
        }
        // Another POEFixer automation drives the game's input: the cycle stops at once rather than resume
        // later on a bag, a stash page and a bench that automation may have changed.
        if (Busy() && c->Game.IsHostAutomationActive()) { Stop(Msg::TrF("stop_other_automation")); return; }
        if (!c->Game.IsInGame()) return;
        if (stashCycle_ && stashStage_ != StashStage::Idle && stashStage_ != StashStage::ForgePass &&
            stashStage_ != StashStage::Finished) {
            TickStash(c, directory); return;
        }
        if (!Busy()) return;
        // The bench pass stops when the game loses the focus; a pending start waits for it.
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
            // WaitBenchOpen found the controls a frame ago: walked again only when they no longer serve.
            if ((!targets_ || !Ready(c)) && (!AttachBench(c, directory) || !Ready(c))) {
                Stop(Msg::TrF("stop_bench_controls")); return;
            }
            const auto snapshot = ReadBag(c);
            if (!snapshot.Supported) { Stop(Msg::TrF("stop_no_snapshots")); return; }
            // The character walked to the bench since the bench's click, and a pause while it opened may have
            // ended with a click in the game.
            proveCursorBeforeClick_ = true;
            Wait(c, Phase::InitialScan, snapshot.ScanStamp);
            status_ = Msg::TrF("status_reading_inventory"); return;
        }
        if (!Running()) return;
        if (!Ready(c)) { Stop(Msg::TrF("stop_bench_closed")); return; }
        if (now > deadline_) { Stop(Msg::TrF("stop_no_confirmation")); return; }
        if (now - actionAt_ < std::chrono::milliseconds(PhaseDelayMs())) return;
        const auto snapshot = ReadBag(c);
        if (!snapshot.Ready || snapshot.ScanStamp == stamp_) return;
        if (snapshot.AreaChangeCounter != area_) { Stop(Msg::TrF("stop_stale_inventory")); return; }
        const auto& inv = snapshot.Value;
        if (inv.TotalBoxesX != 12 || inv.TotalBoxesY != 5) { Stop(Msg::TrF("stop_grid_hidden")); return; }
        // A kept copy hides nothing (CycleGuards.h BagReadingMemo): only a scan of the bag that found its
        // grid hidden stops the pass.
        if (bagSight_.panel == TabletReforgeGuards::BagPanel::Unknown) { RequestScan(c, 1); return; }
        if (bagSight_.panel != TabletReforgeGuards::BagPanel::Open || !bagSight_.drawn) {
            Stop(Msg::TrF("stop_grid_hidden")); return;
        }
        const auto& bag = Bag(c, inv, snapshot.AreaChangeCounter, snapshot.ScanStamp);
        if (RelicCycle() && TickRelics(c, snapshot, bag, now)) return;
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
            // An item held on the cursor would be swapped by the Ctrl-click.
            if (TabletReforgeGuards::RunPendingCursorProof(proveCursorBeforeClick_, false, true)) {
                if (!CursorProvenEmpty(c)) return;   // waiting (or stopped); deadline_ bounds the pass
                proveCursorBeforeClick_ = false;
            }
            const auto target = batches_[batch_][item_];
            const ReforgeItem* planned = FindPlannedTablet(bag, target);
            const auto item = std::find_if(inv.Items.begin(), inv.Items.end(),
                [&](const auto& i) { return planned && i.Address == planned->address; });
            if (item == inv.Items.end()) { Stop(Msg::TrF("stop_tablet_missing")); return; }
            // The click's rectangle comes from a reading that measured the grid, never a kept copy.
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
            // Into the bench, not onto the mouse cursor (a click whose Ctrl did not reach the game picks the
            // tablet up).
            if (!CursorProvenEmpty(c)) return;
            transferMismatchAt_ = {}; transferMismatchScans_ = 0;
            expected_ = std::move(desired);
            ++item_;
            if (RelicCycle()) { EnterRelicStep(c, item_ == 3 ? Phase::RelicAccept : Phase::RelicHover, now); return; }
            phase_ = item_ == 3 ? Phase::Forge : Phase::Transfer;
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
            // The result is remembered by its mods so that it never becomes an input again this cycle. Its
            // mods are read again now, never taken from a kept reading (the game reuses a consumed input's
            // memory for the result), and the bag's own reading must agree with them.
            const auto resultEntry = std::find_if(inv.Items.begin(), inv.Items.end(), [&](const auto& i) {
                return i.Address == additions.begin()->first;
            });
            if (resultEntry == inv.Items.end()) { Stop(Msg::TrF("stop_unexpected_result")); return; }
            const auto result = Identity(c, kBagInventoryId, *resultEntry, nullptr, nullptr, true);
            if (!result.modsKnown) { RequestScan(c, 1); return; }
            if (!SameIdentity(result, additions.begin()->second)) { RequestScan(c, 1); return; }
            const bool expectedResult = RelicCycle() ? IsRelicResult(result, batches_[batch_])
                : TabletCategory(result) == TabletCategory(batches_[batch_][0]) &&
                    result.rarity == batches_[batch_][0].rarity;
            if (!expectedResult) {
                Stop(Msg::TrF("stop_unexpected_result")); return;
            }
            if (!CursorProvenEmpty(c)) return;   // nothing else came onto the mouse cursor
            exclusions_.AddResult(result);
            if (EndOfPass(cycleKind_) == PassEnd::Finish) {
                ++relicTrios_;
                expected_ = bag;
                NextRelicTrio(c, bag, now);
                return;
            }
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
