#include "core/Tor.h"
#include <iostream>

using namespace summit::tor;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}
}

int main()
{
    const std::string torProject = "2gzyxa5ihm7nsggfxnu52rck2vv4rvmdlkiu3zzui5du4xyclen53wid.onion";
    const std::string duckDuckGo = "duckduckgogg42xjoc72x3sjasowoarfbgcmvfimaftt6twagswzczad.onion";

    // Onion names
    Expect(IsOnionHost(torProject) && IsOnionHost("x.ONION") && IsOnionHost("a.b.onion.") && IsOnionHost("onion"), "onion hosts");
    Expect(!IsOnionHost("onion.example.com") && !IsOnionHost("exampleonion") && !IsOnionHost(""), "not onion hosts");
    Expect(IsOnionURL("http://" + torProject + "/index.html") && IsOnionURL("https://www." + torProject), "onion URLs");
    Expect(!IsOnionURL("https://example.com/?u=x.onion") && !IsOnionURL("ftp://" + torProject), "not onion URLs");
    Expect(IsValidOnionV3Host(torProject) && IsValidOnionV3Host(duckDuckGo) && IsValidOnionV3Host("www." + duckDuckGo), "valid v3");
    std::string broken = torProject;
    broken[10] = broken[10] == 'a' ? 'b' : 'a';
    Expect(!IsValidOnionV3Host(broken), "checksum checked");
    Expect(!IsValidOnionV3Host("expyuzz4wqqyqhjn.onion"), "v2 is not v3");
    Expect(OnionAddress(torProject) == "http://" + torProject, "bare onion host typed");
    Expect(OnionAddress(" " + torProject + "/about ") == "http://" + torProject + "/about", "onion with path typed");
    Expect(OnionAddress("https://" + duckDuckGo) == "https://" + duckDuckGo, "onion URL typed");
    Expect(!OnionAddress("example.com") && !OnionAddress("what is onion") && !OnionAddress("onion"), "not typed onions");

    // Onion-Location
    Expect(OnionLocationOffer("https://www.torproject.org/", " http://" + torProject + "/ ") == "http://" + torProject + "/", "offer");
    Expect(!OnionLocationOffer("http://www.torproject.org/", "http://" + torProject + "/"), "only on https pages");
    Expect(!OnionLocationOffer("https://" + torProject + "/", "http://" + duckDuckGo + "/"), "not on onion pages");
    Expect(!OnionLocationOffer("https://example.com/", "https://evil.example/"), "only onion addresses");
    Expect(!OnionLocationOffer("https://example.com/", "http://user:pass@" + torProject + "/"), "no credentials");
    Expect(!OnionLocationOffer("https://example.com/", "javascript:alert(1)"), "no other schemes");

    // Bridge lines
    std::string error;
    auto obfs4 = ParseBridgeLine("Bridge obfs4 192.0.2.1:443 0123456789ABCDEF0123456789ABCDEF01234567 cert=abc iat-mode=0", &error);
    Expect(obfs4 && obfs4->transport == "obfs4" && obfs4->address == "192.0.2.1:443"
            && obfs4->line == "obfs4 192.0.2.1:443 0123456789ABCDEF0123456789ABCDEF01234567 cert=abc iat-mode=0", "obfs4 line: " + error);
    auto vanilla = ParseBridgeLine("198.51.100.7:9001");
    Expect(vanilla && vanilla->transport.empty() && vanilla->line == "198.51.100.7:9001", "plain bridge");
    auto v6 = ParseBridgeLine("webtunnel [2001:db8::1]:443 url=https://example.com/path ver=0.0.1");
    Expect(v6 && v6->transport == "webtunnel" && v6->address == "[2001:db8::1]:443", "IPv6 webtunnel");
    Expect(!ParseBridgeLine("obfs4 192.0.2.1 cert=abc", &error), "no port");
    Expect(!ParseBridgeLine("obfs4 192.0.2.1:443 XYZ", &error), "bad fingerprint");
    Expect(!ParseBridgeLine("conjure 192.0.2.1:443", &error) && error.find("unknown transport") != std::string::npos, "unknown transport");
    Expect(!ParseBridgeLine("obfs4 192.0.2.1:99999"), "port range");
    std::vector<std::string> errors;
    auto lines = ParseBridgeLines("# mine\nobfs4 192.0.2.1:443 cert=x\n\nnot a bridge\nsnowflake 192.0.2.3:80\n", &errors);
    Expect(lines.size() == 2 && errors.size() == 1 && errors[0].rfind("line 4:", 0) == 0, "bridge lines with an error");

    // Built-in bridges, as bridges.json is made
    auto builtIn = ParseBuiltInBridges(R"({"_source": "tor-browser-build", "obfs4": ["obfs4 192.0.2.1:443 0123456789ABCDEF0123456789ABCDEF01234567 cert=a iat-mode=0"],
        "snowflake": ["snowflake 192.0.2.3:80 2B280B23E1107BB62ABFC40DDCC8824814F80A72 fingerprint=2B28 url=https://x/ fronts=a,b"],
        "meek": ["meek_lite 192.0.2.18:80 BE776A53492E1E044A26F17306E1BC46A55A1625 url=https://meek.example/ front=www.example.com"]})");
    Expect(builtIn && builtIn->lines.size() == 3 && builtIn->source == "tor-browser-build", "built-in bridges");
    Expect(!ParseBuiltInBridges("[]") && !ParseBuiltInBridges("{}"), "no built-in bridges");

    // Settings
    Settings settings;
    Expect(FromJSON(ToJSON(settings)) == settings, "settings round trip");
    settings.bridges = "snowflake";
    settings.openOnionAutomatically = true;
    settings.updatesThroughTor = true;
    Expect(FromJSON(ToJSON(settings)) == settings, "settings round trip 2");
    Expect(FromJSON({ { "bridges", "teleport" } }).bridges == "none", "unknown bridge choice");
    Expect(DescribeConnection(Settings {}, nullptr) == "the public Tor network", "describe none");
    Expect(DescribeConnection(settings, &*builtIn) == "Snowflake", "describe snowflake");
    Settings custom { "custom", "obfs4 192.0.2.1:443 cert=x\n198.51.100.7:9001\n", false };
    Expect(DescribeConnection(custom, nullptr) == "your bridges (obfs4, plain)", "describe custom");

    // torrc
    Paths paths { "/x/tor", "/x/lyrebird", "/p/Tor", "/p/Tor/control-port", "/p/Tor/control_auth_cookie", "/p/Tor/tor.log" };
    auto torrc = Torrc(Settings {}, nullptr, paths, 123, &error);
    Expect(torrc.find("SocksPort 127.0.0.1:auto IsolateSOCKSAuth\n") != std::string::npos && torrc.find("UseBridges") == std::string::npos
            && torrc.find("__OwningControllerProcess 123\n") != std::string::npos && torrc.find("CookieAuthentication 1") != std::string::npos
            && torrc.find("DataDirectory \"/p/Tor\"") != std::string::npos && torrc.find("Log \"notice file /p/Tor/tor.log\"\n") != std::string::npos,
        "torrc without bridges");
    torrc = Torrc(settings, &*builtIn, paths, 0, &error);
    Expect(torrc.find("UseBridges 1\n") != std::string::npos && torrc.find("ClientTransportPlugin meek_lite,obfs2,obfs3,obfs4,scramblesuit,webtunnel,snowflake exec /x/lyrebird\n") != std::string::npos
            && torrc.find("Bridge snowflake 192.0.2.3:80") != std::string::npos && torrc.find("Bridge obfs4") == std::string::npos,
        "torrc with snowflake");
    Paths noLyrebird = paths;
    auto spaced = paths;
    spaced.lyrebird = "/my tor/lyrebird";
    Expect(Torrc(settings, &*builtIn, spaced, 0, &error).empty() && error.find("spaces") != std::string::npos, "lyrebird path with spaces");
    noLyrebird.lyrebird.clear();
    Expect(Torrc(settings, &*builtIn, noLyrebird, 0, &error).empty() && error.find("lyrebird") != std::string::npos, "transport needs lyrebird");
    Expect(Torrc(Settings { "custom", "", false }, nullptr, paths, 0, &error).empty(), "custom without lines");
    Expect(Torrc(Settings { "obfs4", "", false }, nullptr, paths, 0, &error).empty(), "built-in without data");
    torrc = Torrc(Settings { "custom", "198.51.100.7:9001", false }, nullptr, noLyrebird, 0, &error);
    Expect(torrc.find("Bridge 198.51.100.7:9001\n") != std::string::npos && torrc.find("ClientTransportPlugin") == std::string::npos,
        "plain bridges need no transport");

    // Control protocol
    std::string buffer = "250-version=0.4.9.18\r\n250 OK\r\n650 STATUS_CLIENT NOTICE BOOTSTRAP PROGRESS=5 TAG=conn SUMMARY=\"Connecting to a relay\"\r\n250+info/names=\r\na\r\n..b\r\n.\r\n250 OK\r\n250-partial";
    auto reply = TakeReply(buffer);
    Expect(reply && reply->status == 250 && reply->lines.size() == 2 && reply->lines[0] == "version=0.4.9.18", "multi-line reply");
    reply = TakeReply(buffer);
    Expect(reply && reply->status == 650 && reply->lines.size() == 1, "event");
    auto bootstrap = ParseBootstrap(reply->lines[0]);
    Expect(bootstrap && bootstrap->progress == 5 && bootstrap->tag == "conn" && bootstrap->summary == "Connecting to a relay" && !bootstrap->problem, "bootstrap event");
    reply = TakeReply(buffer);
    Expect(reply && reply->lines.size() == 2 && reply->lines[0] == "info/names=\na\n.b", "data reply");
    Expect(!TakeReply(buffer) && buffer == "250-partial", "incomplete reply kept");
    bootstrap = ParseBootstrap("WARN BOOTSTRAP PROGRESS=10 TAG=conn_done SUMMARY=\"Connected to a relay\" WARNING=\"Connection refused\" REASON=CONNECTREFUSED COUNT=3 RECOMMENDATION=warn");
    Expect(bootstrap && bootstrap->problem && bootstrap->warning == "Connection refused" && bootstrap->reason == "CONNECTREFUSED", "bootstrap warning");
    Expect(ParseBootstrap("status/bootstrap-phase=NOTICE BOOTSTRAP PROGRESS=100 TAG=done SUMMARY=\"Done\"")->progress == 100, "GETINFO bootstrap");
    Expect(ParseListenerPort("net/listeners/socks=\"127.0.0.1:52060\"") == 52060, "socks listener");
    Expect(ParseListenerPort("PORT=127.0.0.1:36704\n") == 36704, "control port file");
    Expect(!ParseListenerPort("PORT=127.0.0.1:") && !ParseListenerPort("nothing"), "no port");
    Expect(HexEncode(std::string("\x01\xab", 2)) == "01AB", "hex");
    Expect(ReplyValue("A=1 AB=\"x y\" B=2", "AB") == "x y" && ReplyValue("A=1 AB=\"x y\" B=2", "B") == "2", "reply values");

    // Engine settings
    auto json = nlohmann::json::parse(EngineSettingsJSON(9150, "s3cret", { { "example.com", 2 } }));
    Expect(json["proxy"]["socks"] == "127.0.0.1:9150" && json["proxy"]["socksResolves"] == true && json["proxy"]["bypass"] == ""
            && json["dns"]["mode"] == "system" && json["tor"]["isolation"] == "s3cret" && json["tor"]["sites"]["example.com"] == "2",
        "engine settings");
    Expect(NewSecret().size() == 32 && NewSecret() != NewSecret(), "secrets");

    // Window sizes
    auto size = RoundedContentSize({ 1366, 850 }, { 1920, 1080 });
    Expect(size.width == 1200 && size.height == 800, "rounded size");
    size = RoundedContentSize({ 300, 200 }, { 1920, 1080 });
    Expect(size.width == 600 && size.height == 400, "minimum size");
    size = RoundedContentSize({ 3000, 2000 }, { 1910, 1050 });
    Expect(size.width == 1800 && size.height == 1000, "within the screen");

    // The page of new tabs
    TorPage page;
    page.phase = "connecting";
    page.progress = 45;
    page.summary = "Loading <relay> descriptors";
    page.token = "t0k";
    auto html = RenderTorPage(page);
    Expect(html.find("45% — Loading &lt;relay&gt; descriptors") != std::string::npos && html.find("<script") == std::string::npos, "connecting page");
    page.phase = "failed";
    page.error = "tor stopped";
    html = RenderTorPage(page);
    Expect(html.find("summit-tor:retry?token=t0k") != std::string::npos && html.find("summit-tor:settings?token=t0k") != std::string::npos, "failed page");
    Expect(html.find("choose a bridge") != std::string::npos, "failed page without bridges");
    page.connection = "obfs4 bridges (built-in)";
    html = RenderTorPage(page);
    Expect(html.find("through obfs4 bridges (built-in)") != std::string::npos && html.find("Try another kind") != std::string::npos
            && html.find("choose a bridge") == std::string::npos, "failed page with bridges");
    page.connection.clear();
    page.missing = true;
    Expect(RenderTorPage(page).find("summit-tor:install?token=t0k") != std::string::npos, "missing component page");
    // Linux (#556): how to install the system's tor, and Try Again, no Install button.
    page.missingHelp = "Install the tor package <now>.";
    html = RenderTorPage(page);
    Expect(html.find("Install the tor package &lt;now&gt;.") != std::string::npos && html.find("summit-tor:retry?token=t0k") != std::string::npos
            && html.find("summit-tor:install") == std::string::npos,
        "Linux missing tor page");
    page.missingHelp.clear();
    page = TorPage {};
    page.phase = "ready";
    html = RenderTorPage(page);
    Expect(html.find("duckduckgogg42xjoc72x3sjasowoarfbgcmvfimaftt6twagswzczad.onion/\"") != std::string::npos
            && html.find("not Tor Browser") != std::string::npos, "ready page");
    page.mobile = true;
    html = RenderTorPage(page);
    Expect(html.find("Private Tab with Tor") != std::string::npos && html.find("last Tor tab closes") != std::string::npos
            && html.find("window") == std::string::npos, "ready page, mobile");
    page.phase = "failed";
    Expect(RenderTorPage(page).find("Settings › Tor") != std::string::npos, "failed page, mobile");
    auto link = ParseTorPageLink("summit-tor:retry?token=abc");
    Expect(link && link->action == "retry" && link->token == "abc", "page link");
    Expect(!ParseTorPageLink("summit-tor:rm?token=abc") && !ParseTorPageLink("summit-tor:retry") && !ParseTorPageLink("https://x/"), "bad page links");

    if (failures) {
        std::cerr << failures << " failures\n";
        return 1;
    }
    std::cout << "Tor tests passed\n";
    return 0;
}
