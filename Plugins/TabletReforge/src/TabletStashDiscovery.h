#pragma once
#include "ReforgePlan.h"          // LooksLikeTablet
#include "ReforgeUiDiscovery.h"
#include <array>
#include <limits>
#include <optional>
#include <set>

namespace TabletReforge {
using TabletHelper::ClassifyFromText;

// POE2's Tablet tab has eight tablet categories followed by a non-tablet
// control. Keep this list in the order confirmed from the user's stash UI.
inline constexpr std::array<const char*, 8> StashCategoryOrder{
    "Irradiated", "Ritual", "Expedition", "Delirium",
    "Breach", "Abyss", "Temple", "Overseer"};
// The category squares the Tablets subtab draws: the eight above and Unique Tablets last
// (FragmentStashTabSubStashGroup TabletsPrecursor .. TabletsUnique; nine in the live 1.0 reads). A walk with
// another count gives no targets: with a square missing, every later category would move one place.
inline constexpr size_t kTabletCategorySquares = StashCategoryOrder.size() + 1;
// The Trials subtab's category squares (TrialsSekhemas, TrialsChaos): a page area with a 12x8 grid and at
// most this many squares is another subtab of the Fragment tab, not the Tablets pane (TabletsPaneShown).
inline constexpr size_t kTrialsCategorySquares = 2;

struct TabletStashSlot {
    int x = -1;
    int y = -1;
    BenchNode cell;
};

struct TabletStashTargets {
    BenchNode panel;
    BenchNode grid;
    BenchNode tabletTab;
    std::vector<BenchNode> categories;
    std::vector<BenchNode> pages;
    std::vector<TabletStashSlot> occupiedSlots;
    float cellSize = 0;
    // The element holding the Tablets subtab button (the Fragment tab's subtab row): with the page area
    // below, what identifies this pane while the host cannot tell the shown tab (TabletTabSelection).
    uintptr_t subtabRow = 0;
    // The innermost pages_container holding the grid (else the panel's): the tab's own page area. Live
    // 1.0 reads (2026-12-16): the outer pages_container (`panel`) is one element for every stash tab, the
    // inner one is the same for the Tablets and Trials subtabs of one tab and another for another tab.
    uintptr_t pageArea = 0;
};

enum class TabletStashPageMatchState { Matched, Empty, Missing, Ambiguous };
struct TabletStashPageMatch {
    TabletStashPageMatchState state = TabletStashPageMatchState::Missing;
    PluginSDK::Inventory inventory;
};

// The UI page's occupied cells (the walked tablet_use_label tiles).
inline std::set<std::pair<int, int>> TabletStashUiSlots(const TabletStashTargets& targets) {
    std::set<std::pair<int, int>> slots;
    for (const auto& item : targets.occupiedSlots) {
        if (item.x >= 0 && item.x < 12 && item.y >= 0 && item.y < 8)
            slots.emplace(item.x, item.y);
    }
    return slots;
}

// The inventory is a 12x8 page of `category` tablets only (1x1, inside the grid); its cells in `slots`.
inline bool ReadTabletStashSlots(const PluginSDK::Inventory& inventory, const std::string& category,
                                 std::set<std::pair<int, int>>& slots) {
    if (inventory.TotalBoxesX != 12 || inventory.TotalBoxesY != 8) return false;
    for (const auto& item : inventory.Items) {
        if (!LooksLikeTablet(item.Path, item.BaseTypeName) ||
            ClassifyFromText(item.Path, item.BaseTypeName) != category ||
            item.SlotX < 0 || item.SlotY < 0 || item.Width != 1 || item.Height != 1 ||
            item.SlotX >= 12 || item.SlotY >= 8)
            return false;
        slots.emplace(item.SlotX, item.SlotY);
    }
    return true;
}

// This reading carries the page's grid where the walked UI draws it: the host measured it shown (a
// 12x8 inventory whose UI element was visible in the scan that published this reading).
inline bool StashPageGridShown(const TabletStashTargets& targets, const PluginSDK::Inventory& inventory) {
    if (inventory.TotalBoxesX != 12 || inventory.TotalBoxesY != 8 || !inventory.Grid.Valid ||
        inventory.Grid.CellSize <= 1.f || targets.cellSize <= 1.f)
        return false;
    const float originTolerance = (std::max)(2.5f, targets.cellSize * .25f);
    const float cellTolerance = (std::max)(2.5f, targets.cellSize * .05f);
    return std::abs(inventory.Grid.GridScreenX - targets.grid.x) <= originTolerance &&
        std::abs(inventory.Grid.GridScreenY - targets.grid.y) <= originTolerance &&
        std::abs(inventory.Grid.CellSize - targets.cellSize) <= cellTolerance;
}

// The page's reading agrees with the walked UI page: Empty when neither lists a tablet (an empty item
// list during a page refresh alone is no proof), Matched when every item is a tablet of the category
// and the cells are the UI's (or the UI listed none), else Missing.
inline TabletStashPageMatchState MatchStashPageContents(const TabletStashTargets& targets,
    const PluginSDK::Inventory& inventory, const std::string& category) {
    const auto uiSlots = TabletStashUiSlots(targets);
    if (inventory.TotalBoxesX != 12 || inventory.TotalBoxesY != 8) return TabletStashPageMatchState::Missing;
    if (inventory.Items.empty())
        return uiSlots.empty() ? TabletStashPageMatchState::Empty : TabletStashPageMatchState::Missing;
    std::set<std::pair<int, int>> slots;
    if (!ReadTabletStashSlots(inventory, category, slots)) return TabletStashPageMatchState::Missing;
    return uiSlots.empty() || slots == uiSlots ? TabletStashPageMatchState::Matched : TabletStashPageMatchState::Missing;
}

// The shown page among the host's inventories, by its live grid geometry alone (inactive pages and
// categories carry Grid.Valid=false): the page click's binding (AwaitPage) and the debug recording. Two
// pages can list the same cells, so the cells never pick a page here; a page without a measured grid is
// Missing (the caller waits for a scan that measures it), two measured ones are Ambiguous.
inline TabletStashPageMatch MatchVisibleStashPage(const TabletStashTargets& targets,
    const std::vector<PluginSDK::Inventory>& inventories, const std::string& category) {
    std::vector<const PluginSDK::Inventory*> geometryMatches;
    for (const auto& inventory : inventories) {
        if (!StashPageGridShown(targets, inventory)) continue;
        if (MatchStashPageContents(targets, inventory, category) != TabletStashPageMatchState::Missing)
            geometryMatches.push_back(&inventory);
    }
    if (geometryMatches.size() == 1) {
        const auto& inventory = *geometryMatches.front();
        return {inventory.Items.empty() ? TabletStashPageMatchState::Empty : TabletStashPageMatchState::Matched, inventory};
    }
    if (geometryMatches.size() > 1) return {TabletStashPageMatchState::Ambiguous, {}};
    return {TabletStashPageMatchState::Missing, {}};
}

// The page the cycle is bound to, read from its own inventory only: `shown` is what the page's sight
// (CycleGuards.h PageSight) says of this reading's stamp. A page not shown is Missing whatever cells it
// lists (a hidden page and the shown one can list the same cells), never matched by its contents.
inline TabletStashPageMatch MatchBoundStashPage(const TabletStashTargets& targets, const PluginSDK::Inventory& inventory,
    const std::string& category, bool shown) {
    if (!shown || inventory.InventoryId == 0) return {TabletStashPageMatchState::Missing, {}};
    const auto state = MatchStashPageContents(targets, inventory, category);
    if (state == TabletStashPageMatchState::Missing) return {state, {}};
    return {state, inventory};
}

inline std::optional<POINT> TabletStashSlotCenter(const TabletStashTargets& targets, int x, int y) {
    if (x < 0 || x >= 12 || y < 0 || y >= 8 || targets.cellSize <= 1.f) return std::nullopt;
    const float px = targets.grid.x + (static_cast<float>(x) + .5f) * targets.cellSize;
    const float py = targets.grid.y + (static_cast<float>(y) + .5f) * targets.cellSize;
    return POINT{static_cast<LONG>(std::lround(px)), static_cast<LONG>(std::lround(py))};
}

// A withdrawal the bag confirmed emptied the stash cell (x, y): the cached UI page drops that cell
// instead of the whole UI tree being walked again (a tablet never moves within a stash page by
// itself). True when the cell was listed.
inline bool EraseOccupiedSlot(TabletStashTargets& targets, int x, int y) {
    const auto before = targets.occupiedSlots.size();
    targets.occupiedSlots.erase(std::remove_if(targets.occupiedSlots.begin(), targets.occupiedSlots.end(),
        [&](const TabletStashSlot& slot) { return slot.x == x && slot.y == y; }), targets.occupiedSlots.end());
    return targets.occupiedSlots.size() != before;
}

inline bool SameControl(const BenchNode& a, const BenchNode& b, float tolerance = 3.f) {
    return std::abs(a.CenterX() - b.CenterX()) <= tolerance &&
        std::abs(a.CenterY() - b.CenterY()) <= tolerance;
}

inline bool IsNumericText(const std::string& text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](unsigned char c) {
        return c >= '0' && c <= '9';
    });
}

