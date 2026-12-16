#pragma once

// Game text in every PoE2 client language. The UI tree's display text (Ui.GetStringId /
// Ui.GetText), the user's stash tab names, item base names and the Ctrl+C item text are
// LOCALIZED; only control names and metadata paths are locale-independent. These matchers
// compare against the strings the game itself shows in all ten client languages
// (GameText.generated.h, written by tools/tablet_reforge_game_text/gen.py), never a guessed
// translation, and normalize both sides the same Unicode-aware way: lowercase (invariant),
// letters and digits only. On pure ASCII input Normalize equals TabletTypes.h's
// NormalizeIdentifier, so English matching is unchanged.

#include "GameText.generated.h"

#include <Windows.h>

#include <algorithm>
#include <cctype>
#include <climits>
#include <string>
#include <string_view>
#include <vector>

namespace TabletReforge::GameText {

inline bool IsAscii(std::string_view text) {
    return std::all_of(text.begin(), text.end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; });
}

// UTF-8 -> UTF-16; an invalid sequence becomes U+FFFD (never dropped silently into a match).
inline std::wstring Utf8ToWide(std::string_view text) {
    if (text.empty() || text.size() > static_cast<size_t>(INT_MAX)) return {};
    const int length = static_cast<int>(text.size());
    const int needed = ::MultiByteToWideChar(CP_UTF8, 0, text.data(), length, nullptr, 0);
    if (needed <= 0) return {};
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    if (::MultiByteToWideChar(CP_UTF8, 0, text.data(), length, wide.data(), needed) != needed) return {};
    return wide;
}

inline std::string WideToUtf8(std::wstring_view text) {
    if (text.empty() || text.size() > static_cast<size_t>(INT_MAX)) return {};
    const int length = static_cast<int>(text.size());
    const int needed = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), length, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string utf8(static_cast<size_t>(needed), '\0');
    if (::WideCharToMultiByte(CP_UTF8, 0, text.data(), length, utf8.data(), needed, nullptr, nullptr) != needed)
        return {};
    return utf8;
}

// Every character lowercased with the invariant culture (Cyrillic, Latin with accents, ...);
// nothing removed. The input unchanged if Windows refuses the mapping.
inline std::wstring LowerWide(std::wstring_view text) {
    if (text.empty() || text.size() > static_cast<size_t>(INT_MAX)) return std::wstring(text);
    const int length = static_cast<int>(text.size());
    const int needed = ::LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, text.data(), length,
        nullptr, 0, nullptr, nullptr, 0);
    if (needed <= 0) return std::wstring(text);
    std::wstring lower(static_cast<size_t>(needed), L'\0');
    const int written = ::LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, text.data(), length,
        lower.data(), needed, nullptr, nullptr, 0);
    if (written <= 0) return std::wstring(text);
    lower.resize(static_cast<size_t>(written));
    return lower;
}

// Lowercase only (case-insensitive equality of user text such as a stash tab name), UTF-8.
inline std::string FoldCase(std::string_view text) {
    if (IsAscii(text)) {
        std::string out(text);
        for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return out;
    }
    return WideToUtf8(LowerWide(Utf8ToWide(text)));
}

// Lowercase letters and digits only, UTF-8: "Reforging Bench" -> "reforgingbench",
// "재련 작업대" -> "재련작업대", "[Освящено]" -> "освящено". Letters are what Windows types
// C1_ALPHA (katakana, hangul, Thai vowel and tone marks included: IsCharAlphaNumericW refuses
// katakana), digits C1_DIGIT; a surrogate pair (a supplementary character) is kept whole.
inline std::string Normalize(std::string_view text) {
    if (text.empty()) return {};
    if (IsAscii(text)) {   // NormalizeIdentifier's exact result, without a Windows call
        std::string out;
        out.reserve(text.size());
        for (unsigned char c : text)
            if (std::isalnum(c)) out.push_back(static_cast<char>(std::tolower(c)));
        return out;
    }
    const std::wstring lower = LowerWide(Utf8ToWide(text));
    if (lower.empty()) return {};
    std::vector<WORD> types(lower.size(), 0);
    if (!::GetStringTypeW(CT_CTYPE1, lower.data(), static_cast<int>(lower.size()), types.data())) return {};
    std::wstring kept;
    kept.reserve(lower.size());
    for (size_t i = 0; i < lower.size(); ++i) {
        const wchar_t c = lower[i];
        if ((c >= 0xD800 && c <= 0xDFFF) || (types[i] & (C1_ALPHA | C1_DIGIT)) != 0) kept.push_back(c);
    }
    return WideToUtf8(kept);
}

