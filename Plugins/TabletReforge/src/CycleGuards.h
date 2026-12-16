#pragma once
// Pure bookkeeping for the cycle's input-safety guards: the step watchdog, the click budgets,
// the cursor-drift, held-key, own-Ctrl, click-target and held-item decisions, the hover-loss rule,
// the inventory scan sequencing, the bag reading memo (a kept copy is no measurement) and the
// inventory-panel proof of a world click, the shown stash page's proof (a scan begun after the page
// click, the hover, the Sanctified verdict or the withdrawal click) and the withdrawal click's gate, the
// standing cursor proof, the hover and world click throttles, the pause shift of the confirmation windows
// and what a stash step does after a pause, the clipboard rules (who wrote it, what goes back: only the
// hovered tablet's copy, a busy clipboard retried, a late copy waited for, which copied text decides,
// the copied text's size cap, the Ctrl+C gate), the world target re-projection, the
// host-window, status-window, menu-Escape and stop-key rules, the host capability check, the Tablet
// stash tab's selection, the start checks after the stash opens, the stash page re-walk and walk
// throttle and the settings save debounce. No SDK and no Win32 here, so tests/CycleGuardsTests.cpp runs it without the game.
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
// A loop that sends input (a world click retried, the Tablet tab clicked again, one stash
// tablet hovered again) stops after this many attempts.
inline constexpr int kMaxClickAttempts = 8;
// How far (px) the cursor may be from the point it was moved to when a button goes down.
inline constexpr long kCursorTolerancePx = 2;
// How long a world click waits for a fresh reading of the item held on the mouse cursor.
inline constexpr int kCursorCheckTimeoutMs = 2000;
// How long the status window stays on screen after a cycle ends, so its last line is readable.
inline constexpr int kStatusLingerMs = 6000;
// The player moved at least this far (world units) since the previous click: still walking
// toward the stash or the bench, so that click only re-aimed the walk.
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

// The clock of one cycle step. Time spent paused (the game not in front) does not count, so a
// player who switches windows never comes back to a step that timed out meanwhile.
class StepClock {
public:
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

// A stash step's confirmation windows and deadlines are wall-clock (a withdrawal or a deposit counts
// 2250 ms from its click, the copied text 2 s): the pause must not spend them either, or a click that
// was delivered right before the player switched windows would be judged unconfirmed on the first tick
// back, before any bag reading taken after the pause. On resume every one still running moves forward
// by the time paused; an unset one ({}) stays unset.
inline Clock::time_point ShiftedForPause(Clock::time_point at, Clock::duration paused) {
    if (at == Clock::time_point{} || paused <= Clock::duration::zero()) return at;
    return at + paused;
}

// The attempts of one input-sending loop. An attempt made while the player was still walking
// toward the target is free (the step's clock still bounds the walk).
class AttemptBudget {
public:
    void Reset() { used_ = 0; }
    void Count(bool walking = false) { if (!walking) ++used_; }
    int Used() const { return used_; }
    bool Exhausted(int cap = kMaxClickAttempts) const { return used_ >= cap; }

private:
    int used_ = 0;
};

// The item on the mouse cursor before a world click (a plain left click on the floor drops it).
// Only readings the host took after the check began count: a scan stamp other than the one seen at
// Begin. Empty needs kCursorFreshReadings such readings (the host runs one scan at a time, so the
// second one began after the first was published, after the check began: a scan already running at
// Begin cannot vouch for the cursor). Any fresh reading with an item refuses at once.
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

// The host keeps ONE pending targeted inventory scan (GameClient::RequestInventoryScan): a request
// for another id made before its worker ran the first replaces it, so two ids asked for in one frame
// starve the first one (the bag's reading never comes while a stash page or the cursor is asked
// for, or the cursor's never comes). The cycle therefore keeps at most one targeted request
// outstanding: the next id goes to the host only after the outstanding one was answered (the id's
// reading carries another scan stamp). The host also loses requests: a pending full scan of another
// requester (QuickStash, Tablet Helper, NinjaPricer ask for one every 100-150 ms) absorbs a targeted
// one, a later request of anyone replaces it, host automation suppresses plugin scans. So an
// unanswered request is asked for again every kResendMs (a few worker periods), still the same id;
// only after kAnswerWindowMs without an answer (an id the host does not publish) is it given up for
// the next one. Ids wanted meanwhile wait in the order they were first wanted; an id wanted again
// while it is outstanding is asked for again after the answer (a reading newer than the one in flight).
class ScanSequencer {
public:
    static constexpr int kResendMs = 64;
    static constexpr int kAnswerWindowMs = 320;

