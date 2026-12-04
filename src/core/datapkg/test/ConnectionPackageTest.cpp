#include <catch2/catch_test_macros.hpp>

#include "sa/datapkg/ConnectionPackage.h"
#include "sa/datapkg/Zip.h"

using namespace sa::datapkg;

namespace {

// The preference file FreeTAKServer 2.2 writes, indented as it writes it.
const char* kFreeTakPref = R"(<?xml version='1.0' encoding='ASCII' standalone='yes'?>
    <preferences>
        <preference version="1" name="cot_streams">
            <entry key="count" class="class java.lang.Integer">1</entry>
            <entry key="description0" class="class java.lang.String">FreeTAKServer_10.0.0.5</entry>
            <entry key="enabled0" class="class java.lang.Boolean">false</entry>
            <entry key="connectString0" class="class java.lang.String">10.0.0.5:8089:ssl</entry>
        </preference>
        <preference version="1" name="com.atakmap.app_preferences">
            <entry key="displayServerConnectionWidget" class="class java.lang.Boolean">true</entry>
            <entry key="caLocation" class="class java.lang.String">/cert/10-0-0-5_FreeTAKServer.p12</entry>
            <entry key="caPassword" class="class java.lang.String">supersecret</entry>
            <entry key="clientPassword" class="class java.lang.String">supersecret</entry>
            <entry key="certificateLocation" class="class java.lang.String">/cert/alice.p12</entry>
        </preference>
    </preferences>
    )";

// A TAK Server package that has the device enroll for its certificate.
const char* kEnrollPref = R"(<?xml version='1.0' standalone='yes'?>
<preferences>
  <preference version="1" name="cot_streams">
    <entry key="count" class="class java.lang.Integer">2</entry>
    <entry key="description0" class="class java.lang.String">Unit TAK</entry>
    <entry key="connectString0" class="class java.lang.String">tak.example.org:8089:ssl</entry>
    <entry key="caLocation0" class="class java.lang.String">cert/truststore-root.p12</entry>
    <entry key="caPassword0" class="class java.lang.String">atakatak</entry>
    <entry key="enrollForCertificateWithTrust0" class="class java.lang.Boolean">true</entry>
    <entry key="useAuth0" class="class java.lang.Boolean">true</entry>
    <entry key="description1" class="class java.lang.String">Plain</entry>
    <entry key="connectString1" class="class java.lang.String">[fd00::5]:8087:tcp</entry>
  </preference>
</preferences>
)";

}  // namespace

TEST_CASE("connect strings split into host, port and protocol") {
    const auto plain = parseConnectString("tak.example.org:8089:ssl");
    REQUIRE(plain);
    CHECK(plain->host == "tak.example.org");
    CHECK(plain->port == 8089);
    CHECK(plain->protocol == "ssl");
    const auto v6 = parseConnectString("[fd00::5]:8087:TCP");
    REQUIRE(v6);
    CHECK(v6->host == "fd00::5");
    CHECK(v6->protocol == "tcp");
    CHECK_FALSE(parseConnectString("tak.example.org:8089"));
    CHECK_FALSE(parseConnectString("tak.example.org:0:ssl"));
    CHECK_FALSE(parseConnectString("tak.example.org:70000:ssl"));
    CHECK_FALSE(parseConnectString(":8089:ssl"));
}

TEST_CASE("a FreeTAKServer package gives the server, its trust store and the client certificate") {
    const std::string zip = writeZip({{"fts.pref", kFreeTakPref},
                                      {"manifest.xml", "<MissionPackageManifest version=\"2\"/>"},
                                      {"alice.p12", "CLIENT"},
                                      {"10-0-0-5_FreeTAKServer.p12", "TRUST"}});
    const auto servers = readConnectionPackage(zip);
    REQUIRE(servers.size() == 1);
    const ServerConnection& s = servers[0];
    CHECK(s.description == "FreeTAKServer_10.0.0.5");
    CHECK(s.host == "10.0.0.5");
    CHECK(s.port == 8089);
    CHECK(s.protocol == "ssl");
    CHECK(s.trustStore == "TRUST");
    CHECK(s.trustStorePassword == "supersecret");
    CHECK(s.clientCert == "CLIENT");
    CHECK(s.clientCertName == "alice.p12");
    CHECK(s.clientCertPassword == "supersecret");
    CHECK_FALSE(s.enroll);
}

TEST_CASE("a WinTAK package with the real package zipped inside it is read too") {
    const std::string inner = writeZip({{"5c2b/fts.pref", kFreeTakPref},
                                        {"5c2b/alice.p12", "CLIENT"},
                                        {"5c2b/10-0-0-5_FreeTAKServer.p12", "TRUST"},
                                        {"MANIFEST/manifest.xml", "<MissionPackageManifest version=\"2\"/>"}});
    const std::string outer = writeZip({{"MANIFEST/manifest.xml", "<MissionPackageManifest version=\"2\"/>"},
                                        {"80b8/alice.zip", inner}});
    const auto servers = readConnectionPackage(outer);
    REQUIRE(servers.size() == 1);
    CHECK(servers[0].clientCert == "CLIENT");
    CHECK(servers[0].trustStore == "TRUST");
}

TEST_CASE("an enrollment package names the trust store and asks to enroll") {
    const std::string zip = writeZip({{"MANIFEST/manifest.xml", "<MissionPackageManifest version=\"2\"/>"},
                                      {"certs/config.pref", kEnrollPref},
                                      {"certs/truststore-root.p12", "TRUST"}});
    const auto servers = readConnectionPackage(zip);
    REQUIRE(servers.size() == 2);
    CHECK(servers[0].description == "Unit TAK");
    CHECK(servers[0].host == "tak.example.org");
    CHECK(servers[0].trustStore == "TRUST");
    CHECK(servers[0].trustStorePassword == "atakatak");
    CHECK(servers[0].clientCert.empty());
    CHECK(servers[0].enroll);
    CHECK(servers[0].useAuth);
    CHECK(servers[1].host == "fd00::5");
    CHECK(servers[1].port == 8087);
    CHECK(servers[1].protocol == "tcp");
    CHECK(servers[1].trustStore.empty());
}

TEST_CASE("files that are not connection packages give no servers") {
    CHECK(readConnectionPackage("not a zip").empty());
    CHECK(readConnectionPackage(writeZip({{"notes.txt", "hello"}})).empty());
    CHECK(readConnectionPackage(writeZip({{"x.pref", "<preferences><preference name=\"other\"/></preferences>"}})).empty());
    const std::string doctype = R"(<!DOCTYPE p [<!ENTITY e SYSTEM "file:///etc/passwd">]><preferences>
<preference name="cot_streams"><entry key="count">1</entry><entry key="connectString0">&e;:8089:ssl</entry></preference>
</preferences>)";
    for (const auto& s : readConnectionPackage(writeZip({{"x.pref", doctype}}))) {
        CHECK(s.host.find("root") == std::string::npos);
    }
}

TEST_CASE("a package cannot claim more servers than the limit") {
    std::string pref = "<preferences><preference name=\"cot_streams\"><entry key=\"count\">100000</entry>";
    for (int i = 0; i < 40; ++i) {
        pref += "<entry key=\"connectString" + std::to_string(i) + "\">h" + std::to_string(i) + ":8089:ssl</entry>";
    }
    pref += "</preference></preferences>";
    CHECK(readConnectionPackage(writeZip({{"x.pref", pref}})).size() == 32);
}
