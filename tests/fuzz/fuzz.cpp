#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#if defined(T_TAK_XML)
#include "sa/tak/Alerts.h"
#include "sa/tak/Event.h"
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* d, std::size_t n) {
    const std::string_view s(reinterpret_cast<const char*>(d), n);
    if (auto e = sa::tak::parseEvent(s, 1700000000000)) {
        (void)sa::tak::emergencyFrom(*e);
    }
    (void)sa::tak::parseXml(s);
    (void)sa::tak::parseTime(s);
    return 0;
}
#elif defined(T_TAK_PROTO)
#include "sa/tak/Proto.h"
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* d, std::size_t n) {
    const std::string_view s(reinterpret_cast<const char*>(d), n);
    (void)sa::tak::decodeMessage(s, 1700000000000);
    (void)sa::tak::decodeEvent(s, 1700000000000);
    if (auto payload = sa::tak::parseMesh(s)) {
        (void)sa::tak::decodeMessage(*payload, 1700000000000);
    }
    return 0;
}
#elif defined(T_COT)
#include "sa/cot/Cot.h"
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* d, std::size_t n) {
    const std::string_view s(reinterpret_cast<const char*>(d), n);
    (void)sa::cot::classifyFrame(s);
    (void)sa::cot::decodeFrame(s, 1700000000000);
    (void)sa::cot::extractScores(s);
    return 0;
}
#elif defined(T_ZIP)
#include "sa/datapkg/DataPackage.h"
#include "sa/datapkg/Zip.h"
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* d, std::size_t n) {
    const std::string_view s(reinterpret_cast<const char*>(d), n);
    (void)sa::datapkg::readZip(s, 1u << 20);
    (void)sa::datapkg::read(s);
    return 0;
}
#elif defined(T_NMEA)
#include "sa/nmea/Decoder.h"
#include "sa/nmea/Nmea.h"
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* d, std::size_t n) {
    const std::string_view s(reinterpret_cast<const char*>(d), n);
    sa::nmea::Decoder strict(true, [] { return std::int64_t{1700000000000}; });
    sa::nmea::Decoder loose(false, [] { return std::int64_t{1700000000000}; });
    (void)strict.push(s);
    (void)loose.push(s.substr(0, n / 2));
    (void)loose.push(s.substr(n / 2));
    (void)sa::nmea::parseSentence(s, false);
    (void)sa::nmea::decodeLine(s, false);
    return 0;
}
#elif defined(T_MAVLINK)
#include "sa/mavlink/Mavlink.h"
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* d, std::size_t n) {
    sa::mavlink::Parser parser;
    parser.feed(d, n / 2);
    parser.feed(d + n / 2, n - n / 2);
    for (const auto& frame : parser.take()) {
        (void)sa::mavlink::decode(frame);
    }
    return 0;
}
#elif defined(T_MESH)
#include "sa/meshtastic/Meshtastic.h"
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* d, std::size_t n) {
    sa::meshtastic::StreamDecoder stream;
    stream.feed(d, n / 2);
    stream.feed(d + n / 2, n - n / 2);
    (void)stream.take();
    const sa::meshtastic::Bytes b(d, d + n);
    (void)sa::meshtastic::decodeFromRadio(b);
    (void)sa::meshtastic::decodeTakPli(b);
    (void)sa::meshtastic::decodeTakChat(b);
    (void)sa::meshtastic::decodePosition(b);
    (void)sa::meshtastic::decodeUser(b);
    return 0;
}
#endif
