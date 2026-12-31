#pragma once
// The Reforging Bench's controls in the live UI tree (Ui.* snapshot read by
// TabletReforgeController::ReadUi into a flat node list, parents by index). Pure functions over that
// list: tests/SelectionTests.cpp and tests/GameTextTests.cpp drive them with synthetic and recorded
// layouts.
#include "GameText.h"
#include "TabletTypes.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace TabletReforge {
using TabletHelper::ContainsCI;
using TabletHelper::ToLowerCopy;

// One visible UI element: its address, the index of its parent in the same list (-1 for the root),
// its locale-independent control name, its LOCALIZED string id and its screen rectangle (client px).
struct BenchNode {
    uintptr_t address = 0;
    int parent = -1;
    std::string name, text;
    float x = 0, y = 0, w = 0, h = 0;
    float CenterX() const { return x + w / 2; }
    float CenterY() const { return y + h / 2; }
};

struct BenchTargets {
    BenchNode panel, button, output;
    // The button itself: `button` is its label, the node that carries the text. 0: not told apart.
    uintptr_t buttonElement = 0;
};

// The game's UI scale for the pixel bounds of the bench and stash discovery: the game window's client
// height over 1080, the height the bounds were measured at (the game's UI grows and shrinks with the
// window height; live 1.0 stash reads at 1080 and 600 px). Unscaled bounds miss the Tablets pane in a
// small window (a page area of 354 px against a floor of 400) and the bench in a high one (a slot of
// 244x454 px at 2160 against a cap of 240x320). Not a finite positive height: 1.
inline float UiScaleForHeight(float clientHeight) {
    return std::isfinite(clientHeight) && clientHeight > 0.f ? clientHeight / 1080.f : 1.f;
}
inline float UsableScale(float scale) { return std::isfinite(scale) && scale > 0.f ? scale : 1.f; }

// Two controls at the same place (centres within 12 px at 1080, `scale`): the same control republished.
inline bool SameUiPoint(const BenchNode& a, const BenchNode& b, float scale) {
    return std::abs(a.CenterX() - b.CenterX()) <= 12 * scale && std::abs(a.CenterY() - b.CenterY()) <= 12 * scale;
}

// b lies inside a grown by `margin` on every side.
inline bool UiInsideExpanded(const BenchNode& a, const BenchNode& b, float margin) {
    return b.x >= a.x - margin && b.y >= a.y - margin &&
        b.x + b.w <= a.x + a.w + margin && b.y + b.h <= a.y + a.h + margin;
}

// Node `child` is `ancestor` or below it (bounded by the list size: a cycle cannot loop).
inline bool Descendant(const std::vector<BenchNode>& nodes, size_t child, size_t ancestor) {
    for (size_t step = 0; step < nodes.size() && child < nodes.size(); ++step) {
        if (child == ancestor) return true;
        if (nodes[child].parent < 0) return false;
        child = static_cast<size_t>(nodes[child].parent);
    }
    return false;
}

inline std::optional<size_t> LowestCommonAncestor(const std::vector<BenchNode>& nodes, size_t a, size_t b) {
    std::vector<size_t> chainOfA;
    for (size_t step = 0; step < nodes.size() && a < nodes.size(); ++step) {
        chainOfA.push_back(a);
        if (nodes[a].parent < 0) break;
        a = static_cast<size_t>(nodes[a].parent);
    }
    for (size_t step = 0; step < nodes.size() && b < nodes.size(); ++step) {
        if (std::find(chainOfA.begin(), chainOfA.end(), b) != chainOfA.end()) return b;
        if (nodes[b].parent < 0) break;
        b = static_cast<size_t>(nodes[b].parent);
    }
    return std::nullopt;
}

// The control `expected` (taken from an earlier walk) is still the live one the next click is meant
// for: the same element, visible with every ancestor up to `ancestor`, the same control name and text,
// within 2 px of the same rectangle. A control of a pane the game hid since (the Tablets subtab's
// category and page buttons and grid while the Fragments subtab is shown) is not live. `ui` reads the
// live interface: Read(address) -> {valid, parent}, Visible(address), ControlName(address),
// Text(address) (the localized string id) and Rect(address, x, y, w, h).
template <class Ui>
bool LiveUiNode(const Ui& ui, const BenchNode& expected, uintptr_t ancestor) {
    if (!expected.address) return false;
    if (!ui.Read(expected.address).first || !ui.Visible(expected.address)) return false;
    if (!expected.name.empty() && ui.ControlName(expected.address) != expected.name) return false;
    if (!expected.text.empty() && ui.Text(expected.address) != expected.text) return false;
    float x = 0, y = 0, w = 0, h = 0;
    if (!ui.Rect(expected.address, x, y, w, h) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w) ||
        !std::isfinite(h) || std::abs(x - expected.x) > 2 || std::abs(y - expected.y) > 2 ||
        std::abs(w - expected.w) > 2 || std::abs(h - expected.h) > 2) return false;
    uintptr_t current = expected.address;
    for (int depth = 0; current && depth < 32; ++depth) {
        if (!ui.Visible(current)) return false;
        if (current == ancestor) return true;
        const auto node = ui.Read(current);
        if (!node.first) return false;
        current = node.second;
    }
    return false;
}

