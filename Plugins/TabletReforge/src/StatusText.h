#pragma once
// The cycle's status line (and every Stop reason) as a lang/en.json key with its {name} arguments, not as
// finished text: the screen translates it at every draw (a language switch re-translates the line shown), the
// debug files render it in English. SDK-free: tests/LanguageTests.cpp compiles it alone.
#include <initializer_list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace TabletReforgeText {

// A key named where it is not looked up yet (a constant, a table): marks the literal for
// tools/plugin_i18n/gen.py --gate like the SDK's I18n::Key.
constexpr const char* Key(const char* key) { return key; }

struct Line;

// One {name} argument: a plain text, or a whole line translated with the line that names it.
struct Arg {
    Arg(const char* argName, std::string argText) : name(argName), text(std::move(argText)) {}
    Arg(const char* argName, Line argLine);
    const char* name;
    std::string text;
    std::shared_ptr<const Line> line;   // set: the argument is this line, rendered
};

struct Line {
    const char* key = nullptr;   // a lang/en.json key; null: an empty line
    std::vector<Arg> args;
};

inline Arg::Arg(const char* argName, Line argLine)
    : name(argName), line(std::make_shared<const Line>(std::move(argLine))) {}

// Named like the SDK's I18n::TrF on purpose: tools/plugin_i18n/gen.py --gate then checks, as for every TrF
// call, that the key is in lang/en.json and that the argument names are exactly the text's {placeholders}.
inline Line TrF(const char* key) { return Line{key, {}}; }
inline Line TrF(const char* key, std::initializer_list<Arg> args) { return Line{key, std::vector<Arg>(args)}; }

// lookup(key): I18n::Tr on screen, EnglishText in the debug files. As I18n::TrF: an argument the text does
// not name is ignored, a placeholder without an argument stays "{name}".
template <class Lookup>
std::string Render(const Line& line, const Lookup& lookup, int depth = 0) {
    if (!line.key) return {};
    const char* text = lookup(line.key);
    std::string out;
    if (!text) return out;
    for (const char* p = text; *p;) {
        if (*p == '{') {
            const char* close = p + 1;
            while (*close && *close != '}' && *close != '{') ++close;
            if (*close == '}') {
                const std::string name(p + 1, static_cast<size_t>(close - p - 1));
                const Arg* found = nullptr;
                for (const auto& arg : line.args)
                    if (arg.name && name == arg.name) { found = &arg; break; }
                if (found) {
                    // A line nests only lines built before it; the depth cap guards a cycle anyway.
                    if (found->line) { if (depth < 8) out += Render(*found->line, lookup, depth + 1); }
                    else out += found->text;
                    p = close + 1;
                    continue;
                }
            }
        }
        out.push_back(*p++);
    }
    return out;
}

// The English text of a key, or the key itself when it has none. Defined once, in TabletReforge.cpp, where
// lang_en.generated.h is included.
const char* EnglishText(const char* key);

}  // namespace TabletReforgeText