// The game's UI scale for the pixel floors below: the game window's client height over 1080, the height
// the floors were measured at (the stash UI grows and shrinks with the window height). The floors were
// absolute before 1.1.5, so a window under about 680 px high never found the pane (live 1.0 read at
// 800x600, 2026-12-16: the page area 354 px wide against a 400 px floor). Not a finite positive height: 1.
inline float UiScaleForHeight(float clientHeight) {
    return std::isfinite(clientHeight) && clientHeight > 0.f ? clientHeight / 1080.f : 1.f;
}
inline float UsableScale(float scale) { return std::isfinite(scale) && scale > 0.f ? scale : 1.f; }

// The Tablets pane's page area: a `pages_container` of the stash's size below the UI root.
inline bool TabletPagesPanelShape(const BenchNode& node, float scale = 1.f) {
    const float s = UsableScale(scale);
    return node.name == "pages_container" && node.parent >= 0 && !(node.w < 400 * s) && !(node.h < 250 * s);
}
// A rectangle of a 12x8 tablet grid's size and proportions (the grid candidates below a page area).
inline bool TabletGridCandidateShape(const BenchNode& node, float scale = 1.f) {
    const float s = UsableScale(scale);
    return !(node.w < 250 * s || node.h < 150 * s || node.w / node.h < 1.42f || node.w / node.h > 1.56f);
}
// Its twelve columns and eight rows give nearly square cells.
inline bool TabletGridCellsSquare(const BenchNode& node) {
    const float cellW = node.w / 12.f, cellH = node.h / 8.f;
    return !(std::abs(cellW - cellH) > (std::max)(2.f, cellW * .08f));
}

