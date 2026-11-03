#pragma once
// Whether the hovered stash tablet is Sanctified, judged from the item tooltip in the live UI tree.
// Pure logic over UI walks the controller reads (TabletReforgeController::WalkTooltipRoots):
// tests/IdentityTests.cpp drives it with synthetic layouts, no game.
//
// The tooltip names the tablet's base type (its title) and carries the Sanctified marker line. Many
// other texts name the same base: the Tablet stash's category labels (in ja, ko, th and zh a label IS
// the base name, in en and de it contains it), the user's stash tab names, chat lines linking such a
// tablet, a tooltip still shown for another item. So the tooltip path says "not Sanctified" only on
// positive proof that it read the hovered tablet's own tooltip; anything less is "undecided" and the
// copied item text (Ctrl+C) decides instead (when that cannot decide either, the cycle stops and the
// tablet stays in the stash). A text naming the base counts as the tooltip title (a candidate) only
// when it is:
//   - new since the hover: absent from the look taken right before the cursor was moved onto the
//     tablet (TakeBaseline), so nothing that was already on screen (a label, a chat line, a tab
//     name, a tooltip of an item hovered before) can stand for it;
//   - outside the Tablet stash window (the game-UI panel that holds the stash grid, tab names and
//     labels included) and not lying wholly inside the stash's page area or grid rectangle;
//   - outside the chat (the panel whose control name is `chat_box`);
//   - not a stash label: none of its texts equals the Tablets subtab or a category subtab label of
//     any client language;
//   - near the cursor (the tooltip follows the hovered cell).
// A full look decides "not Sanctified" only with the stash grid found (its window could be set
// aside), exactly one candidate in the whole UI and that one near the cursor, and no marker anywhere.
// It decides "Sanctified" only on a marker inside the near candidate's own element (the tooltip that
// names the base), outside the stash window and the chat. A marker anywhere else proves nothing about
// the hovered tablet: the marker words are substrings of common game text (en "Sanctified Fossil", de
// "Geheiligter Fokus", ko "축성된 화석", Thai rune names), shown in chat lines, the user's stash tab
// names and ground labels; such a look is undecided and the tablet's own copied text decides (it
// carries the marker when the tablet is Sanctified, also when the game draws the tooltip's marker line
// in an element apart from its title).
//
// A look proves nothing it did not read: a walk cut short (the node budget ran out, a visible node lay
// deeper than the depth limit, or a node's text the host would not read: NoteNodeText) may have reached
// the title but not the Sanctified line, so a look
// with such a walk never says "not Sanctified" and never teaches an element, and a look before the
// hover with such a walk counts as no look before it. "Not Sanctified" also needs two agreeing looks
// at least kConfirmLookMs apart (Judge, then Confirm): the same single candidate node with the same
// text, the same title element (its nodes and their texts) and still no marker. A tooltip read while
// the game was still building it (its title shown before its marker line) changes between the two.
//
// To spare the render thread the tooltip's top-level element is remembered, but only from such a
// proven look whose element holds no stash control, no stash label and no chat, and every marker the
// look saw. A later hover then looks before it and first after it at that element alone; it is
// trusted only when the element still holds none of those and exactly one text naming the base, a
// candidate near the cursor. The two looks compare the whole remembered element (its nodes and their
// texts), as two full looks compare the title's top-level element. The element was learned from a
// look that may have seen no marker at all, so it cannot prove where the game draws the Sanctified
// line: the second look of a bounded "not Sanctified" also reads the whole UI for the marker (a
// marker anywhere, or that walk cut short: undecided, the copied text decides). Anything else forgets
// the element and leaves that tablet undecided; the next hover looks at the whole UI again.
#include "GameText.h"
#include "ReforgeUiDiscovery.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace TabletReforge {

// One UI root's walk: its visible nodes (parents by index within the walk, a parent before its
// children) and, per node, its texts normalized (GameText::Normalize of the display text and the
// string id, the control name as an identifier), joined by spaces. complete: the walk read the whole
// visible tree (no budget or depth cut).
struct TooltipWalk {
    std::vector<BenchNode> nodes;
    std::vector<std::string> texts;
    bool complete = true;
    size_t unreadTexts = 0;   // nodes whose text the walk could not read (NoteNodeText)
};

