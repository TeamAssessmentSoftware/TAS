#include "sa/js/Number.h"

#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <version>

#if !defined(__cpp_lib_to_chars) && defined(__APPLE__)
#include <cerrno>
#include <cstdlib>
#include <xlocale.h>
#elif !defined(__cpp_lib_to_chars)
#include <locale>
#include <sstream>
#endif

namespace sa::js {

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

// A validated decimal literal to the nearest double.
double parseDecimal(const std::string& literal, bool& outOfRange) {
    outOfRange = false;
#if defined(__cpp_lib_to_chars)
    double v = 0.0;
    const char* last = literal.data() + literal.size();
    const auto res = std::from_chars(literal.data(), last, v, std::chars_format::general);
    if (res.ec == std::errc::result_out_of_range) {
        outOfRange = true;
        return 0.0;
    }
    return res.ec == std::errc{} && res.ptr == last ? v : kNaN;
#elif defined(__APPLE__)
    static const locale_t cLocale = newlocale(LC_ALL_MASK, "C", nullptr);
    char* end = nullptr;
    errno = 0;
    const double v = strtod_l(literal.c_str(), &end, cLocale);
    if (end != literal.c_str() + literal.size()) {
        return kNaN;
    }
    if (std::isinf(v) || (v == 0.0 && errno == ERANGE)) {
        outOfRange = true;
        return 0.0;
    }
    return v;
#else
    std::istringstream in(literal);
    in.imbue(std::locale::classic());
    double v = 0.0;
    in >> v;
    if (in.fail()) {
        // The literal is already validated, so a failed extraction is range.
        outOfRange = true;
        return 0.0;
    }
    return v;
#endif
}

bool isSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

bool isDigit(char c) { return c >= '0' && c <= '9'; }

std::string_view trim(std::string_view s) {
    while (!s.empty() && isSpace(s.front())) {
        s.remove_prefix(1);
    }
    while (!s.empty() && isSpace(s.back())) {
        s.remove_suffix(1);
    }
    return s;
}

int digitValue(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'Z') {
        return c - 'A' + 10;
    }
    return 99;
}

// Reads the digits after a number prefix.
double radixInteger(std::string_view digits, int radix) {
    if (digits.empty()) {
        return kNaN;
    }
    for (const char c : digits) {
        if (digitValue(c) >= radix) {
            return kNaN;
        }
    }
#if defined(__cpp_lib_to_chars)
    if (radix == 16) {
        // from_chars' hex format is a hex float without the prefix.
        double v = 0.0;
        const auto res = std::from_chars(digits.data(), digits.data() + digits.size(), v,
                                         std::chars_format::hex);
        return res.ec == std::errc::result_out_of_range ? kInf : v;
    }
#endif
    double v = 0.0;
    for (const char c : digits) {
        v = v * radix + digitValue(c);
    }
    return v;
}

// The power of ten of the leading significant digit.
long long leadingExponent(std::string_view intPart, std::string_view fracPart, long long exponent) {
    for (std::size_t k = 0; k < intPart.size(); ++k) {
        if (intPart[k] != '0') {
            return static_cast<long long>(intPart.size() - k - 1) + exponent;
        }
    }
    for (std::size_t k = 0; k < fracPart.size(); ++k) {
        if (fracPart[k] != '0') {
            return -static_cast<long long>(k + 1) + exponent;
        }
    }
    return 0;
}

// Reads a decimal literal.
double decimalLiteral(std::string_view s) {
    std::size_t i = 0;
    bool negative = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
        negative = s[i] == '-';
        ++i;
    }
    const std::size_t intStart = i;
    while (i < s.size() && isDigit(s[i])) {
        ++i;
    }
    const std::string_view intPart = s.substr(intStart, i - intStart);
    std::string_view fracPart;
    if (i < s.size() && s[i] == '.') {
        const std::size_t fracStart = ++i;
        while (i < s.size() && isDigit(s[i])) {
            ++i;
        }
        fracPart = s.substr(fracStart, i - fracStart);
    }
    if (intPart.empty() && fracPart.empty()) {
        return kNaN;  // ".", "+", "e5"
    }

    // Very large exponents are capped.
    long long exponent = 0;
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        ++i;
        bool expNegative = false;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
            expNegative = s[i] == '-';
            ++i;
        }
        const std::size_t expStart = i;
        while (i < s.size() && isDigit(s[i])) {
            if (exponent < 100000) {
                exponent = exponent * 10 + (s[i] - '0');
            }
            ++i;
        }
        if (i == expStart) {
            return kNaN;  // "1e"
        }
        if (expNegative) {
            exponent = -exponent;
        }
    }
    if (i != s.size()) {
        return kNaN;  // Refuses trailing text.
    }

    // Rebuilds the literal in a plain form.
    std::string literal(intPart.empty() ? std::string_view("0") : intPart);
    if (!fracPart.empty()) {
        literal += '.';
        literal += fracPart;
    }
    if (exponent != 0) {
        literal += 'e';
        literal += std::to_string(exponent);
    }

    bool outOfRange = false;
    double v = parseDecimal(literal, outOfRange);
    if (outOfRange) {
        // Overflows to infinity or zero.
        v = leadingExponent(intPart, fracPart, exponent) > 0 ? kInf : 0.0;
    }
    return negative ? -v : v;
}

const char* decimalPrefixEnd(const char* first, const char* last) {
    const char* p = first;
    const auto digits = [&] {
        const char* from = p;
        while (p < last && *p >= '0' && *p <= '9') {
            ++p;
        }
        return static_cast<std::size_t>(p - from);
    };
    if (p < last && *p == '-') {
        ++p;
    }
    std::size_t mantissa = digits();
    if (p < last && *p == '.') {
        ++p;
        mantissa += digits();
    }
    if (mantissa == 0) {
        return first;
    }
    if (p < last && (*p == 'e' || *p == 'E')) {
        const char* mark = p;
        ++p;
        if (p < last && (*p == '+' || *p == '-')) {
            ++p;
        }
        if (digits() == 0) {
            p = mark;
        }
    }
    return p;
}

}  // namespace

