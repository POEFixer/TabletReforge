#pragma once
// The cycle's pure decisions: input safety, readings, clipboard, stash tab and settings file. No SDK and no
// Win32 here, so tests/CycleGuardsTests.cpp runs them without the game.
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <algorithm>
#include <string_view>
#include <vector>

namespace TabletReforgeGuards {
using Clock = std::chrono::steady_clock;

// A step that waits without sending input stops after this long with the game in front.
inline constexpr int kStepTimeoutMs = 20000;
// A loop that sends input (a world click, the Tablet tab, one stash tablet hovered again) stops after this
// many attempts.
inline constexpr int kMaxClickAttempts = 8;
// How far (px) the cursor may be from the point it was moved to when a button goes down.
inline constexpr long kCursorTolerancePx = 2;
// How long a world click waits for a fresh reading of the item held on the mouse cursor.
inline constexpr int kCursorCheckTimeoutMs = 2000;
// How long the status window stays on screen after a cycle ends, so its last line is readable.
inline constexpr int kStatusLingerMs = 6000;
// The player moved at least this far (world units) since the previous look: the click that sent him to the
// stash or the bench is still being carried out.
inline constexpr float kWalkingDistance = 10.0f;
// The host's inventory id of the item held on the mouse cursor (Cursor1).
inline constexpr int kCursorInventoryId = 13;

// The cursor is still where the click moved it (both in the same screen coordinates).
inline bool CursorWithin(long cursorX, long cursorY, long targetX, long targetY,
                         long tolerance = kCursorTolerancePx) {
    return std::labs(cursorX - targetX) <= tolerance && std::labs(cursorY - targetY) <= tolerance;
}

inline bool Walked(float fromX, float fromY, float toX, float toY, float distance = kWalkingDistance) {
    const float dx = toX - fromX, dy = toY - fromY;
    return dx * dx + dy * dy >= distance * distance;
}

// The clock of one cycle step. Paused time (the game not in front) does not count.
class StepClock {
public:
    // The cycle ends or a new one begins: a pause the old one ended in must not count for the next.
    void Reset() { since_ = pausedAt_ = {}; paused_ = false; }
    void Restart(Clock::time_point now) { since_ = now; paused_ = false; }
    void Pause(Clock::time_point now) {
        if (!paused_) { paused_ = true; pausedAt_ = now; }
    }
    // The time the pause lasted (zero when the clock was not paused).
    Clock::duration Resume(Clock::time_point now) {
        if (!paused_) return Clock::duration::zero();
        const auto span = now > pausedAt_ ? now - pausedAt_ : Clock::duration::zero();
        since_ += span;
        paused_ = false;
        return span;
    }
    bool Paused() const { return paused_; }
    int64_t ElapsedMs(Clock::time_point now) const {
        const auto end = paused_ ? pausedAt_ : now;
        return std::chrono::duration_cast<std::chrono::milliseconds>(end - since_).count();
    }
    bool Expired(Clock::time_point now, int limitMs = kStepTimeoutMs) const { return ElapsedMs(now) >= limitMs; }

private:
    Clock::time_point since_{}, pausedAt_{};
    bool paused_ = false;
};

// Moves a wall-clock window or deadline of a stash step (2250 ms from a click, 2 s for the copied text)
// forward by a pause; an unset one ({}) stays unset. Otherwise a click delivered right before the player
// switched windows would be judged unconfirmed on the first tick back, before any bag reading taken after the
// pause.
inline Clock::time_point ShiftedForPause(Clock::time_point at, Clock::duration paused) {
    if (at == Clock::time_point{} || paused <= Clock::duration::zero()) return at;
    return at + paused;
}

class AttemptBudget {
public:
    void Reset() { used_ = 0; }
    void Count() { ++used_; }
    int Used() const { return used_; }
    bool Exhausted(int cap = kMaxClickAttempts) const { return used_ >= cap; }

private:
    int used_ = 0;
};

// The item on the mouse cursor before a world click (a plain left click on the floor drops it). Only readings
// with a scan stamp other than the one seen at Begin count, and Empty needs kCursorFreshReadings of them: the
// host runs one scan at a time, so the second began after the first was published, while the first may have
// been running at Begin. Any fresh reading with an item refuses at once.
inline constexpr int kCursorFreshReadings = 2;
enum class CursorHold { Waiting, Empty, Held, TimedOut };
class CursorHoldCheck {
public:
    void Begin(uint64_t latestStamp) { last_ = latestStamp; fresh_ = 0; }
    CursorHold Observe(bool ready, bool sameArea, uint64_t stamp, size_t itemCount, bool timedOut) {
        if (ready && sameArea && stamp != 0 && stamp != last_) {
            last_ = stamp;
            ++fresh_;
            if (itemCount) return CursorHold::Held;
            if (fresh_ >= kCursorFreshReadings) return CursorHold::Empty;
        }
        return timedOut ? CursorHold::TimedOut : CursorHold::Waiting;
    }
    int Fresh() const { return fresh_; }

private:
    uint64_t last_ = 0;
    int fresh_ = 0;
};

// Keeps at most one targeted scan request outstanding. The host holds ONE pending request
// (GameClient::RequestInventoryScan): a request for another id made before its worker ran replaces it, so two
// ids asked for in one frame starve the first. The next id goes out only once the outstanding one was
// answered (its reading carries another scan stamp).
// The host also loses requests: a pending full scan (QuickStash, Tablet Helper, NinjaPricer ask for one every
// 100-150 ms) absorbs a targeted one, anyone's later request replaces it, host automation suppresses plugin
// scans. So an unanswered id is sent again every kResendMs and given up after kAnswerWindowMs (an id the host
// does not publish).
// Ids wait in the order they were first wanted; one wanted again while outstanding is asked for again after
// the answer, for a reading newer than the one in flight.
class ScanSequencer {
public:
    static constexpr int kResendMs = 64;
    static constexpr int kAnswerWindowMs = 320;