// The category buttons of a pane: squares of about one cell, centred 1 to 3.5 cells above the grid,
// inside the page area `panelIndex`, sorted by x. The category row, the page buttons and the Tablets
// subtab are descendants of the outer pages_container (live 1.0 read, 2026-12-16). A square counts
// whether or not its counter is drawn (before 1.1.5 only a square with a numeric counter did, so a
// category shown without one would have moved every later category one place). Squares within a third
// of a cell are one control (the button and a child drawn over it); the first walked, the outer one, is
// kept. Two categories lie more than a cell apart.
inline std::vector<BenchNode> CategorySquares(const std::vector<BenchNode>& nodes, size_t panelIndex,
                                              const BenchNode& grid, float cell) {
    std::vector<BenchNode> squares;
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (i == panelIndex || !Descendant(nodes, i, panelIndex)) continue;
        const auto& button = nodes[i];
        if (button.w < cell * .9f || button.w > cell * 1.35f ||
            std::abs(button.w - button.h) > cell * .15f ||
            button.CenterY() >= grid.y - cell || button.CenterY() <= grid.y - cell * 3.5f)
            continue;
        if (std::none_of(squares.begin(), squares.end(),
            [&](const auto& old) { return SameControl(old, button, cell * .3f); })) squares.push_back(button);
    }
    std::sort(squares.begin(), squares.end(), [](const auto& a, const auto& b) { return a.CenterX() < b.CenterX(); });
    return squares;
}