// The host reads an element's text (its std::wstring) only within its own plausibility bounds (length
// and capacity 1 to 1000 characters) and answers "" for any other: a text longer than 1000 characters,
// or one whose buffer once held more, reads exactly like a node without text. A node read "" is a node
// without text only when the string's own header says so (length 0); any other header, or a header the
// plugin could not read, means the walk did not read that node's text. The Sanctified line could be that
// text, so the look did not read the whole UI: the walk counts as cut short (complete false), and a cut
// look never says "not Sanctified" (the copied item text decides).
inline bool UiTextUnread(bool textEmpty, bool headerRead, int64_t length) {
    return textEmpty && (!headerRead || length != 0);
}
inline void NoteNodeText(TooltipWalk& walk, bool textEmpty, bool headerRead, int64_t length) {
    if (!UiTextUnread(textEmpty, headerRead, length)) return;
    ++walk.unreadTexts;
    walk.complete = false;
}

// The second look that confirms "not Sanctified" runs at least this long after the first (more than a
// game frame at 30 fps), never in the same frame.
inline constexpr int kConfirmLookMs = 48;

// How far (client px) a node may lie from the cursor and still be the hovered item's tooltip: a few
// hundred pixels at 1080p, scaled with the client height.
inline float TooltipNearPx(float clientHeight) {
    return (std::max)(160.0f, clientHeight * 0.4f);
}

// The node's rectangle lies within `nearPx` of the point (0 inside it). A node without a size is
// never near: its place is unknown.
inline bool NodeNearPoint(const BenchNode& node, float x, float y, float nearPx) {
    if (!(node.w > 0.0f) || !(node.h > 0.0f) || !std::isfinite(node.x) || !std::isfinite(node.y)) return false;
    const float dx = x < node.x ? node.x - x : (x > node.x + node.w ? x - (node.x + node.w) : 0.0f);
    const float dy = y < node.y ? node.y - y : (y > node.y + node.h ? y - (node.y + node.h) : 0.0f);
    return dx <= nearPx && dy <= nearPx;
}

// The node's rectangle lies wholly inside `area`'s (both with a size).
inline bool NodeInsideRect(const BenchNode& node, const BenchNode& area) {
    if (!(node.w > 0.0f) || !(node.h > 0.0f) || !(area.w > 0.0f) || !(area.h > 0.0f)) return false;
    return node.x >= area.x && node.y >= area.y &&
        node.x + node.w <= area.x + area.w && node.y + node.h <= area.y + area.h;
}

// The chat panel (live-verified control name `chat_box`, GameLibrary UiElementBaseOffset::ChatPanelPtr).
inline bool IsChatBoxName(std::string_view controlName) {
    return TabletHelper::NormalizeIdentifier(controlName) == "chatbox";
}

// One of the joined text's parts equals a Tablet stash label of any language. Normalized parts hold
// no spaces, so a part is a run between spaces.
inline bool JoinedTextHasStashLabel(std::string_view joined) {
    size_t start = 0;
    while (start <= joined.size()) {
        const size_t end = (std::min)(joined.find(' ', start), joined.size());
        if (end > start && GameText::IsStashLabelNormalized(joined.substr(start, end - start))) return true;
        start = end + 1;
    }
    return false;
}

// The Tablet stash as the cycle found it (TabletStashTargets): what the judge keeps apart from the
// tooltip.
struct TooltipScene {
    uintptr_t gameUiRoot = 0;              // the stash window is the child of this root holding the grid
    BenchNode stashPanel, stashGrid;       // the page area and the grid: address and rectangle
    std::vector<uintptr_t> stashControls;  // the Tablets subtab, the category and the page buttons
};

// The texts naming the base that were on screen right before the hover (TooltipJudge::TakeBaseline).
struct TooltipBaseline {
    bool taken = false;
    bool complete = true;                  // every walk of the look read its whole tree
    uintptr_t element = 0;                 // 0: both UI roots were looked at; else this element alone
    std::string base;
    std::unordered_set<uintptr_t> titles;  // their nodes
};

