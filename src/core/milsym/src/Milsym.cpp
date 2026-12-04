#include "sa/milsym/Milsym.h"

#include "sa/js/Number.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>

namespace sa::milsym {
namespace {

constexpr std::string_view kMilicon = "__milicon";
constexpr std::string_view kMilsym = "__milsym";
constexpr std::string_view kModifier = "unitmodifier";

char upper(char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); }
char lower(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
bool digit(char c) { return c >= '0' && c <= '9'; }

std::vector<std::string_view> split(std::string_view text, char sep) {
    std::vector<std::string_view> out;
    std::size_t start = 0;
    for (;;) {
        const std::size_t at = text.find(sep, start);
        out.push_back(text.substr(start, at == std::string_view::npos ? std::string_view::npos : at - start));
        if (at == std::string_view::npos) {
            return out;
        }
        start = at + 1;
    }
}

struct AffiliationLetters {
    Affiliation affiliation;
    char cot;
    char letter;
    char digit;
};

constexpr std::array<AffiliationLetters, 9> kAffiliations{{
    {Affiliation::Pending, 'p', 'P', '0'},
    {Affiliation::Unknown, 'u', 'U', '1'},
    {Affiliation::AssumedFriend, 'a', 'A', '2'},
    {Affiliation::Friend, 'f', 'F', '3'},
    {Affiliation::Neutral, 'n', 'N', '4'},
    {Affiliation::Suspect, 's', 'S', '5'},
    {Affiliation::Hostile, 'h', 'H', '6'},
    {Affiliation::Joker, 'j', 'J', '5'},
    {Affiliation::Faker, 'k', 'K', '5'},
}};

struct OptionName {
    std::string_view code;
    const char* name;
};

constexpr std::array<OptionName, 26> kOptions{{
    {"C", "quantity"},
    {"F", "reinforcedReduced"},
    {"G", "staffComments"},
    {"H", "additionalInformation"},
    {"J", "evaluationRating"},
    {"K", "combatEffectiveness"},
    {"L", "signatureEquipment"},
    {"M", "higherFormation"},
    {"N", "hostile"},
    {"P", "iffSif"},
    {"Q", "direction"},
    {"T", "uniqueDesignation"},
    {"V", "type"},
    {"W", "dtg"},
    {"X", "altitudeDepth"},
    {"Y", "location"},
    {"Z", "speed"},
    {"AA", "specialHeadquarters"},
    {"AC", "country"},
    {"AD", "platformType"},
    {"AE", "equipmentTeardownTime"},
    {"AF", "commonIdentifier"},
    {"AG", "auxiliaryEquipmentIndicator"},
    {"AO", "engagementBar"},
    {"AQ", "guardedUnit"},
    {"AR", "specialDesignator"},
}};

const AffiliationLetters* byAffiliation(Affiliation a) {
    for (const auto& entry : kAffiliations) {
        if (entry.affiliation == a) return &entry;
    }
    return nullptr;
}

std::string pointText(const tak::Point& p) {
    return tak::formatFloat(p.lat) + "," + tak::formatFloat(p.lon) + "," + tak::formatFloat(p.hae);
}

std::optional<tak::Point> parsePoint(std::string_view text) {
    const auto parts = split(text, ',');
    if (parts.size() < 2) {
        return std::nullopt;
    }
    tak::Point p;
    p.lat = js::numberFromString(parts[0]);
    p.lon = js::numberFromString(parts[1]);
    p.hae = parts.size() > 2 ? js::numberFromString(parts[2]) : 0.0;
    if (!std::isfinite(p.lat) || !std::isfinite(p.lon) || std::abs(p.lat) > 90.0 || std::abs(p.lon) > 180.0) {
        return std::nullopt;
    }
    if (!std::isfinite(p.hae)) {
        p.hae = 0.0;
    }
    return p;
}

}

std::string Symbol::modifier(std::string_view code) const {
    for (const auto& m : modifiers) {
        if (m.code == code) return m.value;
    }
    return {};
}

void Symbol::setModifier(std::string_view code, std::string_view value) {
    for (auto it = modifiers.begin(); it != modifiers.end(); ++it) {
        if (it->code == code) {
            if (value.empty()) {
                modifiers.erase(it);
            } else {
                it->value = std::string(value);
            }
            return;
        }
    }
    if (!value.empty()) {
        modifiers.push_back({std::string(code), std::string(value)});
    }
}

std::optional<Standard> standardOf(std::string_view sidc) {
    if (sidc.size() >= 20 && std::all_of(sidc.begin(), sidc.end(), digit)) {
        return Standard::Number2525;
    }
    if (sidc.size() >= 10 && sidc.size() <= 15 && std::isalpha(static_cast<unsigned char>(sidc[0]))) {
        return Standard::Letter2525;
    }
    return std::nullopt;
}

bool plausible(std::string_view sidc) {
    const auto standard = standardOf(sidc);
    if (!standard) {
        return false;
    }
    if (*standard == Standard::Number2525) {
        return sidc.size() == 20 || sidc.size() == 30;
    }
    const char scheme = upper(sidc[0]);
    if (std::string_view("SGWIOE").find(scheme) == std::string_view::npos) {
        return false;
    }
    return std::all_of(sidc.begin(), sidc.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '*';
    });
}