// A control's rectangle (client px) the host names, such as a stash tab button.
struct UiRect {
    float x = 0, y = 0, w = 0, h = 0;
};
// The node's centre lies inside the rect (a walked control and the host's rect of the same control share
// it; a control that only touches the rect, such as the subtab next to a tab list, does not).
inline bool NodeCentreInRect(const BenchNode& node, const UiRect& rect) {
    if (!(rect.w > 0) || !(rect.h > 0) || !(node.w > 0) || !(node.h > 0)) return false;
    const float cx = node.CenterX(), cy = node.CenterY();
    return cx >= rect.x && cx < rect.x + rect.w && cy >= rect.y && cy < rect.y + rect.h;
}
// The stash tab buttons and tab list entries the host reports on screen (and its tab list toggle): a
// walked control on one of them is never taken for a subtab of the Fragment tab (a user may name tabs
// "Tablets" or "Fragments"). A rect the host reports off screen (the entry of a collapsed tab list) is no
// drawn control, so it never hides one.
inline std::vector<UiRect> StashTabButtonsOnScreen(const PluginSDK::StashTabList& tabs) {
    std::vector<UiRect> rects;
    for (const auto& tab : tabs.Tabs)
        if (tab.OnScreen) rects.push_back({tab.X, tab.Y, tab.W, tab.H});
    if (tabs.Toggle.OnScreen) rects.push_back({tabs.Toggle.X, tabs.Toggle.Y, tabs.Toggle.W, tabs.Toggle.H});
    return rects;
}
// The node is one of the stash tab buttons or tab list entries the host reports (a user may name a stash
// tab like a subtab of the Fragment tab).
inline bool OnStashTabButton(const BenchNode& node, const std::vector<UiRect>& stashTabButtons) {
    return std::any_of(stashTabButtons.begin(), stashTabButtons.end(),
                       [&](const UiRect& tab) { return NodeCentreInRect(node, tab); });
}
// The buttons of a subtab row labelled with a game text `isLabel` accepts: the parent of such a label, of a
// subtab button's size, on no stash tab button the host reports (indices into `nodes`).
inline std::vector<size_t> LabelledSubtabButtons(const std::vector<BenchNode>& nodes,
                                                 const std::vector<UiRect>& stashTabButtons,
                                                 bool (*isLabel)(std::string_view), float scale = 1.f) {
    const float s = UsableScale(scale);
    std::vector<size_t> buttons;
    for (size_t i = 0; i < nodes.size(); ++i) {
        const int parent = nodes[i].parent;
        if (parent < 0 || static_cast<size_t>(parent) >= nodes.size() || !isLabel(nodes[i].text)) continue;
        const auto& button = nodes[static_cast<size_t>(parent)];
        if (!(button.w > 70 * s) || !(button.h > 22 * s) || button.w > 600 * s || button.h > 120 * s) continue;
        if (OnStashTabButton(button, stashTabButtons)) continue;
        buttons.push_back(static_cast<size_t>(parent));
    }
    return buttons;
}
// The button `t` has one of `others` beside it in its row: the same height, centred on the same line,
// next to it (not over it) and within four button widths.
inline bool BesideSubtab(const std::vector<BenchNode>& nodes, size_t t, const std::vector<size_t>& others) {
    const auto& tab = nodes[t];
    return std::any_of(others.begin(), others.end(), [&](size_t f) {
        const auto& other = nodes[f];
        return f != t &&
            std::abs(other.CenterY() - tab.CenterY()) <= (std::max)(3.f, tab.h * .25f) &&
            std::abs(other.h - tab.h) <= (std::max)(3.f, tab.h * .2f) &&
            (other.x >= tab.x + tab.w - 1 || tab.x >= other.x + other.w - 1) &&
            std::abs(other.CenterX() - tab.CenterX()) <= (std::max)(tab.w, other.w) * 4.f;
    });
}

// One of the user's stash tabs is named like the Tablets subtab (any client language the plugin matches).
// The host reports one rect per tab (the tab list's entry when it is on screen, else the tab bar's button),
// so that tab's other button can be drawn without being reported: a lone "Tablets" control is then no
// proof of the subtab (FindShownTabletsSubtab).
inline bool StashTabNamedLikeTabletsSubtab(const PluginSDK::StashTabList& tabs) {
    return std::any_of(tabs.Tabs.begin(), tabs.Tabs.end(),
                       [](const PluginSDK::StashTab& tab) { return GameText::IsTabletsSubtabText(tab.Name); });
}

// How DiscoverTabletStash picks the shown pane's Tablets subtab. The host tells the shown tab (its 1 or
// 0): no StrictSubtabPick, the pick is the original one (LastTabletsLabelButton). The host cannot tell
// (-1): FindShownTabletsSubtab with the host's on-screen tab rects and whether a tab is named like the
// subtab (StashTabNamedLikeTabletsSubtab).
struct StrictSubtabPick {
    std::vector<UiRect> stashTabButtons;
    bool tabNamedLikeSubtab = false;
};