struct TooltipScan {
    int titles = 0;            // nodes naming the base, anywhere looked at
    int candidates = 0;        // of them, not set aside (below): they may be the tooltip title
    int nearCandidates = 0;    // of the candidates, near the cursor
    // Titles set aside, by the first reason that applies.
    int inStash = 0;           // inside the Tablet stash window (or below one of its controls)
    int overStash = 0;         // lying wholly inside the stash's page area or grid rectangle
    int inChat = 0;            // inside the chat
    int labels = 0;            // a Tablet stash label
    int beforeHover = 0;       // already on screen before the hover, or no look before it to tell
    int farCandidates = 0;     // (= candidates - nearCandidates)
    bool gridFound = false;    // the stash grid was among the nodes looked at
    bool stashSeen = false;    // a node of the Tablet stash (grid, page area, its controls or window)
    bool chatSeen = false;     // a node of the chat
    bool labelSeen = false;    // a node whose text is a stash label
    bool markerFound = false;  // a Sanctified marker anywhere looked at
    // A marker in the first near candidate's element, outside the stash window and the chat: the hovered
    // tablet's own (markerInTitle); a marker anywhere else (markerElsewhere) proves nothing about it.
    bool markerInTitle = false, markerElsewhere = false;
    uintptr_t titleElement = 0;          // the first near candidate's top-level element (0: none)
    bool markersInTitleElement = true;   // every marker seen lies in that element's subtree
    bool titleElementClean = false;      // that element holds no stash node, chat or stash label
    size_t nodes = 0;          // distinct nodes looked at
    bool complete = true;      // every walk read its whole tree (no budget or depth cut)
    // The first near candidate (the title) and its element as this look read them: what a second look
    // must find unchanged (TooltipJudge::Confirm). The hash runs over the element's nodes in walk order
    // (addresses and texts); 0 nodes: no element to compare.
    uintptr_t titleNode = 0;
    std::string titleText;
    uint64_t titleSubtreeHash = 0;
    size_t titleSubtreeNodes = 0;
};

// FNV-1a, 64 bit, over raw bytes (the title element's identity across two looks).
inline uint64_t HashBytes(uint64_t hash, const void* data, size_t size) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i) { hash ^= bytes[i]; hash *= 1099511628211ull; }
    return hash;
}

