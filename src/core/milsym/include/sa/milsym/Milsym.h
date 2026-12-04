#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "sa/tak/Event.h"

namespace sa::milsym {

enum class Standard { Letter2525, Number2525 };

enum class Affiliation { Pending, Unknown, AssumedFriend, Friend, Neutral, Suspect, Hostile, Joker, Faker, None };

enum class Dimension { Space, Air, Ground, SeaSurface, Subsurface, Sof, Other };

struct Modifier {
    std::string code;
    std::string value;
};

struct Symbol {
    std::string sidc;
    std::vector<Modifier> modifiers;
    std::optional<tak::Point> controlPoint;

    std::string modifier(std::string_view code) const;
    void setModifier(std::string_view code, std::string_view value);
};

std::optional<Standard> standardOf(std::string_view sidc);
bool plausible(std::string_view sidc);

std::optional<std::string> sidcFromCotType(std::string_view cotType);
std::optional<std::string> cotTypeFromSidc(std::string_view sidc);

Affiliation affiliationOf(std::string_view sidc);
std::string withAffiliation(std::string_view sidc, Affiliation affiliation);
char cotAffiliation(Affiliation affiliation);
Affiliation affiliationFromCot(char letter);

std::optional<Symbol> fromEvent(const tak::Event& event);
void applyTo(tak::Event& event, const Symbol& symbol);

const char* optionName(std::string_view code);
std::vector<std::pair<std::string, std::string>> renderOptions(const Symbol& symbol);

}