// The original pick: the parent of the LAST label whose text IS the game's localized Tablets subtab text,
// wider than 70 and taller than 22 px (at 1080 px, `scale`) and centred above `aboveY` (index into
// `nodes`). `within`: only labels below that node count (DiscoverTabletStash asks inside its page area
// first). A button on one of `stashTabButtons` (the host's on-screen tab rects) never counts.
inline std::optional<size_t> LastTabletsLabelButton(const std::vector<BenchNode>& nodes, float aboveY,
                                                    float scale = 1.f, std::optional<size_t> within = std::nullopt,
                                                    const std::vector<UiRect>& stashTabButtons = {}) {
    const float s = UsableScale(scale);
    std::optional<size_t> found;
    for (size_t i = 0; i < nodes.size(); ++i) {
        const int parent = nodes[i].parent;
        if (parent < 0 || static_cast<size_t>(parent) >= nodes.size() || !GameText::IsTabletsSubtabText(nodes[i].text))
            continue;
        if (within && !Descendant(nodes, i, *within)) continue;
        const auto& button = nodes[static_cast<size_t>(parent)];
        if (OnStashTabButton(button, stashTabButtons)) continue;
        if (button.w > 70 * s && button.h > 22 * s && button.CenterY() < aboveY) found = static_cast<size_t>(parent);
    }
    return found;
}

// The strict pick (the host unable to tell the shown tab): the Tablets subtab button of a shown Tablets
// pane, the parent of a label whose text IS the game's localized Tablets subtab text (any client
// language), wider than 70 and taller than 22 px, centred above `aboveY` (two cells above the grid), and
// never on a stash tab button or tab list entry the host reports (`stashTabButtons`). One button per place
// (the last one walked). One place is the subtab, unless `requireSubtabRow` (a user's tab is named like
// it: StashTabNamedLikeTabletsSubtab), when it must lie in the subtab row too. Of several places, the ones
// in the subtab row (a Fragments subtab beside it, BesideSubtab) count, and the lowest of those wins (the
// stash's own tab buttons lie above that row); several without a Fragments subtab beside any, or two
// lowest at one height, are ambiguous: none. Index into `nodes`.
inline std::optional<size_t> FindShownTabletsSubtab(const std::vector<BenchNode>& nodes,
                                                    const std::vector<UiRect>& stashTabButtons, float aboveY,
                                                    bool requireSubtabRow = false, float scale = 1.f,
                                                    std::optional<size_t> within = std::nullopt) {
    const float s = UsableScale(scale);
    std::vector<size_t> places;
    for (size_t i = 0; i < nodes.size(); ++i) {
        const int parent = nodes[i].parent;
        if (parent < 0 || static_cast<size_t>(parent) >= nodes.size() || !GameText::IsTabletsSubtabText(nodes[i].text))
            continue;
        if (within && !Descendant(nodes, i, *within)) continue;
        const auto& button = nodes[static_cast<size_t>(parent)];
        if (!(button.w > 70 * s && button.h > 22 * s && button.CenterY() < aboveY)) continue;
        if (OnStashTabButton(button, stashTabButtons)) continue;
        const auto same = std::find_if(places.begin(), places.end(),
                                       [&](size_t place) { return SameControl(nodes[place], button); });
        if (same == places.end()) places.push_back(static_cast<size_t>(parent));
        else *same = static_cast<size_t>(parent);
    }
    if (places.empty()) return std::nullopt;
    if (places.size() == 1 && !requireSubtabRow) return places.front();
    const auto fragments = LabelledSubtabButtons(nodes, stashTabButtons, &GameText::IsFragmentsSubtabText, scale);
    std::optional<size_t> lowest;
    bool tie = false;
    for (const size_t place : places) {
        if (!BesideSubtab(nodes, place, fragments)) continue;
        if (!lowest || nodes[place].CenterY() > nodes[*lowest].CenterY() + 1.f) { lowest = place; tie = false; }
        else if (std::abs(nodes[place].CenterY() - nodes[*lowest].CenterY()) <= 1.f) tie = true;
    }
    if (!lowest || tie) return std::nullopt;
    return lowest;
}

// The element that holds a walked button (its parent's address): a subtab button's subtab row. 0: none.
inline uintptr_t ParentAddress(const std::vector<BenchNode>& nodes, const BenchNode& node) {
    return node.parent >= 0 && static_cast<size_t>(node.parent) < nodes.size()
        ? nodes[static_cast<size_t>(node.parent)].address : 0;
}