// One look over the walks (a node reached from two roots counts once, at its first place).
// `before`: the baseline's nodes (nullptr: no look before the hover covers these walks, so no title
// can be proven new and none is a candidate). `boundedElement`: the walk's root is the remembered
// element, and the title's element is that whole walk (not the title's top-level ancestor inside it,
// which in a popup whose lines are its direct children is the title node alone).
inline TooltipScan ScanTooltipWalks(const std::vector<TooltipWalk>& walks, const std::string& expectedBase,
                                    float cursorX, float cursorY, float nearPx, const TooltipScene& scene,
                                    const std::unordered_set<uintptr_t>* before, bool boundedElement = false) {
    TooltipScan scan;
    for (const auto& walk : walks) if (!walk.complete) scan.complete = false;
    if (expectedBase.empty()) return scan;
    std::unordered_set<uintptr_t> stashControls(scene.stashControls.begin(), scene.stashControls.end());
    if (scene.stashPanel.address) stashControls.insert(scene.stashPanel.address);
    if (scene.stashGrid.address) stashControls.insert(scene.stashGrid.address);

    // Per walk: which nodes lie in the stash window and in the chat (by structure, valid for a node
    // repeated from an earlier walk too); per address: whether its text is a stash label (from its
    // first place, where its text was read).
    std::vector<std::vector<char>> inStash(walks.size()), inChat(walks.size());
    std::unordered_map<uintptr_t, bool> labelNode;
    for (size_t w = 0; w < walks.size(); ++w) {
        const auto& nodes = walks[w].nodes;
        auto& stash = inStash[w];
        auto& chat = inChat[w];
        stash.assign(nodes.size(), 0);
        chat.assign(nodes.size(), 0);
        // The stash window: the ancestor of the grid right below the game-UI root (else the grid's
        // top-level element in this walk, a wider area: setting more aside is the safe side).
        std::optional<size_t> window;
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (!scene.stashGrid.address || nodes[i].address != scene.stashGrid.address) continue;
            scan.gridFound = true;
            size_t at = i;
            for (size_t step = 0; step < nodes.size(); ++step) {
                const int parent = nodes[at].parent;
                if (parent < 0 || static_cast<size_t>(parent) >= nodes.size()) break;
                if (scene.gameUiRoot && nodes[static_cast<size_t>(parent)].address == scene.gameUiRoot) { window = at; break; }
                at = static_cast<size_t>(parent);
            }
            if (!window) window = TopLevelAncestor(nodes, i);
            if (!window) window = i;
            break;
        }
        for (size_t i = 0; i < nodes.size(); ++i) {
            const int parent = nodes[i].parent;
            // A parent listed after its child: the structure cannot be trusted, the node is set aside.
            const bool broken = parent >= 0 && static_cast<size_t>(parent) >= i;
            const bool parentStash = parent >= 0 && !broken && stash[static_cast<size_t>(parent)];
            const bool parentChat = parent >= 0 && !broken && chat[static_cast<size_t>(parent)];
            stash[i] = broken || parentStash || (window && *window == i) || stashControls.contains(nodes[i].address);
            chat[i] = broken || parentChat || IsChatBoxName(nodes[i].name);
            if (stash[i]) scan.stashSeen = true;
            if (chat[i]) scan.chatSeen = true;
            const std::string& text = i < walks[w].texts.size() ? walks[w].texts[i] : std::string();
            if (!labelNode.contains(nodes[i].address)) labelNode[nodes[i].address] = JoinedTextHasStashLabel(text);
        }
    }

    std::unordered_set<uintptr_t> seen, titleSubtree;
    struct MarkerAt { uintptr_t address; bool aside; };   // aside: in the stash window or the chat
    std::vector<MarkerAt> markers;
    for (size_t w = 0; w < walks.size(); ++w) {
        const auto& walk = walks[w];
        for (size_t index = 0; index < walk.nodes.size(); ++index) {
            const auto& node = walk.nodes[index];
            if (!seen.insert(node.address).second) continue;
            ++scan.nodes;
            const std::string& text = index < walk.texts.size() ? walk.texts[index] : std::string();
            const bool label = labelNode[node.address];
            if (label) scan.labelSeen = true;
            if (text.find(expectedBase) != std::string::npos) {
                ++scan.titles;
                if (inStash[w][index]) ++scan.inStash;
                else if (NodeInsideRect(node, scene.stashPanel) || NodeInsideRect(node, scene.stashGrid)) ++scan.overStash;
                else if (inChat[w][index]) ++scan.inChat;
                else if (label) ++scan.labels;
                else if (!before || before->contains(node.address)) ++scan.beforeHover;
                else {
                    ++scan.candidates;
                    if (!NodeNearPoint(node, cursorX, cursorY, nearPx)) ++scan.farCandidates;
                    else if (++scan.nearCandidates == 1) {
                        scan.titleNode = node.address;
                        scan.titleText = text;
                        std::optional<size_t> top;
                        if (!boundedElement) top = TopLevelAncestor(walk.nodes, index);
                        else if (!walk.nodes.empty() && walk.nodes.front().parent < 0) top = 0;
                        if (top) {
                            scan.titleElement = walk.nodes[*top].address;
                            scan.titleElementClean = true;
                            uint64_t hash = 14695981039346656037ull;
                            for (size_t other = 0; other < walk.nodes.size(); ++other) {
                                if (!Descendant(walk.nodes, other, *top)) continue;
                                const uintptr_t address = walk.nodes[other].address;
                                titleSubtree.insert(address);
                                static const std::string kNoText;
                                const std::string& otherText = other < walk.texts.size() ? walk.texts[other] : kNoText;
                                hash = HashBytes(hash, &address, sizeof(address));
                                hash = HashBytes(hash, otherText.data(), otherText.size());
                                hash = HashBytes(hash, "|", 1);
                                ++scan.titleSubtreeNodes;
                                if (inStash[w][other] || inChat[w][other] || labelNode[address])
                                    scan.titleElementClean = false;
                            }
                            scan.titleSubtreeHash = hash;
                        }
                    }
                }
            }
            // Normalized parts hold no spaces, so a hit in the joined text is a hit inside one part.
            if (GameText::HasSanctifiedMarkerNormalized(text)) {
                scan.markerFound = true;
                markers.push_back({node.address, inStash[w][index] != 0 || inChat[w][index] != 0});
            }
        }
    }
    for (const auto& marker : markers) {
        const bool inTitle = titleSubtree.contains(marker.address);
        if (!inTitle) scan.markersInTitleElement = false;
        if (inTitle && !marker.aside) scan.markerInTitle = true;
        else scan.markerElsewhere = true;
    }
    return scan;
}

