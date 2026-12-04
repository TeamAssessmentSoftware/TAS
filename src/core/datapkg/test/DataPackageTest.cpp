#include <catch2/catch_test_macros.hpp>

#include "sa/datapkg/DataPackage.h"
#include "sa/datapkg/Zip.h"

using namespace sa;
using namespace sa::datapkg;

TEST_CASE("zip entries round trip, stored and deflated") {
    std::string big(20000, 'x');
    for (std::size_t i = 0; i < big.size(); i += 7) {
        big[i] = static_cast<char>('a' + (i % 23));
    }
    const std::vector<ZipEntry> entries{{"a/one.txt", "ab"}, {"b/two.cot", big}, {"empty.txt", ""}};
    const std::string bytes = writeZip(entries);
    CHECK(bytes.substr(0, 4) == std::string("PK\x03\x04", 4));
    const auto back = readZip(bytes);
    REQUIRE(back);
    REQUIRE(back->size() == 3);
    CHECK((*back)[0].name == "a/one.txt");
    CHECK((*back)[0].data == "ab");
    CHECK((*back)[1].data == big);
    CHECK((*back)[2].data.empty());
    CHECK(bytes.size() < big.size());

    std::string broken = bytes;
    broken[40] = static_cast<char>(broken[40] ^ 0x5a);
    const auto bad = readZip(broken);
    CHECK((!bad || (*bad)[0].data != "ab" || (*bad)[1].data == big));
    CHECK_FALSE(readZip("not a zip"));
    CHECK(crc32("123456789") == 0xCBF43926u);
}

TEST_CASE("a central directory entry pointing past the end of the archive is refused, not read") {
    std::string bytes = writeZip({{"one.txt", "payload"}});
    const std::size_t end = bytes.rfind(std::string("PK\x05\x06", 4));
    REQUIRE(end != std::string::npos);
    const auto at32 = [&bytes](std::size_t at) {
        return static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at])) |
               static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + 1])) << 8 |
               static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + 2])) << 16 |
               static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + 3])) << 24;
    };
    const std::size_t central = at32(end + 16);
    for (const std::uint32_t offset : {0xfffffff0u, 0xffffffffu, 0xffffffe2u}) {
        for (int i = 0; i < 4; ++i) {
            bytes[central + 42 + static_cast<std::size_t>(i)] = static_cast<char>((offset >> (8 * i)) & 0xffu);
        }
        CHECK_FALSE(readZip(bytes));
    }
}