// Discover controls from the live UI tree and geometry. We don't depend on
// the hideout position, and the pixel floors follow the window height (`scale`: UiScaleForHeight).
// The ninth icon (Unique Tablets) is deliberately excluded because it is not one of the eight tablet
// categories the cycle reforges. `strict`: the host cannot tell the shown tab (StrictSubtabPick); none:
// the original subtab pick.
inline std::optional<TabletStashTargets> DiscoverTabletStash(
    const std::vector<BenchNode>& nodes, const std::optional<StrictSubtabPick>& strict = std::nullopt,
    float scale = 1.f, const std::vector<UiRect>& stashTabButtons = {}) {
    std::optional<TabletStashTargets> found;
    for (size_t panelIndex = 0; panelIndex < nodes.size(); ++panelIndex) {
        const auto& panel = nodes[panelIndex];
        if (!TabletPagesPanelShape(panel, scale)) continue;

        std::vector<size_t> grids;
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (!TabletGridCandidateShape(nodes[i], scale)) continue;
            if (!Descendant(nodes, i, panelIndex)) continue;
            grids.push_back(i);
        }
        if (grids.empty()) continue;

        // Prefer the innermost 12x8 rectangle. Several nested UI controls can
        // share its bounds, so the actual tablet cells below disambiguate it.
        std::optional<size_t> gridIndex;
        size_t bestCellCount = 0;
        float bestArea = (std::numeric_limits<float>::max)();
        for (const size_t candidate : grids) {
            const auto& grid = nodes[candidate];
            const float cellW = grid.w / 12.f, cellH = grid.h / 8.f;
            if (!TabletGridCellsSquare(grid)) continue;
            size_t count = 0;
            for (size_t i = 0; i < nodes.size(); ++i) {
                if (!Descendant(nodes, i, candidate) || i == candidate) continue;
                const auto& cell = nodes[i];
                if (std::abs(cell.w - cellW) <= cellW * .08f &&
                    std::abs(cell.h - cellH) <= cellH * .08f &&
                    cell.x >= grid.x - 1 && cell.y >= grid.y - 1 &&
                    cell.x + cell.w <= grid.x + grid.w + 1 &&
                    cell.y + cell.h <= grid.y + grid.h + 1) ++count;
            }
            const float area = grid.w * grid.h;
            if (!gridIndex || count > bestCellCount || (count == bestCellCount && area < bestArea)) {
                bestCellCount = count; bestArea = area; gridIndex = candidate;
            }
        }
        if (!gridIndex) continue;

        const auto& grid = nodes[*gridIndex];
        const float cell = grid.w / 12.f;
        TabletStashTargets current;
        current.panel = panel;
        current.grid = grid;
        current.cellSize = cell;

        // The category buttons (CategorySquares) and the page buttons below are taken only inside this page
        // area: taken from the whole walk, the expanded stash tab list beside the stash counted as a seventh
        // page button (a tab named "1" to "6" put its list's container, centred one cell above the grid,
        // among the pages), and the pane was never found ("Waiting for the Tablets subtab" until the step
        // stopped; live 1.0 read, 2026-12-16).
        current.categories = CategorySquares(nodes, panelIndex, grid, cell);
        if (current.categories.size() != kTabletCategorySquares) continue;
        current.categories.resize(StashCategoryOrder.size());   // Unique Tablets, the last, is not reforged

        // Page numbers are children of the clickable page buttons, inside this page area (above). Deduplicate
        // the selected-page overlay by screen position, not transient address.
        for (size_t i = 0; i < nodes.size(); ++i) {
            const auto& label = nodes[i];
            if (label.parent < 0 || label.text.size() != 1 || label.text[0] < '1' || label.text[0] > '6' ||
                !Descendant(nodes, i, panelIndex))
                continue;
            int ancestor = label.parent;
            const BenchNode* buttonPtr = nullptr;
            for (int depth = 0; ancestor >= 0 && depth < 4; ++depth) {
                const auto& candidate = nodes[static_cast<size_t>(ancestor)];
                if (candidate.w >= cell * .8f && candidate.CenterY() < grid.y &&
                    candidate.CenterY() > grid.y - cell) { buttonPtr = &candidate; break; }
                ancestor = candidate.parent;
            }
            if (!buttonPtr) continue;
            const auto& button = *buttonPtr;
            if (std::none_of(current.pages.begin(), current.pages.end(),
                [&](const auto& old) { return SameControl(old, button, cell * .2f); })) current.pages.push_back(button);
        }
        std::sort(current.pages.begin(), current.pages.end(),
            [](const auto& a, const auto& b) { return a.CenterX() < b.CenterX(); });
        if (current.pages.size() != 6) continue;

        // Only a tablet with a numeric use-count label is occupied. The game
        // creates square UI controls for empty cells too, so counting every
        // square made the UI appear to contain 96 items even when one slot was
        // empty. The label is a child of the actual tablet cell in POEFixer's UI.
        std::set<std::pair<int, int>> slots;
        for (size_t i = 0; i < nodes.size(); ++i) {
            const auto& label = nodes[i];
            if (label.name != "tablet_use_label" || label.parent < 0 || !IsNumericText(label.text))
                continue;
            const auto& tile = nodes[static_cast<size_t>(label.parent)];
            if (std::abs(tile.w - cell) > cell * .08f || std::abs(tile.h - cell) > cell * .08f)
                continue;
            const int x = static_cast<int>(std::lround((tile.CenterX() - grid.x) / cell - .5f));
            const int y = static_cast<int>(std::lround((tile.CenterY() - grid.y) / cell - .5f));
            if (x < 0 || x >= 12 || y < 0 || y >= 8) continue;
            if (!slots.emplace(x, y).second) continue;
            current.occupiedSlots.push_back({x, y, tile});
        }

        // The Tablet subtab is a fixed sibling control above the category row. Its label is
        // the game's localized "Tablets" subtab name (any client language, exact match); while the
        // host cannot tell the shown tab, a stash tab button or tab list entry named so is never taken
        // for it (FindShownTabletsSubtab). A stash tab other than the Fragment tab has no such subtab,
        // so no candidate is kept and no stash click can follow (TabletReforgeController::Ready).
        // On 1.0 the subtab row lies inside this page area (live read 2026-12-16): a label there is taken
        // first, so a user's stash tab named like the subtab in the expanded tab list (walked after the
        // pane) is not the pick; only a page area without one (its label unread on this walk) falls back to
        // the whole walk, where a button on a tab rect the host reports (`stashTabButtons`) never counts.
        const float aboveY = grid.y - cell * 2;
        const auto pickSubtab = [&](std::optional<size_t> within) {
            return strict
                ? FindShownTabletsSubtab(nodes, strict->stashTabButtons, aboveY, strict->tabNamedLikeSubtab, scale, within)
                : LastTabletsLabelButton(nodes, aboveY, scale, within, stashTabButtons);
        };
        auto tabletTab = pickSubtab(panelIndex);
        if (!tabletTab) tabletTab = pickSubtab(std::nullopt);
        if (!tabletTab || nodes[*tabletTab].address == 0) continue;
        current.tabletTab = nodes[*tabletTab];
        current.subtabRow = ParentAddress(nodes, current.tabletTab);
        current.pageArea = panel.address;
        for (int up = nodes[*gridIndex].parent, steps = 0; up >= 0 && static_cast<size_t>(up) != panelIndex &&
             steps < static_cast<int>(nodes.size()); up = nodes[static_cast<size_t>(up)].parent, ++steps)
            if (nodes[static_cast<size_t>(up)].name == "pages_container") { current.pageArea = nodes[static_cast<size_t>(up)].address; break; }
        if (nodes[*gridIndex].name == "pages_container") current.pageArea = nodes[*gridIndex].address;

        // Same tab may contain nested pages_container controls. Keep the
        // candidate with the most concrete occupied tiles; ambiguity is an
        // error because clicking the wrong grid can move unrelated items.
        if (!found || current.occupiedSlots.size() > found->occupiedSlots.size()) found = std::move(current);
        else if (current.occupiedSlots.size() == found->occupiedSlots.size() &&
            !SameControl(current.grid, found->grid)) return std::nullopt;
    }
    return found;
}