    void Want(int id) {
        if (id == 0) return;
        if (std::find(wanted_.begin(), wanted_.end(), id) == wanted_.end()) wanted_.push_back(id);
    }
    // Settles the outstanding request and returns the id to send to the host now (the next one, or
    // the outstanding one again), 0 for none. stampOf(id): the scan stamp of that id's latest reading
    // (0: none yet).
    template <class StampOf> int Pump(Clock::time_point now, StampOf&& stampOf) {
        if (outstanding_) {
            const bool answered = stampOf(outstanding_) != outstandingStamp_;
            if (!answered && now - firstSentAt_ < std::chrono::milliseconds(kAnswerWindowMs)) {
                if (now - sentAt_ < std::chrono::milliseconds(kResendMs)) return 0;
                sentAt_ = now;
                ++resends_;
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
    size_t Resends() const { return resends_; }
    void Reset() { wanted_.clear(); outstanding_ = 0; outstandingStamp_ = 0; }

private:
    std::vector<int> wanted_;
    int outstanding_ = 0;
    uint64_t outstandingStamp_ = 0;
    Clock::time_point sentAt_{}, firstSentAt_{};
    size_t resends_ = 0;
};

// The keys and buttons held right now (GetAsyncKeyState), split where the plugin's own input reads
// the same: the plugin presses the LEFT Ctrl and the left button. Only the modifier keys (Ctrl, Shift,
// Alt, the Windows keys) and the mouse buttons are read: they change what a click does. Other keys are
// not (the game's own bindings, a key a keyboard driver reports held, an IME's keys).
struct HeldInput {
    bool leftCtrl = false, rightCtrl = false, shift = false, alt = false, win = false;
    bool leftButton = false, rightButton = false;
    bool otherButton = false;   // the middle button or a side button (X1, X2)
};
// Before the plugin presses its Ctrl or its left button: a key or button the user holds would change
// or misplace the click (Shift, Alt, the Windows key, the right, middle or a side button; Ctrl or the
// left button the plugin does not hold itself).
inline bool ForeignInputHeld(const HeldInput& held, bool ownCtrl, bool ownButton) {
    if (held.shift || held.alt || held.win || held.rightCtrl || held.rightButton || held.otherButton) return true;
    if (held.leftCtrl && !ownCtrl) return true;
    if (held.leftButton && !ownButton) return true;
    return false;
}
// Anything held at all: an Escape or a Ctrl+C is sent only with every key and button up (Alt+Esc
// switches windows, Ctrl+Esc opens the Start menu, Shift+Esc reaches the game differently).
inline bool AnyKeyOrButtonHeld(const HeldInput& held) { return ForeignInputHeld(held, false, false); }
// Right before its button goes down, the plugin's own left Ctrl must still read down: a tap of the
// left Ctrl by the player (down and up) released it, and the click would reach the game as a plain
// click, which picks an item up onto the cursor instead of moving it.
inline bool OwnCtrlLost(const HeldInput& held, bool ownCtrl) { return ownCtrl && !held.leftCtrl; }

// The cursor left the stash tablet being checked before its tooltip or copied text was read. After
// the game lost the focus since the hover (the player switched windows and came back), the tablet is
// hovered again; otherwise the player took the mouse during the check, and the cycle stops.
enum class HoverLoss { Rehover, Stop };
inline HoverLoss DecideHoverLost(bool pausedSinceHover) {
    return pausedSinceHover ? HoverLoss::Rehover : HoverLoss::Stop;
}

// The root window under the cursor is the game's: a button that goes down there reaches the game,
// never a POEFixer window laid over it (an info pane, the menu window) or another application.
inline bool ClickTargetIsGame(uintptr_t rootUnderCursor, uintptr_t gameWindow) {
    return gameWindow != 0 && rootUnderCursor == gameWindow;
}

// The stop key: Esc held by the user. The plugin's own Esc (to close the stash, the bench or a
// POEFixer window) goes down and up in one SendInput, so GetAsyncKeyState can show it down for a
// moment at most. Esc counts as the user's once the key was read up on a frame after the plugin's own
// Esc (seenUpSinceOwnEscape), and in any case kOwnEscapeIgnoreMs after it (a few frames): a tap by the
// user right after the plugin's Esc still stops the cycle.
inline constexpr int kOwnEscapeIgnoreMs = 50;
inline bool IsUserEscape(bool escDown, bool ownEscapeSent, int64_t msSinceOwnEscape, bool seenUpSinceOwnEscape) {
    if (!escDown) return false;
    if (!ownEscapeSent || seenUpSinceOwnEscape) return true;
    return msSinceOwnEscape < 0 || msSinceOwnEscape >= kOwnEscapeIgnoreMs;
}

// A UI or item click a focus change interrupted (what the plugin held goes up at once): its button had
// not gone down yet (nothing reached the game), or it had (the click may have reached the game, even
// when its button went up only with the release). An interrupted click is never sent again as it was.
enum class PausedClick { None, BeforeButton, ButtonSent };
inline PausedClick DecidePausedClick(bool inFlight, bool buttonWentDown) {
    if (!inFlight) return PausedClick::None;
    return buttonWentDown ? PausedClick::ButtonSent : PausedClick::BeforeButton;
}

// A stash step when the game is in front again after a pause. The click that brought the game back
// may have switched the stash page (or the category, the subtab, the tab), and nothing read before the
// pause says which page is shown now: a step that reads or clicks the shown page starts again from the
// stash tab (the page is selected and bound again, the tablet hovered and checked again) before any
// stash click. A withdrawal whose button may have reached the game is only confirmed from the bag (its
// retry click is off: the cell may be another page's now). The bag return steps go on: a bag item is
// clicked only from a fresh bag reading, never from a point read before the pause.
enum class StashResume { Continue, Renavigate, ConfirmWithdrawalOnly };
inline StashResume AfterStashPause(bool readsShownPage, bool awaitingWithdrawal, PausedClick withdrawalClick) {
    if (awaitingWithdrawal)
        return withdrawalClick == PausedClick::BeforeButton ? StashResume::Renavigate : StashResume::ConfirmWithdrawalOnly;
    return readsShownPage ? StashResume::Renavigate : StashResume::Continue;
}
// Any stash step when the game is in front again after a pause, the world steps included (finding,
// opening or closing the stash or the bench, waiting for them to open): the click that brought the game
// back may have picked an item up, whatever the step waited for, so the mouse cursor is proven empty
// again before the next click on the stash, the bag or the bench (proveCursor, always). A step of the
// stash's UI (stashUi) also resumes as AfterStashPause says; a world step goes on.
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
// A cursor proof pending (after a pause, the stash opened for the cycle, a bench pass begun: the
// character walked meanwhile and a click in the game may have picked an item up) runs before the next
// click on the stash, the bag or the bench: before any step of the stash's UI (stashUiStep: its tab,
// category, page, tablet and deposit clicks) and before the bench pass's transfer (benchTransfer). The
// world clicks between prove the cursor themselves.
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

// The game's Ctrl+C of an item: its sections are divided by lines of eight dashes (every client
// language).
inline bool LooksLikeGameItemText(std::string_view text) {
    return text.find("--------") != std::string_view::npos;
}
// The user's clipboard is never lost and never overwritten (P10). The only content the user's snapshot
// ever goes back over is the game's copy of the hovered tablet that the plugin's Ctrl+C asked for: written
// by the game's window (or by a window the plugin cannot name), in the game's item-text shape, naming the
// hovered tablet's base. Anything else that replaced the user's content after the Ctrl+C (another
// program's write, a plain text, the game's copy of another item, which the player or a price-check tool
// may have made with its own Ctrl+C) is the user's: it stays, and the snapshot is let go. The text decides
// whoever wrote it: the game's window writes the player's own Ctrl+C in the game too.
inline bool IsHoveredTabletCopy(ClipboardWriter writer, bool looksLikeItemText, bool namesHoveredBase) {
    return writer != ClipboardWriter::Other && looksLikeItemText && namesHoveredBase;
}

// The clipboard snapshot taken before the plugin's Ctrl+C, when the check ends early (a stop, the
// cursor taken off the tablet, a pause) with the snapshot still held:
//   - nothing changed since the Ctrl+C: the game's copy may still come (it lands a frame later, or later
//     in a stalled game), so the snapshot waits for it until the late-copy window (kClipboardLateCopyMs
//     after the Ctrl+C) closes (Wait), then is dropped;
//   - another program wrote the clipboard last: the user's, left alone (Drop);
//   - the game's copy was read, judged the hovered tablet's and recorded (a busy restore): put back only
//     while the clipboard still holds exactly it;
//   - a change not recorded yet (it landed after the last look, or late): put back only when its text is
//     the hovered tablet's copy (textIsTabletCopy, IsHoveredTabletCopy), whoever wrote it; any other
//     text stays. A change first seen after the late-copy window closed is never taken for that copy.
// lateWindowClosed: the late-copy window had closed when the change was first seen (with nothing
// changed: it has closed now). textReadBusy: the text could not be read only because another program
// held the clipboard open: no verdict on the text, so the snapshot waits (until the retry deadline).
// Restore goes back over the recorded copy's sequence when there is one, else over the one read with the
// text.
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

// After the copied text was read in the check itself: the user's snapshot goes back only over the
// hovered tablet's copy (IsHoveredTabletCopy); any other text stays and the snapshot is let go.
enum class ClipboardAction { Drop, Restore };
inline ClipboardAction AfterCopiedTextRead(ClipboardWriter writer, bool looksLikeItemText, bool namesHoveredBase) {
    return IsHoveredTabletCopy(writer, looksLikeItemText, namesHoveredBase) ? ClipboardAction::Restore
                                                                            : ClipboardAction::Drop;
}

// The copied text is read only up to this size: the game's copy of a tablet is a few KB, so a larger text
// is never it (no verdict, never restored over) and is not copied into the plugin's memory at all.
inline constexpr size_t kCopiedTextLimitBytes = size_t{64} * 1024;
inline bool CopiedTextFits(size_t bytes) { return bytes <= kCopiedTextLimitBytes; }

// What the clipboard snapshot may hold. Only memory blocks (HGLOBAL) can be copied and put back as
// bytes; a format whose data is another kind of handle (a bitmap, a metafile, a palette, owner-drawn
// or private and GDI-object formats) is refused, and so is a snapshot over
// kClipboardSnapshotLimitBytes in all: the Ctrl+C fallback then stops with a message and sends nothing.
// Format ids are Win32's CF_* values (this header stays free of Windows.h).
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

// May the cycle minimize this POEFixer window to hand the game the focus? Never a window that
// hosts the in-game overlay: in the host's combined mode the one main window IS the overlay, a
// layered popup laid over the game's client area (the host restores it once, so minimizing it
// again would leave the overlay gone). Refused too when the rectangles cannot be read.
inline bool MayMinimizeHostWindow(bool layered, bool rectsValid, ScreenRect window, ScreenRect gameClient,
                                  long tolerance = kCursorTolerancePx) {
    if (layered || !rectsValid) return false;
    const bool coversGame = window.left <= gameClient.left + tolerance && window.top <= gameClient.top + tolerance &&
        window.right >= gameClient.right - tolerance && window.bottom >= gameClient.bottom - tolerance;
    return !coversGame;
}

// The Escape sent at start closes a POEFixer window in front; never while host automation
// drives the game's input (the cycle's own gates then hold it).
inline bool ShouldSendMenuEscape(bool foregroundIsGame, bool foregroundIsOwnProcess, bool hostAutomationActive) {
    return !foregroundIsGame && foregroundIsOwnProcess && !hostAutomationActive;
}

// The in-game status window: while a cycle runs and for a few seconds after it ends.
inline bool StatusWindowVisible(bool cycleActive, bool everActive, int64_t msSinceActive,
                                int lingerMs = kStatusLingerMs) {
    return cycleActive || (everActive && msSinceActive >= 0 && msSinceActive < lingerMs);
}

// The full UI dump written when the Tablets subtab is not found: only while the user records a
// debug capture, and once per cycle start.
inline bool ShouldWriteDiscoveryDump(bool debugRecording, bool alreadyWrittenThisCycle) {
    return debugRecording && !alreadyWrittenThisCycle;
}

// The SDK calls the cycle needs (each an optional HostAbi tail call): a host older than they are
// answers them empty or false, so Start refuses with the POEFixer version to install instead of
// running a cycle that cannot see the stash or the other automations. The info windows (the status
// window with the host's gear menu) are the 366 tail: they make 366 the floor.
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

// The stash just opened (the Tablet stash tab active, its Tablets subtab found). The start checks
// (filtered-out bag tablets returned first, a bag without a free cell refused) run once per cycle,
// whether the stash was already open at Start or the cycle opened it; a stash reopened to return the
// bench results goes to the return step (it empties the bag, so the checks are moot there).
enum class StashOpenedNext { StartChecks, ReturnBag, ScanPages };
inline StashOpenedNext AfterStashOpened(bool startChecksDone, bool resumeForDeposit) {
    if (resumeForDeposit) return StashOpenedNext::ReturnBag;
    return startChecksDone ? StashOpenedNext::ScanPages : StashOpenedNext::StartChecks;
}

// ---- the Tablet stash tab, the stash open ---------------------------------------------------------
//
// `isActive` is the host's StashTab.IsActive for the tab the setting picks: 1 that tab is shown, 0
// another tab is shown, -1 the host cannot tell (its tab list and the stash's tab pages do not line up,
// as in a stash with tabs it cannot count alike, such as "(Unavailable)" ones). Only 0 refuses the tab:
// with -1 the plugin's own walk decides, and every stash click still needs the walked Tablets pane
// (its grid and its Tablets subtab live, the page bound to a matching inventory).
inline bool TabletTabNotRefused(int isActive) { return isActive != 0; }

// What the cycle does with that tab before it goes on (PendingStart, WaitStashOpen): a step of
// TabletTabSelection. A click that went out waits kTabClickSettleMs after it ended before the walk judges it.
inline constexpr int kTabClickSettleMs = 600;
// The host's 1 (the named tab shown) with no Tablets subtab in the walk, neither its pane nor the subtab
// row (NoPane): the tab is not the Fragment stash tab once kNoPaneProofMs passed over at least
// kNoPaneProofWalks walks that all said so (a tab just clicked draws its pane within a few frames).
inline constexpr int kNoPaneProofMs = 1500;
inline constexpr int kNoPaneProofWalks = 3;
// The host's 0 (another tab shown) with neither the named tab nor the list toggle on screen to click:
// the stop once that lasted kTabOffScreenMs (the rects of a stash just opened can come a frame late).
inline constexpr int kTabOffScreenMs = 1500;
// Both proofs above (and the -1 wait with nothing to click) count only while the step watches: a gap of
// more than kProofGapMs between two of its ticks (the stash closed and opened again, a pause with the game
// behind another window) starts them over, so time nobody watched never proves anything.
inline constexpr int kProofGapMs = 1000;
enum class TabletTabStep { Walk, ClickTab, Settle, Wait, Proceed, SelectSubtab, StopNotSelected, StopUnknown,
                           StopUnknownNoClick, NoTabletsSubtab, StopNotOnScreen };
// What the walk of the stash interface found: the Tablets pane with every target; the pane shown with a
// control not drawn yet; another subtab of the Fragment tab shown, with its Tablets subtab button; none
// of these; or (the host unable to tell, a pane already confirmed) another pane than the confirmed one.
// Unjudged: no walk could tell (none was due, it was cut short, no game window).
enum class TabletWalk { Unjudged, Targets, PaneOnly, SubtabButton, NoPane, OtherPane };

// A Tablets pane as the walk found it: its pages area and its subtab row (the element holding the
// Fragment tab's subtab buttons; the selected and the other subtab buttons may be different elements of it).
struct TabletPaneId {
    uintptr_t pages = 0, row = 0;
};

// The Tablet stash tab's selection during one stash visit (PendingStart, WaitStashOpen); Reset begins a
// visit (Start, Stop, a restart of the stash navigation, the stash left for the bench).
//
// The host's 1 (the named tab shown): the walk decides, as before; its pane is latched for the visit. The
// host's 0 (another tab shown): the tab is clicked, kMaxClickAttempts clicks per visit, then
// StopNotSelected. The host's -1 (it cannot tell): a pane is accepted only after a click on the named tab
// that was DELIVERED (its button released; a click refused or dropped before its button went down is not)
// and has settled for kTabClickSettleMs, and the first pane accepted is latched for the visit: from then on
// ONLY that pane counts (its pages area or its subtab row the same element; another Fragment tab's pane has
// neither). A walk that shows no pane or another one makes the plugin click the named tab again (counted)
// and wait for that pane; after kMaxClickAttempts clicks per visit without it: StopUnknown. While a
// delivered click is owed, the step never walks to accept a pane.
//
// The one acceptance without a delivered click: -1 with nothing to click (the tab off screen, no list
// toggle reported) before anything was confirmed in the visit - the walk looks, the pane shown goes on.
// After a confirmation, an unclickable tab can only find the latched pane again. No acceptable pane for
// kTabClickSettleMs with nothing to click: StopUnknownNoClick (no click counted).
//
// 1.1.5: the host's 1 with walks that show no Tablets subtab at all (NoPane) for kNoPaneProofMs over
// kNoPaneProofWalks walks: NoTabletsSubtab (the named tab is not the Fragment stash tab; the controller
// tries the next automatic candidate or stops naming the tab). Before, it waited for the step's 20 s
// watchdog with "Waiting for the Tablets subtab". The host's 0 with nothing to click for kTabOffScreenMs:
// StopNotOnScreen (before, "Selecting the Tablet stash tab..." until the watchdog, nothing sent).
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
        if (isActive != 1) { noPaneSince_ = {}; noPaneWalks_ = 0; }   // the proof is the host's 1 throughout
        if (isActive == 1) return TabletTabStep::Walk;
        if (isActive == 0) {
            needClick_ = true;   // another tab is shown: only a delivered click may show the latched pane again
            if (!clickable)
                return now - unclickableSince_ >= std::chrono::milliseconds(kTabOffScreenMs)
                    ? TabletTabStep::StopNotOnScreen : TabletTabStep::Settle;
            return clicks_.Exhausted() ? TabletTabStep::StopNotSelected : TabletTabStep::ClickTab;
        }
        if (needClick_) {
            // Nothing to click: look for the pane (After accepts only the latched one, or - nothing
            // confirmed yet - the one shown).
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
    // That click ended: `delivered` only when its button went down and was released; a click dropped
    // before its button went down leaves the delivered click still owed.
    void ClickEnded(Clock::time_point now, bool delivered) {
        if (!delivered) return;
        clickDoneAt_ = now;
        needClick_ = false;
    }
    // A pane a walk shows while the host cannot tell is the latched one (or none is latched yet).
    bool Accepts(const TabletPaneId& pane) const {
        return !confirmed_ || (pane.pages != 0 && pane.pages == pane_.pages) ||
            (pane.row != 0 && pane.row == pane_.row);
    }
    // The Tablets subtab button of a walk with the pane hidden lies in the latched pane's subtab row (or
    // none is latched).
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

// The Tablet stash page's UI tree is walked again (8000 nodes on the render thread) only when the
// cached page is not usable: never walked yet, its grid or Tablets subtab no longer the live control,
// or the page has not matched the host's inventory for kStashRewalkMs; never sooner than
// kStashRewalkMs after the last walk. A confirmed withdrawal updates the cached page instead
// (TabletStashDiscovery.h EraseOccupiedSlot). msSinceMatchFailed < 0: the page matches.
inline constexpr int kStashRewalkMs = 234;
inline bool StashRewalkDue(bool everWalked, bool cacheLive, int64_t msSinceWalk, int64_t msSinceMatchFailed) {
    if (!everWalked) return true;
    if (msSinceWalk < kStashRewalkMs) return false;
    return !cacheLive || msSinceMatchFailed >= kStashRewalkMs;
}
// Whatever step asks for it (the page read, a page switch, the deposits, the stash just opened), the
// Tablet stash UI is walked at most once per kStashRewalkMs: the host disables a plugin whose DrawUI
// runs over its budget on many frames in a row, and one walk can cost that budget.
inline bool WalkDue(bool everWalked, int64_t msSinceWalk, int minMs = kStashRewalkMs) {
    return !everWalked || msSinceWalk >= minMs;
}

// A settings change is written once the controls rest for kSettingsSaveDelayMs (a slider dragged or
// several boxes ticked in a row make one write, not one per frame or click); the host's own saves
// (autosave, disable, shutdown) write it too.
inline constexpr int kSettingsSaveDelayMs = 500;
inline bool SettingsSaveDue(bool dirty, int64_t msSinceChange) {
    return dirty && msSinceChange >= kSettingsSaveDelayMs;
}

// ---- the bag's reading: a kept copy is not a measurement --------------------------------------
//
// The host publishes every inventory it knows in each scan, but measures the screen geometry only of
// the inventory it scanned: after a targeted scan of another id (the mouse cursor's 13, a stash page)
// the bag comes back as a KEPT copy, with the old scan stamp, the same items and no geometry
// (Grid.Valid false). A full scan with the panel closed keeps the bag the same way. So the geometry of
// a bag reading is judged by the reading that first showed its stamp: a new stamp with geometry saw
// the panel open (its grid measured now), a new stamp without it saw the panel closed, and a reading
// with a stamp already seen is a copy of that reading (its geometry is that reading's, its own is not
// a measurement). The memo sees every bag reading the plugin makes. It may still miss a scan's own
// reading: when another inventory was scanned after the bag (another requester's scan of the cursor or a
// stash page) before the plugin's frame, the first reading the plugin sees of that bag stamp is already a
// kept copy without geometry. So a new stamp without geometry counts as "closed" only when no inventory
// the plugin reads has a scan as new or newer (newerScanElsewhere); otherwise it is Unknown and not
// remembered (the bag's next scan decides): unknown is never closed.
enum class BagPanel { Unknown, Open, Closed };
struct BagSight {
    BagPanel panel = BagPanel::Unknown;  // what the reading that took this stamp saw
    bool drawn = false;                  // that reading's grid lay on screen (the bench pass needs it)
    bool measuredNow = false;            // this reading carries the geometry itself (never a kept copy)
    uint64_t stamp = 0;
};
class BagReadingMemo {
public:
    // usable: the reading is ready and of this area; gridValid: it carries a grid (Grid.Valid with a
    // cell over 1 px); gridDrawn: that grid lies on screen; newerScanElsewhere(): another inventory the
    // plugin reads has a scan stamp at or after this one (asked only for a new stamp without a grid).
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

// The inventories other requesters scan by id (one targeted scan leaves the bag a kept copy without
// geometry, see BagReadingMemo): the player's equipment, the mouse cursor and the map slot (ids 2 to 16:
// Belt Toggle on Buff scans the belt and the cursor), the Ritual shop (Ritual Helper). The cycle also
// reads the stash page it is bound to. A full scan never makes such a copy: with the panel closed it
// leaves the bag's stamp as it was, with the panel open it measures the grid again.
inline constexpr int kForeignScanFirstId = 2, kForeignScanLastId = 16, kRitualShopInventoryId = 10001;
// Any of those readings was scanned at or after the bag's scan `bagStamp` (stamps are the scans' start
// times and only grow): a bag reading first seen without a grid may be a kept copy of an open reading.
inline bool AnyScanAtOrAfter(const std::vector<uint64_t>& otherStamps, uint64_t bagStamp) {
    return std::any_of(otherStamps.begin(), otherStamps.end(),
        [&](uint64_t stamp) { return stamp != 0 && stamp >= bagStamp; });
}

// ---- the shown Tablet stash page ------------------------------------------------------------------
//
// Like the bag, a stash page's grid is measured only by the scan that read it (a targeted scan of it, or
// a full scan) while it was shown; every later publication keeps the page as a copy without geometry
// under the old stamp, and a targeted scan of a hidden page gives it a new stamp without geometry. Two
// pages can list the very same cells (both full, or filled up to the same cell), so the cells never tell
// which page is shown: only a reading with the page's grid where the walked UI draws it does.
//
// A reading proves the page shown NOW only when its scan began after the moment that matters (the page
// click, the hover, the withdrawal click): a scan already running then, or a reading kept from before,
// can show a page that was switched away since. Stamps are compared for equality only: the second new
// stamp seen since the mark belongs to a scan that began after the first one was published, which was
// after the mark (the stamp seen at the mark was the latest one then, and a stamp never goes back).
inline constexpr int kFreshScansAfterMark = 2;

// The page click's proof when the page's inventory is not known yet (AwaitPage): the bag's stamps count
// the scans (with the stash open its panel is shown, so every scan of the bag or full scan stamps it). A
// page reading whose stamp equals the bag's second (or a later) new stamp since the mark comes from a full
// scan that began after the mark and measured both.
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
    // Enough scans began after the mark for one to vouch for the page.
    bool Ready() const { return marked_ && fresh_ >= kFreshScansAfterMark; }
    // `stamp` is the latest observed scan's, and that scan began after the mark.
    bool BegunAfterMark(uint64_t stamp) const { return Ready() && stamp != 0 && stamp == last_; }
    int Fresh() const { return fresh_; }

private:
    bool marked_ = false;
    uint64_t last_ = 0;
    int fresh_ = 0;
};

// The bound page's readings: each stamp is judged by the first reading of it the plugin saw (with the
// page's grid where the walked UI draws it: shown; without: not shown, or a kept copy of a scan the plugin
// missed, which proves nothing either: unknown is never shown). Bound(): the page click's proof vouched
// for this stamp. Mark(): from now on only a scan begun after this moment shows the page.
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
    // One reading of the page: its stamp, and whether this reading carries the page's grid where the
    // walked UI draws it. Returns what the scan of the latest stamp saw.
    PageView Observe(uint64_t stamp, bool gridShown) {
        if (stamp == 0) return PageView::Unknown;
        if (stamp != last_) { last_ = stamp; shown_ = gridShown; ++fresh_; }
        return shown_ ? PageView::Shown : PageView::NotShown;
    }
    // The latest scan of the page saw it shown (ReadPage picks a tablet from it).
    bool Shown() const { return last_ != 0 && shown_; }
    // ... and that scan began after the last Mark (a stash cell may be clicked).
    bool ShownSinceMark() const { return Shown() && fresh_ >= kFreshScansAfterMark; }

private:
    uint64_t last_ = 0;
    bool shown_ = false;
    int fresh_ = 0;
};

// The withdrawal Ctrl-click of a stash tablet. Its Sanctified verdict (the tooltip's second look, or the
// game's copy of its text) exists only after the game handled the hover, and the game handles its input in
// order: every click the cycle sent before the hover, the page button's included however late the game
// applied it, had taken effect by then. So the bound page is marked at the verdict (PageSight::Mark), and
// the click goes only when a scan of that page begun after the verdict shows it (shownSinceVerdict), the
// checked tablet still lies in the hovered cell (tabletInHoveredCell) and is still that tablet, its mods
// read again now (identityRead, sameTablet). A page the game switched to late shows the bound page hidden:
// the click waits (the step's clock stops the cycle) and the tablet stays in the stash. A cell that holds
// another tablet now sends the cycle back to the page's reading (the new tablet is checked from scratch).
enum class WithdrawalGate { Click, Wait, ReadPageAgain };
inline WithdrawalGate DecideWithdrawalClick(bool pageReadable, bool shownSinceVerdict, bool tabletInHoveredCell,
                                            bool identityRead, bool sameTablet) {
    if (!pageReadable || !shownSinceVerdict) return WithdrawalGate::Wait;
    if (!tabletInHoveredCell) return WithdrawalGate::ReadPageAgain;
    if (!identityRead) return WithdrawalGate::Wait;
    return sameTablet ? WithdrawalGate::Click : WithdrawalGate::ReadPageAgain;
}

// Before a plain left click on the stash or the bench in the world: the inventory panel must be proven
// closed by readings of the bag taken since the hover began (the click would land on an item there).
// Closed needs kPanelClosedReadings scans of the bag (distinct stamps, not the one seen at Begin) that
// found it closed; any reading that saw it open refuses; anything else waits (unknown is never closed).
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

// The mouse cursor proven empty (CursorHoldCheck) stands for the step that asked for it while no
// input was sent since and for kCursorProofValidMs at most: the step may then wait for a measured bag
// reading (the proof's own cursor scans leave the bag as a kept copy) without starting a new proof that
// would leave it a kept copy again.
inline constexpr int kCursorProofValidMs = 500;
inline bool CursorProofStands(bool proven, int64_t msSinceProof) {
    return proven && msSinceProof >= 0 && msSinceProof < kCursorProofValidMs;
}

// ReadPage's hover of a stash tablet: the move's preconditions (the stash controls ready, no key or
// button held, the point on screen) are checked first, and only a tick where they hold reads the
// tablet's mods again and walks the UI for the tooltip baseline (two roots, up to 8000 nodes each). A
// refused tick waits kHoverRetryMs before ReadPage runs again: a held key must never cost that walk on
// consecutive frames (the host disables a plugin whose DrawUI is slow on many frames in a row).
inline constexpr int kHoverRetryMs = 100;
// The same for a click on the stash or the bench object that was refused or found no target (a game
// panel open, the inventory open, a key held, the object not in view): the next attempt (the stash
// objects listed and projected, the panels searched in the game UI) waits kWorldClickRetryMs, never the
// next frame.
inline constexpr int kWorldClickRetryMs = 132;
class HoverThrottle {
public:
    bool Due(Clock::time_point now) const { return next_ == Clock::time_point{} || now >= next_; }
    void Refused(Clock::time_point now, int retryMs = kHoverRetryMs) { next_ = now + std::chrono::milliseconds(retryMs); }
    void Reset() { next_ = {}; }

private:
    Clock::time_point next_{};
};

// The Ctrl+C is sent only when, right before it (after the clipboard snapshot, which can take a
// while), the game is still in front, the stash controls are ready, nothing is held and the cursor is
// still on the hovered tablet: keyboard input goes to whatever window is in front.
enum class CopyGate { Send, Retry, Moved };
inline CopyGate MayInjectCopy(bool foreground, bool ready, bool anyHeld, bool cursorAtHover) {
    if (!foreground || !ready || anyHeld) return CopyGate::Retry;
    if (!cursorAtHover) return CopyGate::Moved;
    return CopyGate::Send;
}

// One clipboard format while the snapshot is taken: data that cannot be read now (no handle, no size,
// a lock refused: a virtual file, a stream, a failed delayed render) will not become readable in the
// next frames, so the check stops at once and sends no Ctrl+C (Refused); only a busy clipboard (opened
// by another program) is retried.
enum class FormatRead { Copy, Refused };
inline FormatRead ClassifyFormatRead(bool handle, size_t size, bool locked) {
    return handle && size > 0 && locked ? FormatRead::Copy : FormatRead::Refused;
}

// Putting the user's clipboard back: another program holding the clipboard open (a clipboard history,
// a manager, an RDP session) only delays it. A busy restore keeps the snapshot and is tried again on
// the next ticks until kClipboardRestoreRetryMs passed; only then is the snapshot let go.
inline constexpr int kClipboardRestoreRetryMs = 2000;
// The game handles the Ctrl+C from its input queue, so a game that stalls (a hitch, stash art loading)
// copies the tablet's text late. The user's snapshot therefore waits for the game's copy this long after
// the Ctrl+C, also after the check gave up on it (the copy's own 2 s deadline) and after a stop; only
// then, with the clipboard still unchanged, is it let go. Kept short: inside it a tablet of the same base
// that the player copies in the game is taken for that late copy (IsHoveredTabletCopy cannot tell them
// apart). A plugin being disabled or unloaded gets no Tick afterwards: it waits for the copy
// kClipboardLeaveSettleMs at most, right there, then lets the snapshot go.
inline constexpr int kClipboardLateCopyMs = 5000;
inline constexpr int kClipboardLeaveSettleMs = 250;
// The late-copy window as a settle decision sees it (DecideClipboardSettle's lateWindowClosed): a change
// is judged by when it was first seen (one first seen after the window closed is never the late copy, also
// when its text is read later), an unchanged clipboard by now.
inline bool LateCopyWindowClosed(bool changeSeen, Clock::time_point firstSeenAt, Clock::time_point now,
                                 Clock::time_point lateDeadline) {
    return (changeSeen ? firstSeenAt : now) >= lateDeadline;
}
inline bool LateCopyMayStillCome(int64_t msSinceCopy) { return msSinceCopy < kClipboardLateCopyMs; }
enum class ClipboardRestore { Restored, LeftAlone, Busy, Failed };
enum class RestoreNext { Done, Retry, GiveUp };
inline RestoreNext AfterRestoreAttempt(ClipboardRestore result, bool retryDeadlinePassed) {
    if (result != ClipboardRestore::Busy) return RestoreNext::Done;
    return retryDeadlinePassed ? RestoreNext::GiveUp : RestoreNext::Retry;
}

// The copied item text as the hovered tablet's verdict. Only the game's copy counts: the clipboard's
// owner window is the game's, or with the owner unknown the text has the game's item-text shape (its
// "--------" sections); a text another program wrote (a clipboard sync, a manager, a trade tool) is
// never taken for the tablet's, whatever it names. The game's copy must name the tablet's base and
// carry its rarity line ("Rarity: Magic" in the client's language) before it can say "not Sanctified";
// a Sanctified marker beside the base leaves the tablet in the stash.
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

// A plain left click on the stash or the bench in the world lands on a game panel that lies over the
// world instead: the passive skill tree (the click allocates a passive), the game menu (its buttons
// log out or leave the game) or the character panel (the click lifts an equipped item). The inventory
// panel has its own proof (PanelClosedCheck). The tree is the host's flag; the menu and the character
// panel are found by control names from the game's own .ui files (metadata/ui/ingamestate:
// escapemenu.ui, characterpanel/characterpanel.ui), the same in every client language. While one is
// open the click is not sent: the step waits with a line that names the panels (its clock bounds it).
// Other panels (social, challenges, ...) are not detected: the README asks to close every panel.
inline constexpr const char* kGameMenuControl = "escape_menu_inner";
inline constexpr const char* kCharacterPanelControl = "frame_character_summary";
struct OpenGamePanels {
    bool passiveTree = false, gameMenu = false, characterPanel = false;
};
inline bool WorldClickBlocked(const OpenGamePanels& open) {
    return open.passiveTree || open.gameMenu || open.characterPanel;
}

// A click on the stash or the bench object goes down only where the object is now: projected again
// right before the button, within kWorldTargetDriftPx of the point the cursor was moved to (the camera
// follows a walking character, so the object moves on screen while the click waits for its checks).
inline constexpr long kWorldTargetDriftPx = 6;
inline bool WorldTargetStill(bool found, long nowX, long nowY, long clickX, long clickY,
                             long tolerance = kWorldTargetDriftPx) {
    return found && CursorWithin(nowX, nowY, clickX, clickY, tolerance);
}

// A stash tab button click (the Tablet stash tab, or the toggle of a collapsed tab list) goes down only
// while the stash is still open and the same button (the toggle, or the tab of the index and name the
// click was meant for, read again from the host) is on screen with its rectangle still holding the
// clicked point. The stash closed (a panel hotkey) or the tab bar scrolled during the hover: the click
// is dropped (its step clicks again), never sent into the world or onto another tab.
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

// The last checks before a plain left click's button goes down (the stash or the bench object, a stash
// tab button, the Tablets subtab button), in this order:
//   1. the target checks (targetCheck): the inventory panel and the game panels over the world, the
//      object projected again or the button still the live, visible control. They read the bag, search
//      the game interface and enumerate the world: tens of milliseconds on the render thread.
//   2. THEN what the player does, read again (readNow): the game still in front (its window, its area,
//      no other POEFixer automation), the cursor still where the click moved it, no key or mouse button
//      held, and the game's window under the cursor. A reading taken before the target checks is that
//      much older when the button goes down: the player may have moved the mouse, pressed a key or a
//      window may have come up under the cursor meanwhile, and the click would land there.
// Retry: nothing goes down, the step clicks again from a new move (a game panel opened, the object or
// the button moved); every other refusal stops the cycle.
enum class WorldTargetCheck { Ready, Retry, InventoryOpen };
struct WorldPressReadings {
    bool foreground = false;      // the game in front: the same window and area, no host automation
    bool cursorAtPoint = false;   // the cursor still within kCursorTolerancePx of the moved-to point
    bool modifierHeld = true;     // Ctrl, Shift, Alt or a Windows key held
    bool buttonHeld = true;       // a mouse button held
    bool overGame = false;        // the root window under the cursor is the game's (ClickTargetIsGame)
};
enum class WorldPress { Press, Retry, StopInventoryOpen, StopFocus, StopCursorMoved, StopModifier, StopMouse, StopNotGame };
template <class TargetCheck, class ReadNow>
WorldPress DecideWorldPress(TargetCheck&& targetCheck, ReadNow&& readNow) {
    switch (targetCheck()) {
        case WorldTargetCheck::InventoryOpen: return WorldPress::StopInventoryOpen;
        case WorldTargetCheck::Retry: return WorldPress::Retry;
        case WorldTargetCheck::Ready: break;
    }
    const WorldPressReadings now = readNow();
    if (!now.foreground) return WorldPress::StopFocus;
    if (!now.cursorAtPoint) return WorldPress::StopCursorMoved;
    if (now.modifierHeld) return WorldPress::StopModifier;
    if (now.buttonHeld) return WorldPress::StopMouse;
    if (!now.overGame) return WorldPress::StopNotGame;
    return WorldPress::Press;
}

// A host flag this plugin set (the StashObjects entity scan): set while the cycle needs it,
// cleared exactly once when the cycle stops or finishes. `set` is the host call.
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
} // namespace TabletReforgeGuards