DecimalChars decimalFromChars(const char* first, const char* last, double& value) {
    const char* end = decimalPrefixEnd(first, last);
    if (end == first) {
        return {first, std::errc::invalid_argument};
    }
    bool outOfRange = false;
    const double v = parseDecimal(std::string(first, end), outOfRange);
    if (outOfRange) {
        return {end, std::errc::result_out_of_range};
    }
    if (std::isnan(v)) {
        return {first, std::errc::invalid_argument};
    }
    value = v;
    return {end, std::errc{}};
}

double numberFromString(std::string_view text) {
    const std::string_view s = trim(text);
    if (s.empty()) {
        return 0.0;  // Empty text is 0.
    }
    if (s == "Infinity" || s == "+Infinity") {
        return kInf;
    }
    if (s == "-Infinity") {
        return -kInf;
    }
    if (s.size() >= 2 && s[0] == '0') {
        switch (s[1]) {
            case 'x':
            case 'X':
                return radixInteger(s.substr(2), 16);
            case 'o':
            case 'O':
                return radixInteger(s.substr(2), 8);
            case 'b':
            case 'B':
                return radixInteger(s.substr(2), 2);
            default:
                break;
        }
    }
    return decimalLiteral(s);
}

double mathRound(double value) {
    // NaN, the infinities, -0 and every integer come back unchanged.
    if (!std::isfinite(value) || value == std::floor(value)) {
        return value;
    }
    const double lower = std::floor(value);
    const double rounded = value - lower >= 0.5 ? lower + 1.0 : lower;
    return rounded == 0.0 && value < 0.0 ? -0.0 : rounded;
}

std::string toFixed(double value, int decimals) {
    // Writes NaN and infinity as words.
    if (std::isnan(value)) {
        return "NaN";
    }
    if (std::isinf(value)) {
        return value < 0 ? "-Infinity" : "Infinity";
    }

    // Takes the sign off before rounding.
    const bool negative = value < 0.0;
    const double magnitude = std::fabs(value);

    constexpr int kExactDigits = 1074;
    std::array<char, 1500> buf{};
    const auto res = std::to_chars(buf.data(), buf.data() + buf.size(), magnitude,
                                   std::chars_format::fixed, kExactDigits);
    const std::string exact(buf.data(), res.ptr);
    const std::size_t dot = exact.find('.');

    // Digits outside 0 to 100 are refused.
    const auto keep = static_cast<std::size_t>(decimals < 0 ? 0 : (decimals > 100 ? 100 : decimals));
    std::string digits = exact.substr(0, dot) + exact.substr(dot + 1, keep);
    const bool roundUp = exact[dot + 1 + keep] >= '5';
    if (roundUp) {
        std::size_t k = digits.size();
        while (k > 0) {
            --k;
            if (digits[k] == '9') {
                digits[k] = '0';
            } else {
                ++digits[k];
                break;
            }
            if (k == 0) {
                digits.insert(digits.begin(), '1');  // 9.99 -> 10.0
            }
        }
    }

    const std::size_t intLen = digits.size() - keep;
    std::string out = negative ? "-" : "";
    out += digits.substr(0, intLen);
    if (keep > 0) {
        out += '.';
        out += digits.substr(intLen);
    }
    return out;
}

std::string numberToString(double value) {
    // Formats a number in base 10.
    if (std::isnan(value)) return "NaN";
    if (value == 0.0) return "0";  // Covers both zeros.
    if (std::isinf(value)) return value < 0 ? "-Infinity" : "Infinity";

    const bool negative = value < 0.0;
    const double magnitude = std::fabs(value);

    // The shortest digits and their exponent.
    std::array<char, 64> buf{};
    const auto res = std::to_chars(buf.data(), buf.data() + buf.size(), magnitude,
                                   std::chars_format::scientific);
    const std::string sci(buf.data(), res.ptr);

    const std::size_t ePos = sci.find('e');
    std::string mant = sci.substr(0, ePos);
    // Skips a plus sign that from_chars rejects.
    std::size_t expStart = ePos + 1;
    if (expStart < sci.size() && sci[expStart] == '+') ++expStart;
    int exp10 = 0;
    std::from_chars(sci.data() + expStart, sci.data() + sci.size(), exp10);

    // The bare significand digits `s`, and k = its length.
    std::string digits;
    for (char c : mant) {
        if (c != '.') digits.push_back(c);
    }
    const int k = static_cast<int>(digits.size());
    const int n = exp10 + 1;

    std::string out;
    if (k <= n && n <= 21) {
        // Integer with trailing zeros.
        out = digits + std::string(static_cast<std::size_t>(n - k), '0');
    } else if (0 < n && n <= 21) {
        // A dot inside the digits, after position n.
        out = digits.substr(0, static_cast<std::size_t>(n)) + "." +
              digits.substr(static_cast<std::size_t>(n));
    } else if (-6 < n && n <= 0) {
        // "0." then -n zeros then the digits.
        out = "0." + std::string(static_cast<std::size_t>(-n), '0') + digits;
    } else {
        // Exponential form.
        const int e = n - 1;
        out = digits.substr(0, 1);
        if (k > 1) out += "." + digits.substr(1);
        out += 'e';
        out += (e >= 0 ? '+' : '-');
        out += std::to_string(e >= 0 ? e : -e);
    }

    return negative ? "-" + out : out;
}

}  // namespace sa::js
