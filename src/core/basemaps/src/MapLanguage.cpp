#include "sa/basemaps/MapLanguage.h"

#include <algorithm>
#include <cctype>
#include <regex>

namespace sa::maplang {

namespace {

// Matches a whole name field.
const std::regex kNameField(R"(^name([:_][a-z]{2,3}(-[A-Za-z]{2,4})?)?$)");
// Finds a name token in a template.
const std::regex kNameToken(R"(\{name([:_][a-z]{2,3}(-[A-Za-z]{2,4})?)?\})");

std::string asciiLower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string trimAscii(std::string_view s) {
    // Trims ASCII whitespace.
    const auto isWs = [](unsigned char c) { return std::isspace(c) != 0; };
    std::size_t b = 0;
    std::size_t e = s.size();
    while (b < e && isWs(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && isWs(static_cast<unsigned char>(s[e - 1]))) --e;
    return std::string(s.substr(b, e - b));
}

// The primary subtag
std::string primarySubtag(std::string_view lowered) {
    const std::size_t cut = lowered.find_first_of("-_");
    return std::string(cut == std::string_view::npos ? lowered : lowered.substr(0, cut));
}

}  // namespace

const std::vector<Language>& languages() {
    // The offered languages.
    static const std::vector<Language> kLanguages = {
        {"local", "Local names", true},
        {"en", "English", true},
        {"de", "German", true},
        {"fr", "French", false},
        {"es", "Spanish", false},
        {"it", "Italian", false},
        {"pt", "Portuguese", false},
        {"nl", "Dutch", false},
        {"pl", "Polish", false},
        {"ru", "Russian", false},
        {"uk", "Ukrainian", false},
    };
    return kLanguages;
}

bool isSupportedLang(std::string_view code) {
    const auto& langs = languages();
    return std::any_of(langs.begin(), langs.end(),
                       [&](const Language& l) { return l.code == code; });
}

std::string autoLang(const std::vector<std::string>& preferred) {
    for (const std::string& tag : preferred) {
        if (tag.empty()) continue;
        const std::string base = primarySubtag(asciiLower(trimAscii(tag)));
        // Local means no translation.
        if (!base.empty() && base != "local" && isSupportedLang(base)) return base;
    }
    return std::string(kDefaultLang);
}

Expr localizedTextField(std::string_view lang) {
    if (lang.empty() || lang == kDefaultLang || !isSupportedLang(lang)) {
        return Expr::array({Expr::string("get"), Expr::string("name")});
    }
    const std::string colon = "name:" + std::string(lang);
    const std::string under = "name_" + std::string(lang);
    return Expr::array({
        Expr::string("coalesce"),
        Expr::array({Expr::string("get"), Expr::string(colon)}),
        Expr::array({Expr::string("get"), Expr::string(under)}),
        Expr::array({Expr::string("get"), Expr::string("name")}),
    });
}

bool referencesName(const Expr& expr) {
    if (expr.isString) {
        return std::regex_search(expr.str, kNameToken);
    }
    // A `["get", <string field>]` matches only if the field is a real name subtag.
    if (expr.items.size() >= 2 && expr.items[0].isString && expr.items[0].str == "get" &&
        expr.items[1].isString) {
        return std::regex_match(expr.items[1].str, kNameField);
    }
    // True if any element references a name.
    return std::any_of(expr.items.begin(), expr.items.end(),
                       [](const Expr& e) { return referencesName(e); });
}

}  // namespace sa::maplang