// The Fragment stash tab's Tablets subtab button while another subtab of that tab (Fragments, Trials) is
// shown. DiscoverTabletStash finds nothing then (the Tablets pane, its grid and its buttons are hidden,
// and a walk reads visible nodes only), and nothing else would ever select the subtab. The button is
// found from the subtab row alone, every client language: a button (the parent of a label whose text IS
// the game's Tablets subtab text) beside, in the same row and of the same height, a button labelled
// exactly with the game's Fragments subtab text, and neither lying on a stash tab button the host
// reports (`stashTabButtons`: a user may name stash tabs "Tablets" and "Fragments"). One such Tablets
// button, else none (two at different places are ambiguous: no click). The cycle compares the button's
// subtab row (ParentAddress) with the confirmed pane's (TabletTabSelection::AcceptsSubtabRow): the
// selected and the other subtab buttons may be different elements of that row.
inline std::optional<BenchNode> FindTabletsSubtabButton(const std::vector<BenchNode>& nodes,
                                                        const std::vector<UiRect>& stashTabButtons,
                                                        float scale = 1.f) {
    const auto tablets = LabelledSubtabButtons(nodes, stashTabButtons, &GameText::IsTabletsSubtabText, scale);
    const auto fragments = LabelledSubtabButtons(nodes, stashTabButtons, &GameText::IsFragmentsSubtabText, scale);
    std::optional<BenchNode> found;
    for (const size_t t : tablets) {
        const auto& tab = nodes[t];
        if (!BesideSubtab(nodes, t, fragments)) continue;
        if (found && !SameControl(*found, tab)) return std::nullopt;
        if (!found) found = tab;
    }
    return found;
}