// A full look (both UI roots, after a full baseline) proves the hovered tablet's tooltip: it read both
// trees whole, the stash grid was found (its window could be set aside), and exactly one candidate in
// the whole UI, near the cursor.
inline bool FullLookProvesTooltip(const TooltipScan& full) {
    return full.complete && full.gridFound && full.candidates == 1 && full.nearCandidates == 1;
}
// The full look's verdict: Sanctified on a marker in the near candidate's own element (the safe side,
// also from a walk cut short); undecided on a marker elsewhere (a chat line, a tab name, a ground label
// can carry the word: the copied text decides); not Sanctified only on proof with no marker at all;
// otherwise undecided.
inline std::optional<bool> FullLookVerdict(const TooltipScan& full) {
    if (full.nearCandidates > 0 && full.markerInTitle) return true;
    if (full.markerFound) return std::nullopt;
    if (FullLookProvesTooltip(full)) return false;
    return std::nullopt;
}
// Such a proven look may remember the title's element: it holds no stash node, chat or stash label,
// and every marker the look saw.
inline bool MayLearnTooltipElement(const TooltipScan& full) {
    return FullLookProvesTooltip(full) && full.titleElement != 0 && full.titleElementClean &&
        full.markersInTitleElement;
}
// A look at the remembered element alone stands for the tooltip only while the element holds no
// stash node, chat or stash label, and exactly one text naming the base: a candidate near the cursor.
inline bool BoundedLookHolds(const TooltipScan& bounded) {
    return !bounded.stashSeen && !bounded.chatSeen && !bounded.labelSeen &&
        bounded.titles == 1 && bounded.candidates == 1 && bounded.nearCandidates == 1;
}
// The bounded look's verdict: Sanctified on its marker, not Sanctified only with the element read
// whole, otherwise undecided.
inline std::optional<bool> BoundedLookVerdict(const TooltipScan& bounded) {
    if (!BoundedLookHolds(bounded)) return std::nullopt;
    if (bounded.markerFound) return true;
    if (!bounded.complete) return std::nullopt;
    return false;
}
// Two looks agree on "not Sanctified": the same title node with the same text, in the same element
// read the same (its nodes and their texts).
inline bool LooksAgree(const TooltipScan& first, const TooltipScan& second) {
    return first.titleNode != 0 && first.titleSubtreeNodes > 0 &&
        second.titleNode == first.titleNode && second.titleText == first.titleText &&
        second.titleElement == first.titleElement &&
        second.titleSubtreeHash == first.titleSubtreeHash && second.titleSubtreeNodes == first.titleSubtreeNodes;
}

// The whole UI read for the Sanctified marker alone: the second look of a "not Sanctified" verdict
// that looked at the remembered element (the element cannot prove where the game draws the marker).
// complete: every walk read its whole tree; a marker anywhere withholds "not Sanctified" (the copied
// text then decides, the safe side), but never says "Sanctified" by itself.
struct MarkerSweep {
    bool taken = false;
    bool complete = true;
    bool markerFound = false;
    size_t nodes = 0;
};
inline MarkerSweep SweepMarkers(const std::vector<TooltipWalk>& walks) {
    MarkerSweep sweep;
    sweep.taken = true;
    for (const auto& walk : walks) {
        if (!walk.complete) sweep.complete = false;
        sweep.nodes += walk.nodes.size();
        for (const auto& text : walk.texts)
            if (GameText::HasSanctifiedMarkerNormalized(text)) sweep.markerFound = true;
    }
    return sweep;
}