// The ancestor of `index` right below the list's root (the root is the node without a parent), the
// node itself when it is that child; nullopt for the root itself or a broken chain. The item tooltip
// lives in one such top-level subtree: once found there, later reads walk only it.
inline std::optional<size_t> TopLevelAncestor(const std::vector<BenchNode>& nodes, size_t index) {
    for (size_t step = 0; step < nodes.size() && index < nodes.size(); ++step) {
        const int parent = nodes[index].parent;
        if (parent < 0) return std::nullopt;   // the root
        if (static_cast<size_t>(parent) >= nodes.size()) return std::nullopt;
        if (nodes[static_cast<size_t>(parent)].parent < 0) return index;
        index = static_cast<size_t>(parent);
    }
    return std::nullopt;
}

// The bench's output slot found by its shape: the slot above the middle one of three equally sized,
// evenly spaced input slots in one row, the Reforge button below that middle slot. Two different
// candidates are ambiguous: no target. The pixel bounds are those at 1080, `scale` theirs here.
inline std::optional<BenchNode> StructuralBenchOutput(const std::vector<BenchNode>& raw, const BenchNode& button,
                                                      float scale) {
    // Slot-shaped nodes above the button, one per place (the largest of a republished stack).
    std::vector<BenchNode> slots;
    for (const auto& node : raw) {
        if (node.w < 28 * scale || node.w > 240 * scale || node.h < 28 * scale || node.h > 320 * scale ||
            node.w / node.h < .4f || node.w / node.h > 1.2f || node.y + node.h >= button.CenterY())
            continue;
        const auto same = std::find_if(slots.begin(), slots.end(),
            [&](const auto& other) { return SameUiPoint(other, node, scale); });
        if (same == slots.end()) slots.push_back(node);
        else if (node.w * node.h > same->w * same->h) *same = node;
    }
    const auto similar = [](const BenchNode& a, const BenchNode& b) {
        return std::abs(a.w - b.w) <= a.w * .2f && std::abs(a.h - b.h) <= a.h * .2f;
    };
    std::optional<BenchNode> found;
    for (const auto& left : slots) {
        for (const auto& middle : slots) {
            for (const auto& right : slots) {
                if (!(left.CenterX() < middle.CenterX() && middle.CenterX() < right.CenterX()) ||
                    !similar(left, middle) || !similar(middle, right) ||
                    std::abs(left.CenterY() - middle.CenterY()) > 10 * scale ||
                    std::abs(right.CenterY() - middle.CenterY()) > 10 * scale)
                    continue;
                const float gapLeft = middle.CenterX() - left.CenterX();
                const float gapRight = right.CenterX() - middle.CenterX();
                if (gapLeft < middle.w * .9f || gapLeft > middle.w * 1.8f ||
                    std::abs(gapLeft - gapRight) > middle.w * .15f)
                    continue;
                for (const auto& output : slots) {
                    if (!similar(output, middle) || output.y + output.h >= middle.y ||
                        std::abs(output.CenterX() - middle.CenterX()) > middle.w * .3f ||
                        std::abs(button.CenterX() - middle.CenterX()) > middle.w * .4f)
                        continue;
                    if (found && !SameUiPoint(*found, output, scale)) return std::nullopt;
                    found = output;
                }
            }
        }
    }
    return found;
}

// The element of the Reforge button, whose label is node `label`: the label's parent when it frames the label
// and is a button in size (client 1.0: a label of 104x32 in a button of 250x58). A bench's panel is larger.
inline uintptr_t BenchButtonElement(const std::vector<BenchNode>& nodes, size_t label, float scale) {
    if (label >= nodes.size() || nodes[label].parent < 0) return 0;
    const size_t parent = static_cast<size_t>(nodes[label].parent);
    if (parent >= nodes.size()) return 0;
    const auto& frame = nodes[parent];
    if (frame.w > 500 * scale || frame.h > 150 * scale || !UiInsideExpanded(frame, nodes[label], 4 * scale)) return 0;
    return frame.address;
}