// The walk shows the Tablets pane: a page area (TabletPagesPanelShape) with a 12x8 grid below it, the
// two shapes DiscoverTabletStash starts from, more category squares above that grid than the Trials
// subtab has (CategorySquares; nine on 1.0, fewer while the row is drawing), and the Fragment tab's
// Tablets subtab: its label inside that page area
// (where 1.0 draws the subtab row) or, elsewhere, beside the Fragments subtab on no stash tab button the
// host reports (FindTabletsSubtabButton). Such a walk can fail to give targets for other reasons (a page
// button not drawn yet, a republish): the Tablets subtab is then the one shown, and clicking it would only
// restart the navigation (TabletsSubtabButtonToSelect). Live 1.0 reads (2026-12-16): the Trials subtab
// shows a 12x8 grid in the same page area but only two category squares, and a Map stash tab sixteen
// squares (tiers I to XVI) over its own 12x8 grid but no subtab row. Before 1.1.5 both read as the Tablets
// pane: with Trials shown its Tablets subtab was never clicked, and another tab never read as "no pane".
inline bool TabletsPaneShown(const std::vector<BenchNode>& nodes, float scale = 1.f,
                             const std::vector<UiRect>& stashTabButtons = {}) {
    std::optional<bool> subtabRow;   // FindTabletsSubtabButton, computed once when needed
    for (size_t panel = 0; panel < nodes.size(); ++panel) {
        if (!TabletPagesPanelShape(nodes[panel], scale)) continue;
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (i == panel || !TabletGridCandidateShape(nodes[i], scale) || !TabletGridCellsSquare(nodes[i]) ||
                !Descendant(nodes, i, panel))
                continue;
            const float cell = nodes[i].w / 12.f;
            if (CategorySquares(nodes, panel, nodes[i], cell).size() <= kTrialsCategorySquares) continue;
            if (LastTabletsLabelButton(nodes, nodes[i].y - cell * 2, scale, panel)) return true;
            if (!subtabRow) subtabRow = FindTabletsSubtabButton(nodes, stashTabButtons, scale).has_value();
            if (*subtabRow) return true;
        }
    }
    return false;
}

// The Tablets subtab button the cycle may click after a walk that found no Tablet stash targets: only
// while the walk shows the Tablets pane hidden (TabletsPaneShown false: another subtab of the Fragment
// tab is shown). With the pane shown the subtab row is on screen too, but the subtab is already the
// selected one: the walk failed for another reason, and the step waits (its clock bounds it) instead of
// clicking it again.
inline std::optional<BenchNode> TabletsSubtabButtonToSelect(const std::vector<BenchNode>& nodes,
                                                            const std::vector<UiRect>& stashTabButtons,
                                                            float scale = 1.f) {
    if (TabletsPaneShown(nodes, scale, stashTabButtons)) return std::nullopt;
    return FindTabletsSubtabButton(nodes, stashTabButtons, scale);
}

} // namespace TabletReforge