// The verdict for one hovered tablet and the remembered element across the cycle's checks.
class TooltipJudge {
public:
    enum class Look { None, Element, Roots };
    struct Verdict {
        std::optional<bool> sanctified;   // nullopt: undecided (copy the item text), or confirmDue
        Look look = Look::None;           // what decided: nothing walked, the element, both roots
        bool baseline = false;            // a complete look before this hover existed for the base
        // This look says "not Sanctified": it counts only once Confirm, at least kConfirmLookMs later,
        // agrees (sanctified stays nullopt until then).
        bool confirmDue = false;
        TooltipScan scan;                 // the look that decided
        MarkerSweep sweep;                // a bounded confirmation's walk of the whole UI for the marker
    };

    // Right BEFORE the cursor is moved onto the tablet: the texts naming its base already on screen.
    // Looks at the remembered element alone when there is one, else at both roots. One baseline
    // serves one hover: Judge consumes it.
    template <class WalkRoots>
    void TakeBaseline(const std::string& expectedBase, uintptr_t uiRoot, uintptr_t gameUiRoot, WalkRoots&& walk) {
        baseline_ = {};
        pending_ = {};
        if (expectedBase.empty()) return;
        baseline_.taken = true;
        baseline_.base = expectedBase;
        baseline_.element = element_;
        const auto walks = element_ ? walk(std::vector<uintptr_t>{element_})
                                    : walk(std::vector<uintptr_t>{uiRoot, gameUiRoot});
        for (const auto& w : walks) {
            if (!w.complete) baseline_.complete = false;
            for (size_t i = 0; i < w.nodes.size() && i < w.texts.size(); ++i)
                if (w.texts[i].find(expectedBase) != std::string::npos) baseline_.titles.insert(w.nodes[i].address);
        }
    }

    // walk(roots): the TooltipWalk of each root (a root that is gone or hidden gives no nodes).
    template <class WalkRoots>
    Verdict Judge(const std::string& expectedBase, float cursorX, float cursorY, float nearPx,
                  uintptr_t uiRoot, uintptr_t gameUiRoot, const TooltipScene& scene, WalkRoots&& walk) {
        Verdict verdict;
        TooltipBaseline baseline = std::move(baseline_);
        baseline_ = {};
        pending_ = {};
        if (expectedBase.empty()) { element_ = 0; return verdict; }
        // No look before this hover (or one for another tablet), or one cut short: nothing can be
        // proven new.
        if (!baseline.taken || baseline.base != expectedBase) return verdict;
        if (!baseline.complete) { element_ = 0; return verdict; }
        verdict.baseline = true;
        if (baseline.element != element_) { element_ = 0; return verdict; }
        // The element alone when one is remembered (the look before the hover covered only it); the
        // element no longer standing for the tooltip alone leaves this tablet undecided and forgets it,
        // so the next hover looks at the whole UI.
        verdict.look = element_ ? Look::Element : Look::Roots;
        verdict.scan = LookAt(verdict.look, expectedBase, cursorX, cursorY, nearPx, uiRoot, gameUiRoot, scene,
                              baseline.titles, walk);
        const auto result = Decide(verdict.look, verdict.scan);
        if (result == std::optional<bool>(false)) {
            // Not Sanctified on this look: held until a second look agrees (Confirm).
            if (verdict.scan.titleSubtreeNodes == 0) { element_ = 0; return verdict; }
            pending_.taken = true;
            pending_.look = verdict.look;
            pending_.base = expectedBase;
            pending_.element = element_;
            pending_.before = std::move(baseline.titles);
            pending_.first = verdict.scan;
            verdict.confirmDue = true;
            return verdict;
        }
        verdict.sanctified = result;
        Learn(verdict.look, verdict.scan, result);
        return verdict;
    }