std::optional<std::string> sidcFromCotType(std::string_view cotType) {
    const auto atoms = split(cotType, '-');
    if (atoms.size() < 3 || atoms[0] != "a" || atoms[1].size() != 1 || atoms[2].size() != 1) {
        return std::nullopt;
    }
    const Affiliation affiliation = affiliationFromCot(atoms[1][0]);
    const AffiliationLetters* letters = byAffiliation(affiliation);
    if (letters == nullptr) {
        return std::nullopt;
    }
    char dimension = upper(atoms[2][0]);
    if (std::string_view("PAGSUFX").find(dimension) == std::string_view::npos) {
        return std::nullopt;
    }
    if (dimension == 'X') {
        dimension = 'Z';
    }
    std::string function;
    for (std::size_t i = 3; i < atoms.size() && function.size() < 6; ++i) {
        if (atoms[i].size() != 1) {
            break;
        }
        function += upper(atoms[i][0]);
    }
    std::string sidc;
    sidc += 'S';
    sidc += letters->letter;
    sidc += dimension;
    sidc += 'P';
    sidc += function;
    sidc.resize(10, '-');
    sidc += "-----";
    return sidc;
}

std::optional<std::string> cotTypeFromSidc(std::string_view sidc) {
    const auto standard = standardOf(sidc);
    if (!standard) {
        return std::nullopt;
    }
    const char cotAff = cotAffiliation(affiliationOf(sidc));
    std::string type = "a-";
    type += cotAff;
    type += '-';
    if (*standard == Standard::Letter2525) {
        if (upper(sidc[0]) != 'S') {
            return std::nullopt;
        }
        char dimension = upper(sidc[2]);
        if (dimension == 'Z') {
            dimension = 'X';
        }
        type += dimension;
        for (std::size_t i = 4; i < std::min<std::size_t>(sidc.size(), 10); ++i) {
            if (sidc[i] == '-' || sidc[i] == '*') {
                break;
            }
            type += '-';
            type += upper(sidc[i]);
        }
        return type;
    }
    const std::string_view set = sidc.substr(4, 2);
    if (set == "01" || set == "02") {
        type += 'A';
    } else if (set == "05" || set == "06") {
        type += 'P';
    } else if (set == "10" || set == "11") {
        type += "G-U";
        if (set == "11") type += "-C";
    } else if (set == "15") {
        type += "G-E";
    } else if (set == "20") {
        type += "G-I";
    } else if (set == "30") {
        type += 'S';
    } else if (set == "35" || set == "36") {
        type += 'U';
    } else {
        type += 'G';
    }
    return type;
}

