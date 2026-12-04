// JavaScript number rules.

#pragma once

#include <string>
#include <system_error>
#include <string_view>

namespace sa::js {

// Converts text to a number.
double numberFromString(std::string_view text);

struct DecimalChars {
    const char* ptr;
    std::errc ec;
};

DecimalChars decimalFromChars(const char* first, const char* last, double& value);

// Rounds to the nearest integer with halves up.
double mathRound(double value);

// Formats a number with fixed decimals.
std::string toFixed(double value, int decimals);

// The shortest text that reads back as the same number.
std::string numberToString(double value);

}  // namespace sa::js