    // The second look of a "not Sanctified" verdict (Judge's confirmDue), at least kConfirmLookMs after
    // the first, of the same kind (the remembered element, or both roots) against the same look before
    // the hover: not Sanctified only when it agrees with the first (LooksAgree) and still finds no
    // marker; Sanctified when it now finds one in the title's element; otherwise undecided (the element
    // forgotten). After a bounded look that agrees, the whole UI is read for the marker too
    // (SweepMarkers): a marker anywhere (the tooltip's marker line drawn apart from the learned element,
    // or a stray word in a chat line or a tab name) or a walk cut short leaves the tablet undecided and
    // forgets the element: its copied text decides.
    template <class WalkRoots>
    Verdict Confirm(const std::string& expectedBase, float cursorX, float cursorY, float nearPx,
                    uintptr_t uiRoot, uintptr_t gameUiRoot, const TooltipScene& scene, WalkRoots&& walk) {
        Verdict verdict;
        Pending pending = std::move(pending_);
        pending_ = {};
        if (!pending.taken || pending.base != expectedBase || pending.element != element_) {
            element_ = 0;
            return verdict;
        }
        verdict.baseline = true;
        verdict.look = pending.look;
        verdict.scan = LookAt(pending.look, expectedBase, cursorX, cursorY, nearPx, uiRoot, gameUiRoot, scene,
                              pending.before, walk);
        const auto result = Decide(pending.look, verdict.scan);
        if (result == std::optional<bool>(true)) {
            verdict.sanctified = result;
            Learn(pending.look, verdict.scan, result);
            return verdict;
        }
        if (result == std::optional<bool>(false) && LooksAgree(pending.first, verdict.scan)) {
            if (pending.look == Look::Element) {
                verdict.sweep = SweepMarkers(walk(std::vector<uintptr_t>{uiRoot, gameUiRoot}));
                if (verdict.sweep.markerFound || !verdict.sweep.complete) { element_ = 0; return verdict; }
            }
            verdict.sanctified = result;
            Learn(pending.look, verdict.scan, result);
            return verdict;
        }
        element_ = 0;
        return verdict;
    }
    uintptr_t Element() const { return element_; }
    bool HasBaseline() const { return baseline_.taken; }
    bool ConfirmPending() const { return pending_.taken; }
    void DropBaseline() { baseline_ = {}; pending_ = {}; }
    void Forget() { element_ = 0; baseline_ = {}; pending_ = {}; }

private:
    struct Pending {
        bool taken = false;
        Look look = Look::None;
        std::string base;
        uintptr_t element = 0;
        std::unordered_set<uintptr_t> before;   // the titles of the look before the hover
        TooltipScan first;                      // the first look
    };

    template <class WalkRoots>
    TooltipScan LookAt(Look look, const std::string& expectedBase, float cursorX, float cursorY, float nearPx,
                       uintptr_t uiRoot, uintptr_t gameUiRoot, const TooltipScene& scene,
                       const std::unordered_set<uintptr_t>& before, WalkRoots& walk) const {
        const auto walks = look == Look::Element ? walk(std::vector<uintptr_t>{element_})
                                                 : walk(std::vector<uintptr_t>{uiRoot, gameUiRoot});
        return ScanTooltipWalks(walks, expectedBase, cursorX, cursorY, nearPx, scene, &before, look == Look::Element);
    }
    static std::optional<bool> Decide(Look look, const TooltipScan& scan) {
        return look == Look::Element ? BoundedLookVerdict(scan) : FullLookVerdict(scan);
    }
    // After a look: an undecided one forgets the element; the element look keeps it while it held; a
    // full look teaches the title's element only from a complete proven look.
    void Learn(Look look, const TooltipScan& scan, const std::optional<bool>& result) {
        if (!result) { element_ = 0; return; }
        if (look == Look::Roots) element_ = MayLearnTooltipElement(scan) ? scan.titleElement : 0;
    }

    uintptr_t element_ = 0;
    TooltipBaseline baseline_;
    Pending pending_;
};

} // namespace TabletReforge