Affiliation affiliationOf(std::string_view sidc) {
    const auto standard = standardOf(sidc);
    if (!standard) {
        return Affiliation::None;
    }
    if (*standard == Standard::Letter2525) {
        const char letter = upper(sidc[1]);
        for (const auto& entry : kAffiliations) {
            if (entry.letter == letter) return entry.affiliation;
        }
        if (letter == 'G' || letter == 'W') return Affiliation::Pending;
        if (letter == 'D' || letter == 'M') return Affiliation::AssumedFriend;
        if (letter == 'L') return Affiliation::Neutral;
        return Affiliation::None;
    }
    switch (sidc[3]) {
        case '0': return Affiliation::Pending;
        case '1': return Affiliation::Unknown;
        case '2': return Affiliation::AssumedFriend;
        case '3': return Affiliation::Friend;
        case '4': return Affiliation::Neutral;
        case '5': return Affiliation::Suspect;
        case '6': return Affiliation::Hostile;
        default: return Affiliation::None;
    }
}

std::string withAffiliation(std::string_view sidc, Affiliation affiliation) {
    std::string out(sidc);
    const AffiliationLetters* letters = byAffiliation(affiliation);
    const auto standard = standardOf(sidc);
    if (letters == nullptr || !standard) {
        return out;
    }
    if (*standard == Standard::Letter2525) {
        out[1] = letters->letter;
    } else {
        out[3] = letters->digit;
    }
    return out;
}

char cotAffiliation(Affiliation affiliation) {
    const AffiliationLetters* letters = byAffiliation(affiliation);
    return letters == nullptr ? 'u' : letters->cot;
}

Affiliation affiliationFromCot(char letter) {
    const char l = lower(letter);
    for (const auto& entry : kAffiliations) {
        if (entry.cot == l) return entry.affiliation;
    }
    if (l == 'o') return Affiliation::None;
    return Affiliation::Unknown;
}

std::optional<Symbol> fromEvent(const tak::Event& event) {
    const tak::Node* node = event.detail.child(kMilicon);
    if (node == nullptr || node->attrOr("id").empty()) {
        node = event.detail.child(kMilsym);
    }
    if (node != nullptr && !node->attrOr("id").empty()) {
        Symbol symbol;
        symbol.sidc = node->attrOr("id");
        for (const tak::Node* m : node->all(kModifier)) {
            const std::string code = m->attrOr("code");
            if (!code.empty() && !m->text.empty()) {
                symbol.modifiers.push_back({code, m->text});
            }
        }
        if (const tak::Node* link = node->child("link")) {
            symbol.controlPoint = parsePoint(link->attrOr("point"));
        }
        return symbol;
    }
    if (const auto sidc = sidcFromCotType(event.type)) {
        Symbol symbol;
        symbol.sidc = *sidc;
        return symbol;
    }
    return std::nullopt;
}

void applyTo(tak::Event& event, const Symbol& symbol) {
    event.detail.remove(kMilicon);
    event.detail.remove(kMilsym);
    if (symbol.sidc.empty()) {
        return;
    }
    if (const auto type = cotTypeFromSidc(symbol.sidc)) {
        event.type = *type;
    }
    auto build = [&symbol](std::string_view tag) {
        tak::Node node{std::string(tag)};
        node.setAttr("id", symbol.sidc);
        for (const auto& m : symbol.modifiers) {
            tak::Node child{std::string(kModifier)};
            child.setAttr("code", m.code);
            child.text = m.value;
            node.add(std::move(child));
        }
        if (symbol.controlPoint) {
            node.addNew("link", {{"point", pointText(*symbol.controlPoint)},
                                 {"uid", tak::newUid()},
                                 {"type", "b-m-p-c"},
                                 {"relation", "c-p"}});
        }
        return node;
    };
    event.detail.add(build(kMilicon));
    if (standardOf(symbol.sidc) == Standard::Letter2525) {
        event.detail.add(build(kMilsym));
    }
}

const char* optionName(std::string_view code) {
    for (const auto& entry : kOptions) {
        if (entry.code == code) return entry.name;
    }
    return nullptr;
}

std::vector<std::pair<std::string, std::string>> renderOptions(const Symbol& symbol) {
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& m : symbol.modifiers) {
        if (const char* name = optionName(m.code)) {
            out.emplace_back(name, m.value);
        }
    }
    return out;
}

}