// The game's strings of every language, normalized once (empty results dropped: an empty
// needle would be found in every text).
struct NormalizedWords {
    std::vector<std::string> reforgeButtons;   // the bench's Reforge button
    std::vector<std::string> benchTitles;      // the bench window's title
    std::vector<std::string> tabletsSubtabs;   // the Fragment tab's Tablets subtab
    std::vector<std::string> tabletWords;      // the item class "Tablet" and the Tablets subtab word
    std::vector<std::string> fragmentsWords;   // the Fragment tab's Fragments subtab word
    std::vector<std::string> sanctifiedWords;  // the shown Sanctified marker, plus English "sanctified"
    // The Tablet stash's own labels: the Tablets subtab and the eight category subtabs. In ja, ko, th
    // and zh a category label is the tablet's base name itself; in en and de it contains it
    // ("Breach Tablets" / "Breach Tablet").
    std::vector<std::string> stashLabels;
    // The copied item text's rarity line of a Magic and of a Rare item, one per language: the
    // label and the value normalized and joined ("Rarity: Magic" -> "raritymagic").
    std::vector<std::string> magicRarityLines, rareRarityLines;
};

inline void AddNormalized(std::vector<std::string>& words, std::string_view text) {
    std::string normalized = Normalize(text);
    if (!normalized.empty() && std::find(words.begin(), words.end(), normalized) == words.end())
        words.push_back(std::move(normalized));
}

inline const NormalizedWords& Words() {
    static const NormalizedWords words = [] {
        NormalizedWords w;
        for (const auto& row : GameTextData::kLanguages) {
            AddNormalized(w.reforgeButtons, row.reforgeButton);
            AddNormalized(w.benchTitles, row.benchTitle);
            AddNormalized(w.benchTitles, row.benchTitleAlt);
            AddNormalized(w.tabletsSubtabs, row.tabletsSubtab);
            AddNormalized(w.tabletWords, row.tabletClass);
            AddNormalized(w.tabletWords, row.tabletsSubtab);
            AddNormalized(w.fragmentsWords, row.fragmentsSubtab);
            AddNormalized(w.sanctifiedWords, row.sanctified);
            AddNormalized(w.stashLabels, row.tabletsSubtab);
            for (const char* label : row.categorySubtabs) AddNormalized(w.stashLabels, label);
            const std::string rarityLabel = Normalize(row.rarityLabel);
            const std::string magic = Normalize(row.rarityMagic), rare = Normalize(row.rarityRare);
            if (!rarityLabel.empty() && !magic.empty()) w.magicRarityLines.push_back(rarityLabel + magic);
            if (!rarityLabel.empty() && !rare.empty()) w.rareRarityLines.push_back(rarityLabel + rare);
        }
        AddNormalized(w.sanctifiedWords, "sanctified");
        return w;
    }();
    return words;
}

inline bool EqualsAny(std::string_view normalized, const std::vector<std::string>& words) {
    return !normalized.empty() && std::find(words.begin(), words.end(), normalized) != words.end();
}

inline bool ContainsAny(std::string_view normalized, const std::vector<std::string>& words) {
    return std::any_of(words.begin(), words.end(), [&](const std::string& word) {
        return !word.empty() && normalized.find(word) != std::string_view::npos;
    });
}

// Exact (normalized) equality, never a substring: the Thai button "หลอม" is inside the title
// "โต๊ะหลอม", the Korean "재련" inside "재련 작업대", the Japanese "リフォージ" inside "リフォージベンチ".
inline bool IsReforgeButtonText(std::string_view text) { return EqualsAny(Normalize(text), Words().reforgeButtons); }
inline bool IsBenchTitleText(std::string_view text) { return EqualsAny(Normalize(text), Words().benchTitles); }
inline bool IsTabletsSubtabText(std::string_view text) { return EqualsAny(Normalize(text), Words().tabletsSubtabs); }
inline bool IsFragmentsSubtabText(std::string_view text) { return EqualsAny(Normalize(text), Words().fragmentsWords); }

// A user's stash tab name that mentions tablets in any client language.
inline bool TabNameLooksLikeTablets(std::string_view name) { return ContainsAny(Normalize(name), Words().tabletWords); }
inline bool TabNameLooksLikeFragments(std::string_view name) { return ContainsAny(Normalize(name), Words().fragmentsWords); }