TEST_CASE("a package reads WinTAK's manifest and writes one WinTAK reads") {
    const std::string cot =
        "<event version=\"2.0\" uid=\"db11bb66-1202-44ca-ae4f-8c143c380c9a\" type=\"a-h-G\" how=\"h-g-i-g-o\" "
        "time=\"2026-10-15T14:39:26Z\" start=\"2026-10-15T14:39:26Z\" stale=\"2027-10-15T14:39:26Z\"><point lat=\"47.1041749\" "
        "lon=\"-104.7544181\" hae=\"9999999\" le=\"9999999\" ce=\"9999999\" /><detail><contact callsign=\"R.15.143926\" />"
        "<archive /><usericon iconsetpath=\"COT_MAPPING_2525B/a-h/a-h-G\" /><remarks> #testtag</remarks></detail></event>";
    const std::string manifest =
        "<MissionPackageManifest version=\"2\">\n  <Configuration>\n    <Parameter name=\"name\" value=\"DP-INDIA\" />\n"
        "    <Parameter name=\"uid\" value=\"97b9c048-ab3d-46eb-85b7-414533d7dfb0\" />\n  </Configuration>\n  <Contents>\n"
        "    <Content zipEntry=\"db11bb66-1202-44ca-ae4f-8c143c380c9a/db11bb66-1202-44ca-ae4f-8c143c380c9a.cot\" ignore=\"false\">\n"
        "      <Parameter name=\"uid\" value=\"db11bb66-1202-44ca-ae4f-8c143c380c9a\" />\n    </Content>\n  </Contents>\n"
        "</MissionPackageManifest>";
    const std::string zip = writeZip({{"MANIFEST/manifest.xml", manifest},
                                      {"db11bb66-1202-44ca-ae4f-8c143c380c9a/db11bb66-1202-44ca-ae4f-8c143c380c9a.cot", cot},
                                      {"loose/notes.txt", "hello"}});
    const auto p = read(zip);
    REQUIRE(p);
    CHECK(p->name == "DP-INDIA");
    CHECK(p->uid == "97b9c048-ab3d-46eb-85b7-414533d7dfb0");
    CHECK(p->onReceiveImport);
    REQUIRE(p->contents.size() == 2);
    CHECK(p->contents[0].isCot());
    CHECK(p->contents[0].uid == "db11bb66-1202-44ca-ae4f-8c143c380c9a");
    CHECK(p->contents[0].name == "R.15.143926");
    CHECK(p->contents[0].data == cot);
    CHECK_FALSE(p->contents[1].isCot());
    CHECK(p->contents[1].name == "notes.txt");

    Package mine;
    mine.name = "DP-CEDAR";
    mine.uid = "pkg-1";
    mine.remarks = "two items";
    mine.contents.push_back(Content{cotEntryName("db11bb66"), "db11bb66", "R.15.143926", cot, false});
    mine.contents.push_back(Content{fileEntryName("files", "route plan.kml"), {}, "route plan.kml", "<kml/>", false});
    const auto again = read(build(mine));
    REQUIRE(again);
    CHECK(again->name == "DP-CEDAR");
    CHECK(again->remarks == "two items");
    REQUIRE(again->contents.size() == 2);
    CHECK(again->contents[0].zipEntry == "db11bb66/db11bb66.cot");
    CHECK(again->contents[1].zipEntry == "files/route plan.kml");
    CHECK(again->contents[1].data == "<kml/>");
    CHECK(manifestXml(mine).find("<MissionPackageManifest version=\"2\">") == 0);
}

TEST_CASE("fileshare requests and acks round trip as TAK sends them") {
    FileShare s;
    s.filename = "DP-INDIA.zip";
    s.name = "DP-INDIA";
    s.senderUrl = "http://192.168.1.20:8080/getfile?file=abc&sender=INDIA";
    s.sizeInBytes = 1233;
    s.sha256 = "ab12";
    s.senderUid = "SA.self";
    s.senderCallsign = "INDIA";
    s.toUids = {"ANDROID-1"};
    const tak::Event e = fileShareEvent(s, 1790000000000);
    CHECK(e.type == "b-f-t-r");
    const std::string xml = e.xml();
    CHECK(xml.find("<fileshare filename=\"DP-INDIA.zip\"") != std::string::npos);
    CHECK(xml.find("<ackrequest") != std::string::npos);
    CHECK(xml.find("<dest uid=\"ANDROID-1\"/>") != std::string::npos);
    const auto back = fileShareFrom(*tak::parseEvent(xml, 0));
    REQUIRE(back);
    CHECK(back->senderUrl == s.senderUrl);
    CHECK(back->sizeInBytes == 1233);
    CHECK(back->senderCallsign == "INDIA");
    CHECK(back->toUids == std::vector<std::string>{"ANDROID-1"});
    CHECK_FALSE(back->ackUid.empty());
    const tak::Event ack = fileShareAck(*back, "SA.other", "CEDAR", true, 1790000000000);
    CHECK(ack.type == "b-f-t-a");
    CHECK(ack.xml().find("ackresponse") != std::string::npos);
}

TEST_CASE("hashtags are read from text and sticky tags appended once") {
    CHECK(hashtags("Contact at the #bridge, see #Bridge and #north_gate. Not a#tag") ==
          std::vector<std::string>{"#bridge", "#north_gate"});
    CHECK(normaliseTag("bridge 2") == "#bridge2");
    CHECK(normaliseTag("#") == "");
    CHECK(withTags("", {"testtag"}) == " #testtag");
    CHECK(withTags("seen #testtag", {"TESTTAG", "#alpha"}) == "seen #testtag #alpha");
}
