// Map label languages.

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace sa::maplang {

// The local name is the default.
inline constexpr std::string_view kDefaultLang = "local";

// One offered language.
struct Language {
    std::string_view code;
    std::string_view label;
    bool shortbread;
};

// The offered languages.
const std::vector<Language>& languages();

// Is `code` one of the offered languages?
bool isSupportedLang(std::string_view code);

// Pick the map label language from the device's locale preferences.
std::string autoLang(const std::vector<std::string>& preferred);

// Map style expressions.

// A MapLibre style expression.
struct Expr {
    bool isString = false;
    std::string str;           // valid when isString
    std::vector<Expr> items;   // valid when !isString

    static Expr string(std::string s) { return Expr{true, std::move(s), {}}; }
    static Expr array(std::vector<Expr> xs) { return Expr{false, {}, std::move(xs)}; }

    bool operator==(const Expr& o) const {
        return isString == o.isString && str == o.str && items == o.items;
    }
};

// The localized text-field for `lang`.
Expr localizedTextField(std::string_view lang);

// Does this expression reference a name field?
bool referencesName(const Expr& expr);

}  // namespace sa::maplang