// The Sanctified marker in any client language (tooltip node, Ctrl+C text, mod text). A false
// hit only leaves a tablet alone, so a contains test over the whole text is the safe side.
inline bool HasSanctifiedMarkerNormalized(std::string_view normalized) {
    return ContainsAny(normalized, Words().sanctifiedWords);
}
inline bool HasSanctifiedMarker(std::string_view text) { return HasSanctifiedMarkerNormalized(Normalize(text)); }

// A normalized text that IS one of the Tablet stash's labels (Tablets subtab, a category subtab) in
// any client language: exact equality, so a tooltip title such as "Breach Tablet" is not one.
inline bool IsStashLabelNormalized(std::string_view normalized) { return EqualsAny(normalized, Words().stashLabels); }

// A normalized text that names tablets in any language (diagnostic filters only).
inline bool MentionsTabletNormalized(std::string_view normalized) { return ContainsAny(normalized, Words().tabletWords); }

// The copied item text (Ctrl+C, the client's language) carries the rarity line of `rarity` (the game's
// enum: 1 Magic, 2 Rare): one of its lines, normalized, is a language's "<Rarity label><value>"
// exactly ("Rarity: Magic", "Seltenheit: Magisch", "稀有度: 魔法"). Whole-line equality, never a
// substring: "Selten" (Rare) is inside "Seltenheit" (Rarity), "稀有" inside "稀有度". A line that is the
// other rarity's line in some language never counts (tests/GameTextTests.cpp proves none is both).
inline bool CopiedTextHasRarityLine(std::string_view text, int rarity) {
    if (rarity != 1 && rarity != 2) return false;
    const auto& wanted = rarity == 1 ? Words().magicRarityLines : Words().rareRarityLines;
    const auto& other = rarity == 1 ? Words().rareRarityLines : Words().magicRarityLines;
    bool found = false;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        const std::string line = Normalize(text.substr(start, end - start));
        if (EqualsAny(line, other)) return false;
        if (EqualsAny(line, wanted)) found = true;
        start = end + 1;
    }
    return found;
}

inline std::string_view TrimSpaces(std::string_view text) {
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!text.empty() && space(text.front())) text.remove_prefix(1);
    while (!text.empty() && space(text.back())) text.remove_suffix(1);
    return text;
}

// The "Tablet stash tab" setting names a tab: anything but spaces.
inline bool TabNameConfigured(std::string_view configured) { return !TrimSpaces(configured).empty(); }

// The stash tab the cycle opens, as an index into `names` (the open stash's tab names in tab
// order), or -1.
//   - `configured` (the "tablet stash tab name" setting) set: the tab whose whole name is it,
//     case-insensitively (Unicode), edge spaces ignored; none: -1 (since 1.1.5 the cycle says so
//     instead of silently working in a tab the automatic choice picks).
//   - not set (automatic), the first tab that matches, skipping the positions in `skipped` (the tabs this
//     cycle found to show no Tablets subtab; by tab, not by name, so a tab named like a skipped one is
//     still tried):
//       1. a tab whose name mentions tablets in any client language (TabNameLooksLikeTablets);
//       2. a tab whose name contains any language's Fragments word.
// Picking the wrong tab can never move an item: every stash click needs the Tablets subtab,
// found by its localized text, under the active tab (TabletStashDiscovery.h DiscoverTabletStash,
// TabletReforgeController::Ready).
inline int SelectTabletStashTab(const std::vector<std::string>& names, std::string_view configured,
                                const std::vector<size_t>& skipped = {}) {
    if (TabNameConfigured(configured)) {
        const std::string wanted = FoldCase(TrimSpaces(configured));
        for (size_t i = 0; i < names.size(); ++i)
            if (FoldCase(TrimSpaces(names[i])) == wanted) return static_cast<int>(i);
        return -1;
    }
    const auto isSkipped = [&](size_t i) { return std::find(skipped.begin(), skipped.end(), i) != skipped.end(); };
    for (size_t i = 0; i < names.size(); ++i)
        if (TabNameLooksLikeTablets(names[i]) && !isSkipped(i)) return static_cast<int>(i);
    for (size_t i = 0; i < names.size(); ++i)
        if (TabNameLooksLikeFragments(names[i]) && !isSkipped(i)) return static_cast<int>(i);
    return -1;
}

} // namespace TabletReforge::GameText