// The open Reforging Bench: its panel, the Reforge button and the output slot. The button and the
// bench title are matched by the game's own text in every client language (GameText.h), the button
// exactly, never as a substring of the title. The panel is a common ancestor of the button and a
// title, or an ancestor of the button named like a reforge panel/bench/window or titled like the
// bench. The output is the one descendant named like a result/output, else the structural slot.
// Two benches at different places are ambiguous: no target, no click. The pixel bounds follow the
// window's height.
inline std::optional<BenchTargets> DiscoverBench(const std::vector<BenchNode>& nodes, float width, float height) {
    const float s = UiScaleForHeight(height);
    std::optional<BenchTargets> found;
    for (size_t buttonIndex = 0; buttonIndex < nodes.size(); ++buttonIndex) {
        if (!GameText::IsReforgeButtonText(nodes[buttonIndex].text)) continue;

        std::vector<size_t> panels;
        for (size_t titleIndex = 0; titleIndex < nodes.size(); ++titleIndex) {
            if (!GameText::IsBenchTitleText(nodes[titleIndex].text)) continue;
            const auto ancestor = LowestCommonAncestor(nodes, titleIndex, buttonIndex);
            if (ancestor && std::find(panels.begin(), panels.end(), *ancestor) == panels.end())
                panels.push_back(*ancestor);
        }
        for (size_t index = buttonIndex, steps = 0; index < nodes.size() && steps++ < nodes.size();) {
            const auto id = ToLowerCopy(nodes[index].name + " " + nodes[index].text);
            const bool namedLikePanel = ContainsCI(id, "reforg") &&
                (ContainsCI(id, "panel") || ContainsCI(id, "bench") || ContainsCI(id, "window"));
            if ((namedLikePanel || GameText::IsBenchTitleText(nodes[index].text)) &&
                std::find(panels.begin(), panels.end(), index) == panels.end())
                panels.push_back(index);
            if (nodes[index].parent < 0) break;
            index = static_cast<size_t>(nodes[index].parent);
        }

        for (const size_t panelIndex : panels) {
            const auto& panel = nodes[panelIndex];
            const auto& button = nodes[buttonIndex];
            if (panel.w < 200 * s || panel.h < 200 * s || panel.x < 0 || panel.y < 0 ||
                panel.x + panel.w > width + 1 || panel.y + panel.h > height + 1 ||
                panel.w * panel.h >= width * height * .8f || !UiInsideExpanded(panel, button, 64 * s) ||
                button.w < 35 * s || button.w > 500 * s || button.h < 10 * s || button.h > 150 * s)
                continue;

            std::vector<BenchNode> descendants, namedOutputs;
            for (size_t i = 0; i < nodes.size(); ++i) {
                if (i == panelIndex || !Descendant(nodes, i, panelIndex) ||
                    !UiInsideExpanded(panel, nodes[i], 64 * s) || nodes[i].w < 10 * s || nodes[i].h < 10 * s)
                    continue;
                descendants.push_back(nodes[i]);
                const auto name = ToLowerCopy(nodes[i].name);
                if ((ContainsCI(name, "result") || ContainsCI(name, "output")) &&
                    nodes[i].w <= 200 * s && nodes[i].h <= 200 * s)
                    namedOutputs.push_back(nodes[i]);
            }
            std::optional<BenchNode> output;
            if (namedOutputs.empty()) output = StructuralBenchOutput(descendants, button, s);
            else if (namedOutputs.size() == 1) output = namedOutputs.front();
            if (!output || SameUiPoint(button, *output, s)) continue;

            const BenchTargets candidate{panel, button, *output, BenchButtonElement(nodes, buttonIndex, s)};
            if (found && (!SameUiPoint(found->button, candidate.button, s) ||
                          !SameUiPoint(found->output, candidate.output, s)))
                return std::nullopt;
            found = candidate;
        }
    }
    return found;
}

// The walk shows the bench's window, whether or not DiscoverBench knows its controls: its Reforge button's
// text, or its title outside the bench's name label in the world (an element named after the bench, on
// screen with the window closed too).
inline bool BenchWindowShown(const std::vector<BenchNode>& nodes) {
    const auto inWorldLabel = [&](size_t index) {
        for (size_t step = 0; step < nodes.size() && index < nodes.size(); ++step) {
            if (TabletHelper::NormalizeIdentifier(nodes[index].name).find("reforgingbench") != std::string::npos) return true;
            if (nodes[index].parent < 0) return false;
            index = static_cast<size_t>(nodes[index].parent);
        }
        return false;
    };
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].text.empty()) continue;
        if (GameText::IsReforgeButtonText(nodes[i].text)) return true;
        if (GameText::IsBenchTitleText(nodes[i].text) && !inWorldLabel(i)) return true;
    }
    return false;
}
} // namespace TabletReforge