    void Want(int id) {
        if (id == 0) return;
        if (std::find(wanted_.begin(), wanted_.end(), id) == wanted_.end()) wanted_.push_back(id);
    }
    // Settles the outstanding request and returns the id to send now (the next one, or the outstanding one
    // again), 0 for none. stampOf(id): the scan stamp of that id's latest reading, 0 for none.
    template <class StampOf> int Pump(Clock::time_point now, StampOf&& stampOf) {
        if (outstanding_) {
            const bool answered = stampOf(outstanding_) != outstandingStamp_;
            if (!answered && now - firstSentAt_ < std::chrono::milliseconds(kAnswerWindowMs)) {
                if (now - sentAt_ < std::chrono::milliseconds(kResendMs)) return 0;
                sentAt_ = now;
                return outstanding_;
            }
            outstanding_ = 0;
        }
        if (wanted_.empty()) return 0;
        const int id = wanted_.front();
        wanted_.erase(wanted_.begin());
        outstanding_ = id;
        outstandingStamp_ = stampOf(id);
        sentAt_ = firstSentAt_ = now;
        return id;
    }
    int Outstanding() const { return outstanding_; }
    bool Wanted(int id) const { return std::find(wanted_.begin(), wanted_.end(), id) != wanted_.end(); }
    void Reset() { wanted_.clear(); outstanding_ = 0; outstandingStamp_ = 0; }

private:
    std::vector<int> wanted_;
    int outstanding_ = 0;
    uint64_t outstandingStamp_ = 0;
    Clock::time_point sentAt_{}, firstSentAt_{};
};

// The keys and buttons held right now (GetAsyncKeyState). The plugin presses the LEFT Ctrl and the left
// button, so each has a field of its own. Only what changes a click is read: any other key may be a game
// binding, a key a driver reports held, or an IME's.
struct HeldInput {
    bool leftCtrl = false, rightCtrl = false, shift = false, alt = false, win = false;
    bool leftButton = false, rightButton = false;
    bool otherButton = false;   // the middle button or a side button (X1, X2)
};
// The user holds something that would change or misplace the click the plugin is about to press.
inline bool ForeignInputHeld(const HeldInput& held, bool ownCtrl, bool ownButton) {
    if (held.shift || held.alt || held.win || held.rightCtrl || held.rightButton || held.otherButton) return true;
    if (held.leftCtrl && !ownCtrl) return true;
    if (held.leftButton && !ownButton) return true;
    return false;
}
// Anything held at all: an Escape or a Ctrl+C is sent only with every key and button up (Alt+Esc
// switches windows, Ctrl+Esc opens the Start menu, Shift+Esc reaches the game differently).
inline bool AnyKeyOrButtonHeld(const HeldInput& held) { return ForeignInputHeld(held, false, false); }
// Checked right before the button goes down: a tap of the left Ctrl by the player releases the plugin's too,
// and the click would reach the game as a plain one, which picks the item up onto the cursor.
inline bool OwnCtrlLost(const HeldInput& held, bool ownCtrl) { return ownCtrl && !held.leftCtrl; }

// The cursor left the stash tablet being checked before its tooltip or copied text was read. After a pause
// since the hover the tablet is hovered again; otherwise the player took the mouse, and the cycle stops.
enum class HoverLoss { Rehover, Stop };
inline HoverLoss DecideHoverLost(bool pausedSinceHover) {
    return pausedSinceHover ? HoverLoss::Rehover : HoverLoss::Stop;
}

// A button that goes down now reaches the game, not a POEFixer window laid over it (an info window, the menu)
// or another program.
inline bool ClickTargetIsGame(uintptr_t rootUnderCursor, uintptr_t gameWindow) {
    return gameWindow != 0 && rootUnderCursor == gameWindow;
}

// The stop key: Esc held by the user. The plugin's own Esc (closing the stash or the bench) goes down and up
// in one SendInput, so GetAsyncKeyState shows it for a moment at most. Esc is the user's once it was read up
// after the plugin's own (seenUpSinceOwnEscape), and in any case kOwnEscapeIgnoreMs after it: a tap right
// after the plugin's Esc must still stop the cycle.
inline constexpr int kOwnEscapeIgnoreMs = 50;
inline bool IsUserEscape(bool escDown, bool ownEscapeSent, int64_t msSinceOwnEscape, bool seenUpSinceOwnEscape) {
    if (!escDown) return false;
    if (!ownEscapeSent || seenUpSinceOwnEscape) return true;
    return msSinceOwnEscape < 0 || msSinceOwnEscape >= kOwnEscapeIgnoreMs;
}

// Whether a UI or item click goes on between two of its events. The game must be in front throughout; its
// controls must be live (controlsReady, which reads the interface) only until the button goes down. After
// that only the releases are left, sent whatever the interface shows: the click may itself have changed the
// controls (the stash shows the pane an item went to, the bench swaps its slots).
template <class ControlsReady>
bool ClickGoesOn(bool buttonWentDown, bool focusReady, ControlsReady&& controlsReady) {
    return focusReady && (buttonWentDown || controlsReady());
}

// How far a UI or item click had got when the game lost the focus (what the plugin holds goes up at once).
// With the button sent, the click may have reached the game. An interrupted click is never sent again as it
// was.
enum class PausedClick { None, BeforeButton, ButtonSent };
inline PausedClick DecidePausedClick(bool inFlight, bool buttonWentDown) {
    if (!inFlight) return PausedClick::None;
    return buttonWentDown ? PausedClick::ButtonSent : PausedClick::BeforeButton;
}

// A step of the stash's UI once the game is in front again. The click that brought it back may have switched
// the stash page, category, subtab or tab, so a step that reads or clicks the shown page starts again from
// the stash tab (the page bound again, the tablet hovered and checked again). A withdrawal whose button may
// have reached the game is only confirmed from the bag, without its retry click: the cell may be another
// page's now. The bag return goes on: it clicks only points of a fresh bag reading.
enum class StashResume { Continue, Renavigate, ConfirmWithdrawalOnly };
inline StashResume AfterStashPause(bool readsShownPage, bool awaitingWithdrawal, PausedClick withdrawalClick) {
    if (awaitingWithdrawal)
        return withdrawalClick == PausedClick::BeforeButton ? StashResume::Renavigate : StashResume::ConfirmWithdrawalOnly;
    return readsShownPage ? StashResume::Renavigate : StashResume::Continue;
}
// Any stash step after a pause, the world steps included. The click that brought the game back may have
// picked an item up, so the cursor is always proven empty before the next click on the stash, the bag or the
// bench (proveCursor). Only a step of the stash's UI (stashUi) may have to resume elsewhere.
struct StashPauseOutcome {
    bool proveCursor = true;
    StashResume resume = StashResume::Continue;
};
inline StashPauseOutcome AfterAnyStashPause(bool stashUi, bool readsShownPage, bool awaitingWithdrawal,
                                            PausedClick withdrawalClick) {
    StashPauseOutcome outcome;
    if (stashUi) outcome.resume = AfterStashPause(readsShownPage, awaitingWithdrawal, withdrawalClick);
    return outcome;
}
// A pending cursor proof (after a pause, or once the stash opened or a bench pass began: the character
// walked, and a click in the game may have picked an item up) runs before any step of the stash's UI and
// before the bench pass's transfer. World clicks prove the cursor themselves.
inline bool RunPendingCursorProof(bool pending, bool stashUiStep, bool benchTransfer) {
    return pending && (stashUiStep || benchTransfer);
}

// Who wrote the clipboard's current content: the owner window's process against the game's.
// Unknown when either is not known (a program may write the clipboard without an owner window).
enum class ClipboardWriter { Game, Other, Unknown };
inline ClipboardWriter ClassifyClipboardWriter(uint32_t ownerPid, uint32_t gamePid) {
    if (ownerPid == 0 || gamePid == 0) return ClipboardWriter::Unknown;
    return ownerPid == gamePid ? ClipboardWriter::Game : ClipboardWriter::Other;
}

// The game's copied item text divides its sections with lines of eight dashes, in every client language.
inline bool LooksLikeGameItemText(std::string_view text) {
    return text.find("--------") != std::string_view::npos;
}
// The only content the user's clipboard snapshot may be put back over: the game's copy of the hovered tablet,
// by its item-text shape and its base name, whose writer is not known to be another program. Anything else
// that came after the plugin's Ctrl+C (another program's text, the game's copy of another item made by the
// player's or a price checker's own Ctrl+C) is the user's and stays. The game's window as writer proves
// nothing alone: it writes the player's own Ctrl+C too.
inline bool IsHoveredTabletCopy(ClipboardWriter writer, bool looksLikeItemText, bool namesHoveredBase) {
    return writer != ClipboardWriter::Other && looksLikeItemText && namesHoveredBase;
}

// What becomes of the snapshot taken before the plugin's Ctrl+C when the check ends early (a stop, a lost
// hover, a pause):
// - clipboard unchanged: the game may still copy (it handles the keys late when it stalls), so Wait until the
//   late-copy window closes, then Drop;
// - another program wrote last: the user's, Drop;
// - the tablet's copy was read, judged and recorded (recordedAfterCopy, after a busy restore): Restore only
//   while the clipboard holds exactly it;
// - a change not recorded: Restore only when its text is the tablet's copy (textIsTabletCopy,
//   IsHoveredTabletCopy); one first seen after the window closed is never taken for it.
// lateWindowClosed comes from LateCopyWindowClosed. textReadBusy: another program held the clipboard open, so
// there is no verdict on the text and the snapshot waits until the retry deadline. Restore goes over the
// recorded copy's sequence when there is one, else over the one read with the text.
enum class ClipboardSettle { None, Drop, Restore, Wait };
inline ClipboardSettle DecideClipboardSettle(bool snapshotValid, uint32_t sequenceBeforeCopy,
                                             uint32_t recordedAfterCopy, uint32_t sequenceNow,
                                             ClipboardWriter writer, bool textIsTabletCopy, bool lateWindowClosed,
                                             bool textReadBusy = false, bool retryDeadlinePassed = false) {
    if (!snapshotValid) return ClipboardSettle::None;
    if (sequenceNow == sequenceBeforeCopy) return lateWindowClosed ? ClipboardSettle::Drop : ClipboardSettle::Wait;
    if (writer == ClipboardWriter::Other) return ClipboardSettle::Drop;
    if (recordedAfterCopy != 0 && recordedAfterCopy != sequenceBeforeCopy)
        return sequenceNow == recordedAfterCopy ? ClipboardSettle::Restore : ClipboardSettle::Drop;
    if (lateWindowClosed) return ClipboardSettle::Drop;
    if (textReadBusy) return retryDeadlinePassed ? ClipboardSettle::Drop : ClipboardSettle::Wait;
    return textIsTabletCopy ? ClipboardSettle::Restore : ClipboardSettle::Drop;
}

// The same rule once the check itself has read the copied text.
enum class ClipboardAction { Drop, Restore };
inline ClipboardAction AfterCopiedTextRead(ClipboardWriter writer, bool looksLikeItemText, bool namesHoveredBase) {
    return IsHoveredTabletCopy(writer, looksLikeItemText, namesHoveredBase) ? ClipboardAction::Restore
                                                                            : ClipboardAction::Drop;
}

// The game's copy of a tablet is a few KB: a larger text is never it and is not read into the plugin's
// memory.
inline constexpr size_t kCopiedTextLimitBytes = size_t{64} * 1024;
inline bool CopiedTextFits(size_t bytes) { return bytes <= kCopiedTextLimitBytes; }

// Only memory blocks (HGLOBAL) can be copied and put back as bytes. A format backed by another kind of
// handle, or a snapshot over the limit, is refused: the Ctrl+C fallback then stops with a message and sends
// nothing. Format ids are Win32's CF_* values (this header stays free of Windows.h).
inline constexpr size_t kClipboardSnapshotLimitBytes = size_t{8} * 1024 * 1024;
enum class ClipboardFormatKind { Copy, Synthesized, HandleBearing };
inline ClipboardFormatKind ClassifyClipboardFormat(uint32_t format, bool dibAvailable) {
    constexpr uint32_t kBitmap = 2, kMetafilePict = 3, kPalette = 9, kEnhMetafile = 14;
    constexpr uint32_t kOwnerDisplay = 0x80, kDspBitmap = 0x82, kDspMetafilePict = 0x83, kDspEnhMetafile = 0x8E;
    constexpr uint32_t kPrivateFirst = 0x200, kGdiObjectLast = 0x3FF;
    // Windows synthesizes CF_BITMAP from the DIB that is kept.
    if (format == kBitmap) return dibAvailable ? ClipboardFormatKind::Synthesized : ClipboardFormatKind::HandleBearing;
    if (format == kMetafilePict || format == kPalette || format == kEnhMetafile || format == kOwnerDisplay ||
        format == kDspBitmap || format == kDspMetafilePict || format == kDspEnhMetafile)
        return ClipboardFormatKind::HandleBearing;
    if (format >= kPrivateFirst && format <= kGdiObjectLast) return ClipboardFormatKind::HandleBearing;
    return ClipboardFormatKind::Copy;
}
inline bool ClipboardSnapshotFits(size_t totalBytes) { return totalBytes <= kClipboardSnapshotLimitBytes; }

struct ScreenRect { long left = 0, top = 0, right = 0, bottom = 0; };

// Whether the cycle may minimize this POEFixer window to hand the game the focus. Never the window that hosts
// the in-game overlay: in the host's combined mode the one main window is a layered popup over the game's
// client area, and the host restores it only once, so minimized again the overlay would be gone.
inline bool MayMinimizeHostWindow(bool layered, bool rectsValid, ScreenRect window, ScreenRect gameClient,
                                  long tolerance = kCursorTolerancePx) {
    if (layered || !rectsValid) return false;
    const bool coversGame = window.left <= gameClient.left + tolerance && window.top <= gameClient.top + tolerance &&
        window.right >= gameClient.right - tolerance && window.bottom >= gameClient.bottom - tolerance;
    return !coversGame;
}

inline bool StatusWindowVisible(bool cycleActive, bool everActive, int64_t msSinceActive,
                                int lingerMs = kStatusLingerMs) {
    return cycleActive || (everActive && msSinceActive >= 0 && msSinceActive < lingerMs);
}

// The full UI dump of a walk that found no Tablets subtab: only during a debug recording, once per cycle
// start.
inline bool ShouldWriteDiscoveryDump(bool debugRecording, bool alreadyWrittenThisCycle) {
    return debugRecording && !alreadyWrittenThisCycle;
}

// The debug recording takes a sample every kDebugSampleMs while a cycle runs and for kDebugAfterCycleMs after
// it, else every kDebugIdleSampleMs: a sample walks the game interface, and a recording left on must cost
// next to nothing. It ends by itself once its file holds kDebugFileLimitBytes.
inline constexpr int kDebugSampleMs = 293;
inline constexpr int kDebugIdleSampleMs = 3000;
inline constexpr int kDebugAfterCycleMs = 10000;
inline constexpr int kDebugFileLimitMb = 64;
inline constexpr int64_t kDebugFileLimitBytes = int64_t{kDebugFileLimitMb} * 1024 * 1024;
class DebugPace {
public:
    void Begin() { sampledAt_ = cycleSeenAt_ = {}; }
    // Asked on every tick of a recording; true: a sample is taken now.
    bool SampleDue(bool cycleRunning, Clock::time_point now) {
        if (cycleRunning) cycleSeenAt_ = now;
        const bool nearCycle = cycleSeenAt_ != Clock::time_point{} &&
            now - cycleSeenAt_ < std::chrono::milliseconds(kDebugAfterCycleMs);
        const auto interval = std::chrono::milliseconds(nearCycle ? kDebugSampleMs : kDebugIdleSampleMs);
        if (sampledAt_ != Clock::time_point{} && now - sampledAt_ < interval) return false;
        sampledAt_ = now;
        return true;
    }

private:
    Clock::time_point sampledAt_{}, cycleSeenAt_{};
};

// The SDK calls the cycle needs, each an optional HostAbi tail call: an older host answers them empty or
// false, so Start refuses with the POEFixer version to install instead of running a cycle that cannot see the
// stash or the other automations. The info windows are the newest of them (366).
inline constexpr int kRequiredHostVersion = 366;
struct HostCapabilities {
    bool inventorySnapshots = false, stashTabs = false, stashObjects = false, entityScanFlags = false;
    bool controlNames = false, automationFlag = false, infoWindows = false;
};
// nullptr when the host has every call; else the first missing one's SDK name (the log line).
inline const char* FirstMissingCapability(const HostCapabilities& c) {
    if (!c.inventorySnapshots) return "Inventory.ReadSnapshot";
    if (!c.stashTabs) return "Game.EnumerateStashTabs";
    if (!c.stashObjects) return "Game.EnumerateStashObjects";
    if (!c.entityScanFlags) return "Overlay.SetEntityScanFlags";
    if (!c.controlNames) return "Ui.GetControlName";
    if (!c.automationFlag) return "Game.IsHostAutomationActive";
    if (!c.infoWindows) return "Overlay.BeginInfoWindow";
    return nullptr;
}

// The stash just opened with its Tablets subtab found. The start checks (the bag's tablets returned first, a
// bag without a free cell refused) run once per cycle, whether the stash was open at Start or the cycle
// opened it; a stash reopened to return the bench results empties the bag anyway.
enum class StashOpenedNext { StartChecks, ReturnBag, ScanPages };
inline StashOpenedNext AfterStashOpened(bool startChecksDone, bool resumeForDeposit) {
    if (resumeForDeposit) return StashOpenedNext::ReturnBag;
    return startChecksDone ? StashOpenedNext::ScanPages : StashOpenedNext::StartChecks;
}

// The Tablet stash tab with the stash open. `isActive` is the host's StashTab.IsActive for the tab the
// setting picks: 1 it is shown, 0 another tab is shown, -1 the host cannot tell (its tab list and the stash's
// tab pages do not line up, as with "(Unavailable)" tabs). Only 0 refuses the tab: with -1 the plugin's own
// walk decides, and every stash click still needs the walked Tablets pane live and its page bound to a
// matching inventory.
inline bool TabletTabNotRefused(int isActive) { return isActive != 0; }

// The walk judges a click on the tab only this long after the click ended.
inline constexpr int kTabClickSettleMs = 600;
// The host says 1 and the walks show neither the Tablets pane nor the subtab row (NoPane): the tab is not the
// Fragment stash tab once kNoPaneProofMs passed over kNoPaneProofWalks such walks (a tab just clicked draws
// its pane within a few frames).
inline constexpr int kNoPaneProofMs = 1500;
inline constexpr int kNoPaneProofWalks = 3;
// The host says 0 with neither the named tab nor the list toggle on screen to click: the stop after this long
// (the rects of a stash just opened can come a frame late).
inline constexpr int kTabOffScreenMs = 1500;
// Both proofs above (and the -1 wait with nothing to click) count only while the step watches: a longer gap
// between two of its ticks (the stash closed and opened again, a pause) starts them over.
inline constexpr int kProofGapMs = 1000;
enum class TabletTabStep { Walk, ClickTab, Settle, Wait, Proceed, SelectSubtab, StopNotSelected, StopUnknown,
                           StopUnknownNoClick, NoTabletsSubtab, StopNotOnScreen };
// What a walk of the stash interface found. PaneOnly: the pane is shown with a control not drawn yet.
// SubtabButton: another subtab of the Fragment tab is shown, with its Tablets subtab button. OtherPane: the
// host cannot tell the tab and this is not the confirmed pane. Unjudged: no walk was due, it was cut short,
// or there is no game window.
enum class TabletWalk { Unjudged, Targets, PaneOnly, SubtabButton, NoPane, OtherPane };

// A Tablets pane's identity: its pages area and the element that holds the Fragment tab's subtab buttons (the
// selected and the other buttons may be different elements of that row).
struct TabletPaneId {
    uintptr_t pages = 0, row = 0;
};

// Selects the Tablet stash tab during one stash visit (PendingStart, WaitStashOpen); Reset begins a visit,
// which has kMaxClickAttempts clicks on the tab.
// - Host 1 (the named tab is shown): the walk decides and its pane is latched for the visit. Walks that prove
//   there is no Tablets subtab: NoTabletsSubtab (the controller tries the next automatic candidate or
//   stops with the tab's name).
// - Host 0 (another tab is shown): the tab is clicked; StopNotSelected once the clicks are spent,
//   StopNotOnScreen when there is nothing to click for kTabOffScreenMs.
// - Host -1 (it cannot tell): a pane is accepted only after a DELIVERED click on the tab (its button
//   released; one refused or dropped before its button went down is not) has settled, and the first pane
//   accepted is latched: from then on only that pane counts (the same pages area or subtab row; another
//   Fragment tab's pane has neither). No pane or another one: the tab is clicked again, StopUnknown once the
//   clicks are spent. While a delivered click is owed, no walk accepts a pane.
// The one exception at -1: with nothing to click (the tab off screen, no list toggle) and nothing confirmed
// yet, the pane shown is accepted. After a confirmation only the latched one is. No acceptable pane for
// kTabClickSettleMs with nothing to click: StopUnknownNoClick.
class TabletTabSelection {
public:
    void Reset() {
        clicks_.Reset();
        clickDoneAt_ = {};
        unclickableSince_ = {};
        noPaneSince_ = {};
        noPaneWalks_ = 0;
        lastTick_ = {};
        needClick_ = true;
        confirmed_ = false;
        pane_ = {};
    }
    // Each tick of the step, before any walk. `clickable`: the tab or the list toggle is on screen.
    TabletTabStep Before(int isActive, bool clickable, Clock::time_point now) {
        if (lastTick_ != Clock::time_point{} && now - lastTick_ > std::chrono::milliseconds(kProofGapMs)) {
            unclickableSince_ = {};
            noPaneSince_ = {};
            noPaneWalks_ = 0;
        }
        lastTick_ = now;
        if (isActive != 1 && !clickable) {
            if (unclickableSince_ == Clock::time_point{}) unclickableSince_ = now;
        } else {
            unclickableSince_ = {};
        }
        if (isActive != 1) { noPaneSince_ = {}; noPaneWalks_ = 0; }   // the proof needs the host's 1 throughout
        if (isActive == 1) return TabletTabStep::Walk;
        if (isActive == 0) {
            needClick_ = true;   // another tab is shown: only a delivered click may show the latched pane again
            if (!clickable)
                return now - unclickableSince_ >= std::chrono::milliseconds(kTabOffScreenMs)
                    ? TabletTabStep::StopNotOnScreen : TabletTabStep::Settle;
            return clicks_.Exhausted() ? TabletTabStep::StopNotSelected : TabletTabStep::ClickTab;
        }
        if (needClick_) {
            // Nothing to click: After accepts the latched pane, or the one shown when nothing is confirmed
            // yet.
            if (!clickable) return TabletTabStep::Walk;
            return clicks_.Exhausted() ? TabletTabStep::StopUnknown : TabletTabStep::ClickTab;
        }
        if (clickDoneAt_ != Clock::time_point{} && now - clickDoneAt_ < std::chrono::milliseconds(kTabClickSettleMs))
            return TabletTabStep::Settle;
        return TabletTabStep::Walk;
    }
    // After the walk Before asked for. `pane`: the walked pane (Targets).
    TabletTabStep After(int isActive, bool clickable, TabletWalk walk, const TabletPaneId& pane,
                        Clock::time_point now) {
        if (isActive == 1) {
            if (walk == TabletWalk::NoPane) {
                if (noPaneSince_ == Clock::time_point{}) noPaneSince_ = now;
                ++noPaneWalks_;
                return noPaneWalks_ >= kNoPaneProofWalks && now - noPaneSince_ >= std::chrono::milliseconds(kNoPaneProofMs)
                    ? TabletTabStep::NoTabletsSubtab : TabletTabStep::Wait;
            }
            if (walk != TabletWalk::Unjudged) { noPaneSince_ = {}; noPaneWalks_ = 0; }
            if (walk == TabletWalk::Targets) { Latch(pane); return TabletTabStep::Proceed; }
            return walk == TabletWalk::SubtabButton ? TabletTabStep::SelectSubtab : TabletTabStep::Wait;
        }
        if (isActive != -1) return TabletTabStep::Wait;   // the host's 0 never walks
        if (walk == TabletWalk::Targets && !Accepts(pane)) walk = TabletWalk::OtherPane;
        switch (walk) {
            case TabletWalk::Targets:
                if (!confirmed_) Latch(pane);
                needClick_ = false;
                return TabletTabStep::Proceed;
            case TabletWalk::SubtabButton: return TabletTabStep::SelectSubtab;
            case TabletWalk::Unjudged: case TabletWalk::PaneOnly: return TabletTabStep::Wait;
            case TabletWalk::NoPane: case TabletWalk::OtherPane: break;
        }
        needClick_ = true;
        if (!clickable) {
            const bool waited = unclickableSince_ != Clock::time_point{} &&
                now - unclickableSince_ >= std::chrono::milliseconds(kTabClickSettleMs);
            return waited ? TabletTabStep::StopUnknownNoClick : TabletTabStep::Wait;
        }
        return clicks_.Exhausted() ? TabletTabStep::StopUnknown : TabletTabStep::ClickTab;
    }
    // A click on the tab (or the list toggle) went out: counted against the visit's budget.
    void ClickSent() { clicks_.Count(); }
    // That click ended: `delivered` only when its button went down and was released; otherwise the delivered
    // click stays owed.
    void ClickEnded(Clock::time_point now, bool delivered) {
        if (!delivered) return;
        clickDoneAt_ = now;
        needClick_ = false;
    }
    // While the host cannot tell: the latched pane, or any when none is latched yet.
    bool Accepts(const TabletPaneId& pane) const {
        return !confirmed_ || (pane.pages != 0 && pane.pages == pane_.pages) ||
            (pane.row != 0 && pane.row == pane_.row);
    }
    // The same for the Tablets subtab button of a walk with the pane hidden, by the row it lies in.
    bool AcceptsSubtabRow(uintptr_t row) const { return !confirmed_ || (row != 0 && row == pane_.row); }
    bool Confirmed() const { return confirmed_; }
    bool ClickOwed() const { return needClick_; }
    int ClicksUsed() const { return clicks_.Used(); }

private:
    void Latch(const TabletPaneId& pane) {
        confirmed_ = true;
        pane_ = pane;
        needClick_ = false;
    }
    AttemptBudget clicks_;
    Clock::time_point clickDoneAt_{}, unclickableSince_{}, noPaneSince_{}, lastTick_{};
    int noPaneWalks_ = 0;
    bool needClick_ = true, confirmed_ = false;
    TabletPaneId pane_;
};

// Whether the bound page's UI is walked again (up to 8000 nodes on the render thread): it was never walked,
// its grid or Tablets subtab is no longer the live control, or it has not matched the host's inventory for
// kStashRewalkMs; never sooner than kStashRewalkMs after the last walk. A confirmed withdrawal updates the
// cached page instead (TabletStashDiscovery.h EraseOccupiedSlot). msSinceMatchFailed < 0: the page matches.
inline constexpr int kStashRewalkMs = 234;
inline bool StashRewalkDue(bool everWalked, bool cacheLive, int64_t msSinceWalk, int64_t msSinceMatchFailed) {
    if (!everWalked) return true;
    if (msSinceWalk < kStashRewalkMs) return false;
    return !cacheLive || msSinceMatchFailed >= kStashRewalkMs;
}
// The one throttle of every step that walks the Tablet stash UI: a single walk can use up the host's DrawUI
// budget (50 ms), and its watchdog pauses a plugin most of whose calls run over it
// (plugin_manager/PluginWatchdogLogic.h).
inline bool WalkDue(bool everWalked, int64_t msSinceWalk, int minMs = kStashRewalkMs) {
    return !everWalked || msSinceWalk >= minMs;
}

// A settings change is written once the controls rest this long: one write for a dragged slider or several
// ticked boxes. The host's own saves write it too.
inline constexpr int kSettingsSaveDelayMs = 500;
inline bool SettingsSaveDue(bool dirty, int64_t msSinceChange) {
    return dirty && msSinceChange >= kSettingsSaveDelayMs;
}

// What a read of config/settings.json gave. Missing: a new install. Unreadable: the file is there but cannot
// be opened or read now (another program holds it). Corrupt: it holds no settings.
enum class SettingsLoad { Missing, Loaded, Unreadable, Corrupt };
// An unreadable file is read again this often; a failed write is tried again after this long.
inline constexpr int kSettingsReadAgainMs = 1000;
inline constexpr int kSettingsWriteAgainMs = 10000;
// So many failed reads in a row before settings the user changed meanwhile replace the unreadable file.
inline constexpr int kSettingsReadsBeforeReplace = 5;
// After a read that gave no settings the plugin runs on the defaults, which hold no category and no keep
// filter. They must neither replace the user's file (the host saves every plugin once a minute) nor run a
// cycle (the keep filters are what leaves the good tablets in the stash), so both wait while Holding():
// - Unreadable: the file is read again every kSettingsReadAgainMs. A setting changed meanwhile releases the
//   hold only after kSettingsReadsBeforeReplace failed reads; a read that works before that brings the user's
//   own settings back;
// - Corrupt: until the user changes a setting.
// The file that gave no settings is kept under another name when the first write takes its place
// (ReplacesOldFile).
class SettingsFileGuard {
public:
    void OnLoad(SettingsLoad result, Clock::time_point now) {
        last_ = result;
        failedReads_ = result == SettingsLoad::Unreadable ? failedReads_ + 1 : 0;
        readAgainAt_ = now + std::chrono::milliseconds(kSettingsReadAgainMs);
        oldFileInPlace_ = result == SettingsLoad::Unreadable || result == SettingsLoad::Corrupt;
        if (result == SettingsLoad::Loaded) changed_ = false;
    }
    void OnUserChange() { changed_ = true; writeAgainAt_ = {}; }
    void OnWrite(bool written, Clock::time_point now) {
        writeFailed_ = !written;
        writeAgainAt_ = written ? Clock::time_point{} : now + std::chrono::milliseconds(kSettingsWriteAgainMs);
        if (written) oldFileInPlace_ = false;
    }
    // Nothing is written and no cycle starts.
    bool Holding() const {
        if (last_ == SettingsLoad::Corrupt) return !changed_;
        if (last_ == SettingsLoad::Unreadable) return !changed_ || failedReads_ < kSettingsReadsBeforeReplace;
        return false;
    }
    bool ReadAgainDue(Clock::time_point now) const {
        return last_ == SettingsLoad::Unreadable && Holding() && now >= readAgainAt_;
    }
    bool WriteDue(Clock::time_point now) const { return !Holding() && now >= writeAgainAt_; }
    bool ReplacesOldFile() const { return oldFileInPlace_; }
    bool WriteFailed() const { return writeFailed_; }
    SettingsLoad LastLoad() const { return last_; }

private:
    SettingsLoad last_ = SettingsLoad::Missing;
    int failedReads_ = 0;   // in a row
    bool changed_ = false, writeFailed_ = false, oldFileInPlace_ = false;
    Clock::time_point readAgainAt_{}, writeAgainAt_{};
};

// Judges the inventory panel from the bag's readings. The host publishes every inventory it knows with each
// scan but measures only what that scan read: after a targeted scan of another id (the cursor's 13, a stash
// page) or a full scan with the panel closed, the bag is a KEPT copy with the old scan stamp, the same items
// and no geometry (Grid.Valid false). So the first reading of a stamp decides: with geometry the panel was
// open, without it closed. Later readings of that stamp are copies and measure nothing.
// The plugin can miss a scan's own reading: when another requester's scan follows before its frame, the first
// reading it sees of that bag stamp is already a kept copy. So a new stamp without geometry counts as Closed
// only when no other inventory the plugin reads has a scan as new or newer (newerScanElsewhere). Otherwise it
// is Unknown and not remembered (the bag's next scan decides). Unknown is never closed.
enum class BagPanel { Unknown, Open, Closed };
struct BagSight {
    BagPanel panel = BagPanel::Unknown;  // what the reading that took this stamp saw
    bool drawn = false;                  // that reading's grid lay on screen (the bench pass needs it)
    bool measuredNow = false;            // this reading carries the geometry itself (never a kept copy)
    uint64_t stamp = 0;
};
class BagReadingMemo {
public:
    // usable: the reading is ready and of this area. gridValid: Grid.Valid with a cell over 1 px. gridDrawn:
    // that grid lies on screen. newerScanElsewhere(): another inventory the plugin reads has a scan stamp at
    // or after this one; asked only for a new stamp without a grid.
    BagSight Observe(bool usable, uint64_t stamp, bool gridValid, bool gridDrawn) {
        return Observe(usable, stamp, gridValid, gridDrawn, [] { return false; });
    }
    template <class NewerScanElsewhere>
    BagSight Observe(bool usable, uint64_t stamp, bool gridValid, bool gridDrawn, NewerScanElsewhere&& newerScanElsewhere) {
        BagSight sight;
        if (!usable || stamp == 0) return sight;
        sight.stamp = stamp;
        if (gridValid) {
            known_ = true; stamp_ = stamp; open_ = true; drawn_ = gridDrawn;
            sight.panel = BagPanel::Open; sight.drawn = gridDrawn; sight.measuredNow = true;
            return sight;
        }
        if (known_ && stamp == stamp_) {   // a kept copy of a reading already seen
            sight.panel = open_ ? BagPanel::Open : BagPanel::Closed;
            sight.drawn = drawn_;
            return sight;
        }
        if (newerScanElsewhere()) return sight;   // possibly a kept copy of an open reading: Unknown
        known_ = true; stamp_ = stamp; open_ = false; drawn_ = false;   // a new scan: the panel was closed
        sight.panel = BagPanel::Closed;
        return sight;
    }
    void Reset() { known_ = false; stamp_ = 0; open_ = drawn_ = false; }

private:
    bool known_ = false, open_ = false, drawn_ = false;
    uint64_t stamp_ = 0;
};

// The inventories other requesters scan by id, each scan leaving the bag a kept copy: ids 2 to 16 (the
// player's equipment, the mouse cursor, the map slot; Belt Toggle on Buff scans the belt and the cursor) and
// the Ritual shop (Ritual Helper). The cycle also reads the stash page it is bound to. A full scan never
// hides an open panel this way: it measures the grid then, and with the panel closed it leaves the bag's
// stamp as it was.
inline constexpr int kForeignScanFirstId = 2, kForeignScanLastId = 16, kRitualShopInventoryId = 10001;
// Any of those readings was scanned at or after the bag's scan (stamps are the scans' start times and only
// grow): a bag reading first seen without a grid may be a kept copy of an open reading.
inline bool AnyScanAtOrAfter(const std::vector<uint64_t>& otherStamps, uint64_t bagStamp) {
    return std::any_of(otherStamps.begin(), otherStamps.end(),
        [&](uint64_t stamp) { return stamp != 0 && stamp >= bagStamp; });
}

// The shown Tablet stash page. Two pages can list the very same cells (both full), so cells never tell which
// page is shown: only a reading with the page's grid where the walked UI draws it does. As with the bag,
// later publications keep a page under its old stamp without geometry, and a targeted scan of a hidden page
// gives it a new stamp without geometry.
// A reading proves the page shown NOW only when its scan began after the moment that matters (the page click,
// the hover, the Sanctified verdict, the withdrawal click): a scan already running then can show a page
// switched away since. Stamps are compared for equality only: the second new stamp seen since the mark
// belongs to a scan that began after the first one was published, which was after the mark.
inline constexpr int kFreshScansAfterMark = 2;

// The page click's proof while the page's inventory is not known yet (AwaitPage): the bag's stamps count the
// scans (the open stash shows the bag's panel, so every scan of the bag and every full scan stamps it). Once
// Ready, a page reading with the bag's latest stamp comes from a full scan that began after the mark and
// measured both.
class ScansSinceMark {
public:
    void Reset() { marked_ = false; last_ = 0; fresh_ = 0; }
    void Mark(uint64_t latestStamp) { marked_ = true; last_ = latestStamp; fresh_ = 0; }
    bool Marked() const { return marked_; }
    void Observe(uint64_t stamp) {
        if (!marked_ || stamp == 0 || stamp == last_) return;
        last_ = stamp;
        ++fresh_;
    }
    bool Ready() const { return marked_ && fresh_ >= kFreshScansAfterMark; }
    // `stamp` is the latest observed scan's, and that scan began after the mark.
    bool BegunAfterMark(uint64_t stamp) const { return Ready() && stamp != 0 && stamp == last_; }
    int Fresh() const { return fresh_; }

private:
    bool marked_ = false;
    uint64_t last_ = 0;
    int fresh_ = 0;
};

// The bound page's readings. Each stamp is judged by the first reading of it the plugin saw: with the page's
// grid where the walked UI draws it, shown; without, not shown (hidden, or a kept copy of a scan the plugin
// missed: unknown is never shown). Bound(): the page click's proof vouched for this stamp. Mark(): from now
// on only a scan begun after this moment shows the page.
enum class PageView { Unknown, Shown, NotShown };
class PageSight {
public:
    void Reset() { last_ = 0; shown_ = false; fresh_ = 0; }
    void Bound(uint64_t stamp) { last_ = stamp; shown_ = stamp != 0; fresh_ = kFreshScansAfterMark; }
    // `latestStamp`: the page's stamp read right now (a stamp not observed before is unknown).
    void Mark(uint64_t latestStamp) {
        fresh_ = 0;
        if (latestStamp != last_) { last_ = latestStamp; shown_ = false; }
    }
    // gridShown: this reading carries the page's grid where the walked UI draws it. Returns what the scan of
    // the latest stamp saw.
    PageView Observe(uint64_t stamp, bool gridShown) {
        if (stamp == 0) return PageView::Unknown;
        if (stamp != last_) { last_ = stamp; shown_ = gridShown; ++fresh_; }
        return shown_ ? PageView::Shown : PageView::NotShown;
    }
    bool Shown() const { return last_ != 0 && shown_; }
    // The latest scan of the page saw it shown and began after the last Mark: a stash cell may be clicked.
    bool ShownSinceMark() const { return Shown() && fresh_ >= kFreshScansAfterMark; }

private:
    uint64_t last_ = 0;
    bool shown_ = false;
    int fresh_ = 0;
};

// The bound page gone from the host: its id has answered no reading for kBoundPageGoneMs (a hidden page and one
// whose grid is not measured do answer). Asking for that id again brings nothing back, so the page is selected
// and bound again, kMaxPageReselects times for one page at most; then the step's clock stops the cycle.
inline constexpr int kBoundPageGoneMs = 1000;
inline constexpr int kMaxPageReselects = 3;
class BoundPageLoss {
public:
    void Reset() { since_ = {}; reselects_ = 0; }   // another page, or a new cycle
    void Unbound() { since_ = {}; }
    void Observe(bool answered, Clock::time_point now) {
        if (answered) since_ = {};
        else if (since_ == Clock::time_point{}) since_ = now;
    }
    // Asked by a step that waits for the page. True: select it again (counted).
    bool Reselect(Clock::time_point now) {
        if (since_ == Clock::time_point{} || now - since_ < std::chrono::milliseconds(kBoundPageGoneMs) ||
            reselects_ >= kMaxPageReselects) return false;
        since_ = {};
        ++reselects_;
        return true;
    }

private:
    Clock::time_point since_{};
    int reselects_ = 0;
};

// The gate of the withdrawal Ctrl-click of a stash tablet. Its Sanctified verdict (the tooltip's second look,
// or the game's copy of its text) exists only after the game handled the hover, and the game handles its
// input in order: every click sent before the hover, the page button's included however late, had taken
// effect by then. So the bound page is marked at the verdict (PageSight::Mark), and the click goes only when
// a scan begun after it shows that page, the checked tablet still lies in the hovered cell and its mods, read
// again now, are the same.
// A page the game switched to late shows the bound page hidden: the click waits (the step's clock stops the
// cycle) and the tablet stays in the stash. Another tablet in the cell sends the cycle back to reading the
// page, which checks it from scratch.
enum class WithdrawalGate { Click, Wait, ReadPageAgain };
inline WithdrawalGate DecideWithdrawalClick(bool pageReadable, bool shownSinceVerdict, bool tabletInHoveredCell,
                                            bool identityRead, bool sameTablet) {
    if (!pageReadable || !shownSinceVerdict) return WithdrawalGate::Wait;
    if (!tabletInHoveredCell) return WithdrawalGate::ReadPageAgain;
    if (!identityRead) return WithdrawalGate::Wait;
    return sameTablet ? WithdrawalGate::Click : WithdrawalGate::ReadPageAgain;
}

// Before a plain left click on the stash or the bench in the world, the inventory panel must be proven closed
// (the click would land on an item there): kPanelClosedReadings scans of the bag, none the one seen at Begin,
// that found it closed. A reading that saw it open drops the click: the stash and the bench open that panel
// too, so an earlier click may just have opened them, and the step looks again.
inline constexpr int kPanelClosedReadings = 2;
enum class PanelVerdict { Waiting, Open, Closed, TimedOut };
class PanelClosedCheck {
public:
    void Begin(uint64_t latestStamp) { begin_ = latestStamp; last_ = 0; closed_ = 0; }
    PanelVerdict Observe(const BagSight& sight, bool timedOut) {
        if (sight.panel == BagPanel::Open) return PanelVerdict::Open;
        if (sight.panel == BagPanel::Closed && sight.stamp != 0 && sight.stamp != begin_ && sight.stamp != last_) {
            last_ = sight.stamp;
            ++closed_;
        }
        if (closed_ >= kPanelClosedReadings) return PanelVerdict::Closed;
        return timedOut ? PanelVerdict::TimedOut : PanelVerdict::Waiting;
    }
    int ClosedReadings() const { return closed_; }

private:
    uint64_t begin_ = 0, last_ = 0;
    int closed_ = 0;
};

// An empty-cursor proof (CursorHoldCheck) stands while no input was sent since, for this long at most. The
// proof's own scans leave the bag a kept copy, so a step that needs a measured bag reading must be able to
// wait for one without starting a new proof.
inline constexpr int kCursorProofValidMs = 500;
inline bool CursorProofStands(bool proven, int64_t msSinceProof) {
    return proven && msSinceProof >= 0 && msSinceProof < kCursorProofValidMs;
}

// How long ReadPage waits after a refused hover (the stash controls not ready, a key or button held, the
// point off screen). Only a hover that may be sent reads the tablet's mods again and walks the UI for the
// tooltip baseline (two roots, up to 8000 nodes each), which must never run on consecutive frames (WalkDue).
inline constexpr int kHoverRetryMs = 100;
// The same for a click on the stash object that was refused or found no target: each try lists and projects
// the stash objects and searches the game UI for open panels.
inline constexpr int kWorldClickRetryMs = 132;
class HoverThrottle {
public:
    bool Due(Clock::time_point now) const { return next_ == Clock::time_point{} || now >= next_; }
    void Refused(Clock::time_point now, int retryMs = kHoverRetryMs) { next_ = now + std::chrono::milliseconds(retryMs); }
    void Reset() { next_ = {}; }

private:
    Clock::time_point next_{};
};

// Asked right before the Ctrl+C, after the clipboard snapshot (which can take a while): the keys go to
// whatever window is in front, and the game copies the item under the cursor.
enum class CopyGate { Send, Retry, Moved };
inline CopyGate MayInjectCopy(bool foreground, bool ready, bool anyHeld, bool cursorAtHover) {
    if (!foreground || !ready || anyHeld) return CopyGate::Retry;
    if (!cursorAtHover) return CopyGate::Moved;
    return CopyGate::Send;
}

// One clipboard format while the snapshot is taken. Data that cannot be read now (a virtual file, a stream, a
// failed delayed render) will not become readable in the next frames, so the check stops at once and sends no
// Ctrl+C; only a clipboard another program holds open is retried.
enum class FormatRead { Copy, Refused };
inline FormatRead ClassifyFormatRead(bool handle, size_t size, bool locked) {
    return handle && size > 0 && locked ? FormatRead::Copy : FormatRead::Refused;
}

// How long putting the user's clipboard back is tried again while another program holds the clipboard open (a
// clipboard history, a manager, an RDP session); then the snapshot is let go.
inline constexpr int kClipboardRestoreRetryMs = 2000;
// How long after the Ctrl+C the snapshot waits for the game's copy, also after the check gave up on it (2 s)
// or stopped: the game handles the keys from its input queue, so a stalled game copies late. At most 5 s:
// inside the window a tablet of the same base that the player copies in the game is taken for that late copy.
inline constexpr int kClipboardLateCopyMs = 5000;
// A plugin being disabled or unloaded gets no Tick afterwards: it waits for the copy this long at most, right
// there.
inline constexpr int kClipboardLeaveSettleMs = 250;
// The late-copy window as DecideClipboardSettle sees it: a change is judged by when it was first seen (its
// text may be read later), an unchanged clipboard by now.
inline bool LateCopyWindowClosed(bool changeSeen, Clock::time_point firstSeenAt, Clock::time_point now,
                                 Clock::time_point lateDeadline) {
    return (changeSeen ? firstSeenAt : now) >= lateDeadline;
}
enum class ClipboardRestore { Restored, LeftAlone, Busy, Failed };
enum class RestoreNext { Done, Retry, GiveUp };
inline RestoreNext AfterRestoreAttempt(ClipboardRestore result, bool retryDeadlinePassed) {
    if (result != ClipboardRestore::Busy) return RestoreNext::Done;
    return retryDeadlinePassed ? RestoreNext::GiveUp : RestoreNext::Retry;
}

// The copied text as the hovered tablet's verdict. Only the game's own copy counts (its window owns the
// clipboard or, with the owner unknown, the text has the item-text shape): another program's text is never
// taken for the tablet's, whatever it names. It must name the tablet's base and carry its rarity line
// ("Rarity: Magic" in the client's language) before it can say "not Sanctified"; a Sanctified marker beside
// the base leaves the tablet in the stash.
inline bool IsGameItemCopy(ClipboardWriter writer, bool looksLikeItemText) {
    return writer == ClipboardWriter::Game || (writer == ClipboardWriter::Unknown && looksLikeItemText);
}
enum class CopiedTextVerdict { Foreign, Mismatch, Sanctified, NotSanctified };
inline CopiedTextVerdict JudgeCopiedText(bool gameCopy, bool baseMatches, bool rarityLineMatches, bool sanctifiedMarker) {
    if (!gameCopy) return CopiedTextVerdict::Foreign;
    if (!baseMatches) return CopiedTextVerdict::Mismatch;
    if (sanctifiedMarker) return CopiedTextVerdict::Sanctified;
    if (!rarityLineMatches) return CopiedTextVerdict::Mismatch;
    return CopiedTextVerdict::NotSanctified;
}

// The game panels that would take a plain left click meant for the stash or the bench: the passive skill tree
// (allocates a passive), the game menu (its buttons log out or leave the game), the character panel (lifts an
// equipped item). The inventory panel has its own proof (PanelClosedCheck). The tree is the host's flag; the
// other two are control names from the game's own .ui files (metadata/ui/ingamestate: escapemenu.ui,
// characterpanel/characterpanel.ui), the same in every client language. Other panels are not detected: the
// README asks to close them.
inline constexpr const char* kGameMenuControl = "escape_menu_inner";
inline constexpr const char* kCharacterPanelControl = "frame_character_summary";
struct OpenGamePanels {
    bool passiveTree = false, gameMenu = false, characterPanel = false;
};
inline bool WorldClickBlocked(const OpenGamePanels& open) {
    return open.passiveTree || open.gameMenu || open.characterPanel;
}

// How far the stash or the bench object, projected again right before the button goes down, may lie from the
// point the cursor was moved to (the camera follows a walking character, so it moves on screen).
inline constexpr long kWorldTargetDriftPx = 6;
inline bool WorldTargetStill(bool found, long nowX, long nowY, long clickX, long clickY,
                             long tolerance = kWorldTargetDriftPx) {
    return found && CursorWithin(nowX, nowY, clickX, clickY, tolerance);
}

// A click on a stash tab button (or the toggle of a collapsed tab list) goes down only while the stash is
// open and the host still lists that button on screen over the clicked point. A stash closed by a panel
// hotkey or a tab bar scrolled during the hover drops the click, which would land in the world or on another
// tab.
struct StashTabButtonNow {
    bool found = false;      // the same button listed by the host now
    bool onScreen = false;   // with a visible, clickable rectangle
    float x = 0, y = 0, w = 0, h = 0;
};
inline bool StashTabStill(bool stashOpen, const StashTabButtonNow& button, long clickX, long clickY) {
    if (!stashOpen || !button.found || !button.onScreen || !(button.w > 0) || !(button.h > 0)) return false;
    const float x = static_cast<float>(clickX), y = static_cast<float>(clickY);
    return x >= button.x && y >= button.y && x < button.x + button.w && y < button.y + button.h;
}

// The last checks before a plain left click's button goes down, in this order: the target checks (targetCheck
// reads the bag, searches the game interface and enumerates the world: tens of milliseconds on the render
// thread), THEN what the player does (readNow). Readings taken before the target checks would be that much
// older: a mouse moved, a key pressed or a window raised meanwhile would misplace the click.
// Retry: nothing goes down and the step clicks again from a new move; every other refusal stops the cycle.
enum class WorldTargetCheck { Ready, Retry };
struct WorldPressReadings {
    bool foreground = false;      // the game in front: the same window and area, no host automation
    bool cursorAtPoint = false;   // the cursor still within kCursorTolerancePx of the moved-to point
    bool modifierHeld = true;     // Ctrl, Shift, Alt or a Windows key held
    bool buttonHeld = true;       // a mouse button held
    bool overGame = false;        // the root window under the cursor is the game's (ClickTargetIsGame)
};
enum class WorldPress { Press, Retry, StopFocus, StopCursorMoved, StopModifier, StopMouse, StopNotGame };
template <class TargetCheck, class ReadNow>
WorldPress DecideWorldPress(TargetCheck&& targetCheck, ReadNow&& readNow) {
    if (targetCheck() == WorldTargetCheck::Retry) return WorldPress::Retry;
    const WorldPressReadings now = readNow();
    if (!now.foreground) return WorldPress::StopFocus;
    if (!now.cursorAtPoint) return WorldPress::StopCursorMoved;
    if (now.modifierHeld) return WorldPress::StopModifier;
    if (now.buttonHeld) return WorldPress::StopMouse;
    if (!now.overGame) return WorldPress::StopNotGame;
    return WorldPress::Press;
}

// The bench's window is open but its controls were not found (a game patch changed it): the bench's own texts
// are on screen and the inventory panel it opens is shown, which would otherwise be taken for the player's
// inventory that the step asks to close. One walk can meet the window while it is being built, so
// kUnknownBenchWalks walks over at least kUnknownBenchMs must say so.
inline constexpr int kUnknownBenchMs = 1000;
inline constexpr int kUnknownBenchWalks = 2;
class UnknownBench {
public:
    void Reset() { since_ = {}; walks_ = 0; }
    // One walk that found no bench controls. True: the cycle stops.
    bool Observe(bool windowShown, bool inventoryOpen, Clock::time_point now) {
        if (!windowShown || !inventoryOpen) { Reset(); return false; }
        if (walks_++ == 0) since_ = now;
        return walks_ >= kUnknownBenchWalks && now - since_ >= std::chrono::milliseconds(kUnknownBenchMs);
    }

private:
    Clock::time_point since_{};
    int walks_ = 0;
};

// A host flag this plugin set (the StashObjects entity scan), cleared exactly once when the cycle no longer
// needs it. `set` is the host call.
class ScanFlagLease {
public:
    template <class SetFlags> void Set(SetFlags&& set, uint32_t flags) {
        set(flags);
        held_ = flags != 0;
    }
    template <class SetFlags> void Release(SetFlags&& set) {
        if (!held_) return;
        set(0u);
        held_ = false;
    }
    bool Held() const { return held_; }

private:
    bool held_ = false;
};

// The cycle runs from the plugin's drawing. The host pauses the drawing of a slow plugin for 30 s, and
// its frame event goes on meanwhile: drawing has stopped once a whole frame passed without it and the last
// one is this long ago. A frame that drew and then took long is no stop (the click goes on in the next).
inline constexpr int kDrawingStoppedMs = 300;
class DrawingWatch {
public:
    void Drawn(Clock::time_point now) { drawnAt_ = now; drawnThisFrame_ = true; }
    // From the frame event, which comes after the drawing of its frame.
    bool StoppedAtFrameEnd(Clock::time_point now) {
        if (drawnThisFrame_) { drawnThisFrame_ = false; return false; }
        return now - drawnAt_ >= std::chrono::milliseconds(kDrawingStoppedMs);
    }

private:
    Clock::time_point drawnAt_{};
    bool drawnThisFrame_ = false;
};
} // namespace TabletReforgeGuards
