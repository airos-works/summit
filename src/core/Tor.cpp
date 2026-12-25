#include "core/Tor.h"
#include "Wording.h"
#include "core/Address.h"
#include "core/InternalPages.h"
#include "core/LinkPrivacy.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <random>
#include <sstream>

namespace summit::tor {
namespace {

std::string Lower(std::string_view text)
{
    std::string out(text);
    for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string_view TrimView(std::string_view text)
{
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    return text;
}

bool StartsWithNoCase(std::string_view text, std::string_view prefix)
{
    return text.size() >= prefix.size() && Lower(text.substr(0, prefix.size())) == prefix;
}

// The authority of an http(s) URL ("user@host:port"), or nothing.
std::optional<std::string_view> Authority(std::string_view url)
{
    const size_t colon = url.find("://");
    if (colon == std::string_view::npos) return std::nullopt;
    const auto scheme = Lower(url.substr(0, colon));
    if (scheme != "http" && scheme != "https") return std::nullopt;
    auto rest = url.substr(colon + 3);
    return rest.substr(0, rest.find_first_of("/?#"));
}

// RFC 4648 base32 (lower case, no padding).
std::optional<std::vector<uint8_t>> Base32Decode(std::string_view text)
{
    std::vector<uint8_t> out;
    uint32_t buffer = 0;
    int bits = 0;
    for (char c : text) {
        int value;
        if (c >= 'a' && c <= 'z') value = c - 'a';
        else if (c >= '2' && c <= '7') value = c - '2' + 26;
        else return std::nullopt;
        buffer = (buffer << 5) | static_cast<uint32_t>(value);
        bits += 5;
        if (bits >= 8) {
            out.push_back(static_cast<uint8_t>(buffer >> (bits - 8)));
            bits -= 8;
        }
    }
    return out;
}

bool IsHex(std::string_view text)
{
    return std::all_of(text.begin(), text.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)); });
}

// host:port, [v6]:port or v4:port with a port 1-65535.
bool ValidBridgeAddress(std::string_view address)
{
    const size_t colon = address.rfind(':');
    if (colon == std::string_view::npos || colon == 0 || colon + 1 >= address.size()) return false;
    const auto port = address.substr(colon + 1);
    if (port.size() > 5 || !std::all_of(port.begin(), port.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }))
        return false;
    const int number = std::stoi(std::string(port));
    if (number < 1 || number > 65535) return false;
    const auto host = address.substr(0, colon);
    if (host.front() == '[') return host.back() == ']' && host.size() > 2;
    return std::all_of(host.begin(), host.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-';
    });
}

std::string Quote(std::string_view text)
{
    std::string out = "\"";
    for (char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}

} // namespace

// ---- Onion names ----

bool IsOnionHost(std::string_view host)
{
    if (!host.empty() && host.back() == '.') host.remove_suffix(1);
    const auto lower = Lower(host);
    return lower == "onion" || (lower.size() > 6 && lower.compare(lower.size() - 6, 6, ".onion") == 0);
}

bool IsOnionURL(std::string_view url)
{
    const auto host = linkprivacy::HostOf(url);
    return !host.empty() && IsOnionHost(host);
}

bool IsValidOnionV3Host(std::string_view host)
{
    if (!IsOnionHost(host)) return false;
    if (host.back() == '.') host.remove_suffix(1);
    auto lower = Lower(host);
    lower.resize(lower.size() - 6); // ".onion"
    // The service's label is the last one: subdomains may come before it.
    const auto label = lower.substr(lower.rfind('.') == std::string::npos ? 0 : lower.rfind('.') + 1);
    if (label.size() != 56) return false;
    const auto bytes = Base32Decode(label);
    if (!bytes || bytes->size() != 35 || (*bytes)[34] != 3) return false;
    // checksum = SHA3-256(".onion checksum" | pubkey | version)[:2]
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int length = 0;
    EVP_MD_CTX* context = EVP_MD_CTX_new();
    if (!context) return false;
    static const char prefix[] = ".onion checksum";
    const uint8_t version = 3;
    bool ok = EVP_DigestInit_ex(context, EVP_sha3_256(), nullptr) == 1
        && EVP_DigestUpdate(context, prefix, sizeof(prefix) - 1) == 1
        && EVP_DigestUpdate(context, bytes->data(), 32) == 1
        && EVP_DigestUpdate(context, &version, 1) == 1
        && EVP_DigestFinal_ex(context, digest, &length) == 1;
    EVP_MD_CTX_free(context);
    return ok && length >= 2 && digest[0] == (*bytes)[32] && digest[1] == (*bytes)[33];
}

std::optional<std::string> OnionAddress(std::string_view typed)
{
    auto text = TrimView(typed);
    if (text.empty() || text.find_first_of(" \t\r\n") != std::string_view::npos) return std::nullopt;
    if (text.find("://") != std::string_view::npos) {
        if (!IsOnionURL(text)) return std::nullopt;
        return std::string(text);
    }
    const auto host = text.substr(0, text.find_first_of(":/?#"));
    if (!IsOnionHost(host) || host == "onion" || host == "onion.") return std::nullopt;
    return "http://" + std::string(text);
}

std::optional<std::string> OnionLocationOffer(std::string_view pageURL, std::string_view headerValue)
{
    const auto page = Authority(pageURL);
    if (!page || !StartsWithNoCase(pageURL, "https://") || IsOnionURL(pageURL)) return std::nullopt;
    const auto value = TrimView(headerValue);
    const auto authority = Authority(value);
    if (!authority || authority->find('@') != std::string_view::npos || !IsOnionURL(value)) return std::nullopt;
    if (value.find_first_of(" \t\r\n") != std::string_view::npos) return std::nullopt;
    return std::string(value);
}

// ---- Bridges ----

const std::vector<std::string>& LyrebirdTransports()
{
    static const std::vector<std::string> transports { "meek_lite", "obfs2", "obfs3", "obfs4", "scramblesuit", "webtunnel", "snowflake" };
    return transports;
}

std::string TransportForBuiltIn(std::string_view builtIn)
{
    if (builtIn == "meek" || builtIn == "meek-azure") return "meek_lite";
    return std::string(builtIn);
}

std::optional<BridgeLine> ParseBridgeLine(std::string_view text, std::string* error)
{
    auto fail = [&](const char* why) -> std::optional<BridgeLine> {
        if (error) *error = why;
        return std::nullopt;
    };
    text = TrimView(text);
    if (StartsWithNoCase(text, "bridge ")) text = TrimView(text.substr(7));
    if (text.empty()) return fail("empty");
    std::vector<std::string> words;
    std::istringstream stream { std::string(text) };
    for (std::string word; stream >> word;) words.push_back(word);
    BridgeLine bridge;
    size_t next = 0;
    // A transport name comes first unless the first word is an address.
    if (!ValidBridgeAddress(words[0])) {
        const auto& word = words[0];
        if (!std::all_of(word.begin(), word.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }))
            return fail("not a bridge line");
        bridge.transport = Lower(word);
        next = 1;
    }
    if (next >= words.size() || !ValidBridgeAddress(words[next])) return fail("no address (host:port)");
    bridge.address = words[next++];
    if (next < words.size() && words[next].find('=') == std::string::npos) {
        auto fingerprint = words[next];
        if (fingerprint.size() != 40 || !IsHex(fingerprint)) return fail("the fingerprint is not 40 hexadecimal digits");
        bridge.fingerprint = fingerprint;
        ++next;
    }
    for (; next < words.size(); ++next)
        if (words[next].find('=') == std::string::npos || words[next].front() == '=') return fail("an argument is not key=value");
    if (!bridge.transport.empty()
        && std::find(LyrebirdTransports().begin(), LyrebirdTransports().end(), bridge.transport) == LyrebirdTransports().end())
        return fail("an unknown transport (Summit has obfs4, snowflake, meek_lite and webtunnel)");
    // As tor writes it: single spaces.
    for (size_t i = 0; i < words.size(); ++i) {
        if (i) bridge.line += ' ';
        bridge.line += i == 0 && !bridge.transport.empty() ? bridge.transport : words[i];
    }
    return bridge;
}

std::vector<BridgeLine> ParseBridgeLines(std::string_view text, std::vector<std::string>* errors)
{
    std::vector<BridgeLine> bridges;
    std::istringstream stream { std::string(text) };
    int number = 0;
    for (std::string line; std::getline(stream, line);) {
        ++number;
        const auto trimmed = TrimView(line);
        if (trimmed.empty() || trimmed.front() == '#') continue;
        std::string error;
        if (auto bridge = ParseBridgeLine(trimmed, &error))
            bridges.push_back(std::move(*bridge));
        else if (errors)
            errors->push_back("line " + std::to_string(number) + ": " + error);
    }
    return bridges;
}

std::optional<BuiltInBridges> ParseBuiltInBridges(std::string_view json, std::string* error)
{
    auto value = nlohmann::json::parse(json, nullptr, false);
    if (value.is_discarded() || !value.is_object()) {
        if (error) *error = "not a JSON object";
        return std::nullopt;
    }
    BuiltInBridges bridges;
    for (const auto& [name, lines] : value.items()) {
        if (name == "_source" && lines.is_string()) {
            bridges.source = lines.get<std::string>();
            continue;
        }
        if (!lines.is_array()) continue;
        for (const auto& line : lines)
            if (line.is_string()) {
                if (auto bridge = ParseBridgeLine(line.get<std::string>())) bridges.lines[name].push_back(bridge->line);
            }
    }
    if (bridges.lines.empty()) {
        if (error) *error = "no bridges";
        return std::nullopt;
    }
    return bridges;
}

// ---- Settings ----

nlohmann::json ToJSON(const Settings& settings)
{
    return { { "bridges", settings.bridges }, { "customBridges", settings.customBridges },
        { "openOnionAutomatically", settings.openOnionAutomatically },
        { "updatesThroughTor", settings.updatesThroughTor } };
}

Settings FromJSON(const nlohmann::json& json)
{
    Settings settings;
    if (!json.is_object()) return settings;
    if (auto it = json.find("bridges"); it != json.end() && it->is_string()) {
        const auto& choices = BridgeChoices();
        auto value = it->get<std::string>();
        if (std::any_of(choices.begin(), choices.end(), [&](const BridgeChoice& choice) { return value == choice.id; }))
            settings.bridges = value;
    }
    if (auto it = json.find("customBridges"); it != json.end() && it->is_string()) settings.customBridges = it->get<std::string>();
    if (auto it = json.find("openOnionAutomatically"); it != json.end() && it->is_boolean())
        settings.openOnionAutomatically = it->get<bool>();
    if (auto it = json.find("updatesThroughTor"); it != json.end() && it->is_boolean())
        settings.updatesThroughTor = it->get<bool>();
    return settings;
}

const std::vector<BridgeChoice>& BridgeChoices()
{
    static const std::vector<BridgeChoice> choices {
        { "none", "None: connect to the Tor network directly" },
        { "obfs4", "obfs4 (built-in)" },
        { "snowflake", "Snowflake (built-in)" },
        { "meek", "meek (built-in)" },
        { "custom", "Bridges I enter" },
    };
    return choices;
}

std::string DescribeConnection(const Settings& settings, const BuiltInBridges* builtIn)
{
    if (settings.bridges == "none") return "the public Tor network";
    if (settings.bridges == "custom") {
        const auto bridges = ParseBridgeLines(settings.customBridges);
        std::vector<std::string> transports;
        for (const auto& bridge : bridges) {
            auto name = bridge.transport.empty() ? std::string("plain") : bridge.transport;
            if (std::find(transports.begin(), transports.end(), name) == transports.end()) transports.push_back(name);
        }
        std::string list;
        for (size_t i = 0; i < transports.size(); ++i) list += (i ? ", " : "") + transports[i];
        return "your bridges" + (list.empty() ? std::string() : " (" + list + ")");
    }
    const bool known = builtIn && builtIn->lines.count(settings.bridges);
    if (settings.bridges == "snowflake") return known ? "Snowflake" : "Snowflake (no built-in bridges)";
    return settings.bridges + " bridges (built-in)" + (known ? "" : ", none found");
}

// ---- torrc ----

std::string Torrc(const Settings& settings, const BuiltInBridges* builtIn, const Paths& paths, int owningProcess, std::string* error)
{
    std::vector<std::string> bridges;
    if (settings.bridges == "custom") {
        std::vector<std::string> errors;
        for (const auto& bridge : ParseBridgeLines(settings.customBridges, &errors)) bridges.push_back(bridge.line);
        if (bridges.empty()) {
            if (error) *error = errors.empty() ? "No bridges are entered in " SUMMIT_SETTINGS " › Privacy › Tor." : "The bridges in " SUMMIT_SETTINGS " › Privacy › Tor are not usable (" + errors.front() + ").";
            return {};
        }
    } else if (settings.bridges != "none") {
        if (!builtIn || !builtIn->lines.count(settings.bridges)) {
            if (error) *error = "Summit's Tor component has no built-in " + settings.bridges + " bridges.";
            return {};
        }
        bridges = builtIn->lines.at(settings.bridges);
    }
    bool needsTransport = std::any_of(bridges.begin(), bridges.end(), [](const std::string& line) {
        auto bridge = ParseBridgeLine(line);
        return bridge && !bridge->transport.empty();
    });
    if (needsTransport && paths.lyrebird.empty()) {
        if (error) *error = "Summit's Tor component has no lyrebird, which bridges with a transport need.";
        return {};
    }
    // tor splits ClientTransportPlugin at spaces and takes no quotes.
    if (needsTransport && paths.lyrebird.find_first_of(" \t\"\\") != std::string::npos) {
        if (error) *error = "tor cannot run lyrebird from a folder whose path has spaces (" + paths.lyrebird + ").";
        return {};
    }
    std::ostringstream torrc;
    torrc << "# Written by Summit for its Tor windows; rewritten at every start.\n";
    torrc << "DataDirectory " << Quote(paths.dataDirectory) << "\n";
    torrc << "SocksPort 127.0.0.1:auto IsolateSOCKSAuth\n";
    torrc << "ControlPort 127.0.0.1:auto\n";
    torrc << "ControlPortWriteToFile " << Quote(paths.controlPortFile) << "\n";
    torrc << "CookieAuthentication 1\n";
    torrc << "CookieAuthFile " << Quote(paths.cookieFile) << "\n";
    torrc << "AvoidDiskWrites 1\n";
    torrc << "ClientOnly 1\n";
    torrc << "DormantCanceledByStartup 1\n";
    if (paths.logFile.empty()) torrc << "Log notice stdout\n";
    // The whole value quoted: tor would keep quotes around the file name
    // alone as part of it.
    else torrc << "Log " << Quote("notice file " + paths.logFile) << "\n";
    if (owningProcess > 0) torrc << "__OwningControllerProcess " << owningProcess << "\n";
    if (!bridges.empty()) {
        torrc << "UseBridges 1\n";
        if (needsTransport) {
            torrc << "ClientTransportPlugin ";
            const auto& transports = LyrebirdTransports();
            for (size_t i = 0; i < transports.size(); ++i) torrc << (i ? "," : "") << transports[i];
            torrc << " exec " << paths.lyrebird << "\n";
        }
        for (const auto& line : bridges) torrc << "Bridge " << line << "\n";
    }
    return torrc.str();
}

// ---- Control protocol ----

std::optional<Reply> TakeReply(std::string& buffer)
{
    Reply reply;
    size_t position = 0;
    while (true) {
        const size_t end = buffer.find("\r\n", position);
        if (end == std::string::npos) return std::nullopt;
        const std::string_view line(buffer.data() + position, end - position);
        if (line.size() < 4) return std::nullopt;
        int status = 0;
        for (int i = 0; i < 3; ++i) {
            if (!std::isdigit(static_cast<unsigned char>(line[i]))) {
                // Not the protocol: drop the line.
                buffer.erase(0, end + 2);
                return std::nullopt;
            }
            status = status * 10 + (line[i] - '0');
        }
        reply.status = status;
        const char kind = line[3];
        std::string text(line.substr(4));
        position = end + 2;
        if (kind == '+') {
            // Data until a line with a single '.'; leading dots are doubled.
            while (true) {
                const size_t dataEnd = buffer.find("\r\n", position);
                if (dataEnd == std::string::npos) return std::nullopt;
                std::string_view data(buffer.data() + position, dataEnd - position);
                position = dataEnd + 2;
                if (data == ".") break;
                if (!data.empty() && data[0] == '.') data.remove_prefix(1);
                text += '\n';
                text += data;
            }
        }
        reply.lines.push_back(std::move(text));
        if (kind == ' ') {
            buffer.erase(0, position);
            return reply;
        }
        if (kind != '-' && kind != '+') {
            buffer.erase(0, position);
            return std::nullopt;
        }
    }
}

std::optional<std::string> ReplyValue(std::string_view line, std::string_view key)
{
    size_t position = 0;
    while (position < line.size()) {
        const size_t found = line.find(key, position);
        if (found == std::string_view::npos) return std::nullopt;
        const bool atStart = found == 0 || line[found - 1] == ' ';
        const size_t after = found + key.size();
        if (!atStart || after >= line.size() || line[after] != '=') {
            position = found + 1;
            continue;
        }
        size_t i = after + 1;
        std::string value;
        if (i < line.size() && line[i] == '"') {
            for (++i; i < line.size() && line[i] != '"'; ++i) {
                if (line[i] == '\\' && i + 1 < line.size()) ++i;
                value += line[i];
            }
        } else {
            while (i < line.size() && line[i] != ' ') value += line[i++];
        }
        return value;
    }
    return std::nullopt;
}

std::optional<Bootstrap> ParseBootstrap(std::string_view line)
{
    const size_t at = line.find("BOOTSTRAP");
    if (at == std::string_view::npos) return std::nullopt;
    Bootstrap status;
    const auto before = line.substr(0, at);
    status.problem = before.find("WARN") != std::string_view::npos || before.find("ERR") != std::string_view::npos;
    const auto rest = line.substr(at);
    auto progress = ReplyValue(rest, "PROGRESS");
    if (!progress || progress->empty() || !std::all_of(progress->begin(), progress->end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }))
        return std::nullopt;
    status.progress = std::min(100, std::stoi(*progress));
    status.tag = ReplyValue(rest, "TAG").value_or("");
    status.summary = ReplyValue(rest, "SUMMARY").value_or("");
    status.warning = ReplyValue(rest, "WARNING").value_or("");
    status.reason = ReplyValue(rest, "REASON").value_or("");
    return status;
}

std::optional<uint16_t> ParseListenerPort(std::string_view text)
{
    auto value = text;
    if (const size_t equals = value.find('='); equals != std::string_view::npos) value = value.substr(equals + 1);
    value = TrimView(value);
    if (!value.empty() && value.front() == '"') value.remove_prefix(1);
    // The first listener when there are several ("a:1" "b:2").
    value = value.substr(0, value.find_first_of("\" "));
    const size_t colon = value.rfind(':');
    if (colon == std::string_view::npos) return std::nullopt;
    const auto port = value.substr(colon + 1);
    if (port.empty() || port.size() > 5 || !std::all_of(port.begin(), port.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }))
        return std::nullopt;
    const int number = std::stoi(std::string(port));
    if (number < 1 || number > 65535) return std::nullopt;
    return static_cast<uint16_t>(number);
}

std::string HexEncode(std::string_view bytes)
{
    static const char digits[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (unsigned char c : bytes) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

// ---- Engine settings ----

std::string EngineSettingsJSON(uint16_t socksPort, const std::string& secret, const std::map<std::string, int>& generations)
{
    nlohmann::json sites = nlohmann::json::object();
    for (const auto& [site, generation] : generations) sites[site] = std::to_string(generation);
    nlohmann::json settings {
        { "proxy", { { "mode", "manual" }, { "socks", "127.0.0.1:" + std::to_string(socksPort) }, { "socksResolves", true }, { "bypass", "" } } },
        { "dns", { { "mode", "system" } } },
        { "partition", true },
        { "gpc", true },
        { "tor", { { "isolation", secret }, { "sites", sites } } },
    };
    return settings.dump();
}

std::string NewSecret()
{
    unsigned char bytes[16];
    if (RAND_bytes(bytes, sizeof(bytes)) != 1) {
        std::random_device device;
        for (auto& byte : bytes) byte = static_cast<unsigned char>(device());
    }
    return Lower(HexEncode(std::string_view(reinterpret_cast<const char*>(bytes), sizeof(bytes))));
}

Size RoundedContentSize(Size wanted, Size available)
{
    auto round = [](int value, int step, int minimum, int maximum) {
        int limit = std::max(minimum, maximum - maximum % step);
        int rounded = std::max(minimum, value - value % step);
        return std::min(rounded, limit);
    };
    return { round(wanted.width, 200, 600, available.width), round(wanted.height, 100, 400, available.height) };
}

// ---- The page of new tabs ----

std::string RenderTorPage(const TorPage& page)
{
    const std::string link = std::string(kTorPageScheme) + ":";
    const std::string token = "?token=" + EscapeHTML(page.token);
    std::string body;
    // The words of air/OS's windows, or of Android's tabs.
    const bool mobile = page.mobile;
    const std::string title = mobile ? "Private Tab with Tor" : "Private Window with Tor";
    if (page.phase == "ready") {
        const std::string prefix = kTorSearchPrefix;
        body = "<h1>" + title + R"(</h1>
<p class="lead">Connected to the Tor network)" + (page.connection.empty() ? std::string() : " (" + EscapeHTML(page.connection) + ")") + R"(.</p>
<form action=")" + EscapeHTML(prefix.substr(0, prefix.find('?'))) + R"(" method="get">
<input name="q" type="search" placeholder="Search with )" + kTorSearchName + R"( or type an address" aria-label="Search" autofocus>
<button type="submit">Search</button>
</form>
<p>Tor hides your IP address from the sites you visit, and the sites you visit from your network and internet
provider: Summit sends every page of )" + std::string(mobile ? "your Tor tabs" : "this window") + R"( through three Tor relays, and each site gets circuits of its own.
Use )" + std::string(mobile ? "New Tor Connection for This Site in the menu" : "File › New Tor Connection for This Site") + R"( when a site does not work or seems to recognise you.</p>
<p>.onion sites open only in Tor )" + std::string(mobile ? "tabs" : "windows") + R"(. Pages here can be slower, and some sites block Tor or ask you to prove
you are a person.</p>
<div class="note"><b>)" + std::string(mobile ? "Private tabs with Tor are not Tor Browser." : "Private windows with Tor are not Tor Browser.") + R"(</b> They keep your browsing apart from your other
)" + std::string(mobile ? "tabs and forget it when the last Tor tab closes" : "windows and forget it when the last Tor window closes") + R"(, and Summit protects them against fingerprinting as well as it can,
but they do not make you look like every other Tor user as Tor Browser does. If your safety depends on staying
anonymous, use <a href="https://www.torproject.org/download/">Tor Browser</a>.</div>
<script>
// The address this tab waited for while tor connected.
(function () {
  var hash = location.hash;
  if (hash.indexOf("#next=") !== 0) return;
  var next = decodeURIComponent(hash.slice(6));
  if (/^https?:\/\//i.test(next)) location.replace(next);
})();
</script>)";
    } else if (page.phase == "failed" && page.missing && !page.missingHelp.empty()) {
        body = "<h1>" + title + "</h1>\n<p class=\"lead\">" + EscapeHTML(page.missingHelp) + R"(</p>
<p><a class="button" href=")" + link + "retry" + token + R"(">Try Again</a></p>)";
    } else if (page.phase == "failed" && page.missing) {
        body = "<h1>" + title + R"(</h1>
<p class="lead">Tor windows need Summit's Tor component, which is not installed.</p>
<p>The component is tor, its pluggable transports (obfs4, Snowflake, meek, WebTunnel) and Tor Browser's built-in
bridges, in the summit_tor package (about 15 MB) of the Summit release this copy updates from. Summit downloads it,
checks its SHA-256 checksum and installs it with pkgman.</p>)";
        if (!page.installing.empty())
            body += R"(<p class="status"><span class="spinner"></span>)" + EscapeHTML(page.installing) + "</p>";
        else
            body += R"(<p><a class="button" href=")" + link + "install" + token + R"(">Install the Tor Component</a></p>)";
        if (!page.installError.empty()) body += R"(<pre class="error">)" + EscapeHTML(page.installError) + "</pre>";
    } else if (page.phase == "failed") {
        body = R"(<h1>Tor could not connect</h1>
<pre class="error">)" + EscapeHTML(page.error) + R"(</pre>
)";
        const std::string settings = mobile ? "Settings › Tor" : SUMMIT_SETTINGS " › Privacy › Tor";
        // Already through bridges: this network may block those too, so the
        // advice is another kind, not "a bridge".
        if (page.connection.empty() || page.connection == "the public Tor network")
            body += R"(<p>If your network blocks Tor, choose a bridge in )" + settings + R"(: Snowflake and obfs4 work
on most networks that block Tor, meek on the most restricted ones.</p>
)";
        else
            body += "<p>Tor tried to connect through " + EscapeHTML(page.connection) + R"(, which this network may block as
well. Try another kind in )" + settings + R"(: Snowflake and meek reach Tor through large content networks
that are hard to block, and bridges from <a href="https://bridges.torproject.org/">bridges.torproject.org</a> are on no
public list.</p>
)";
        body += R"(<p><a class="button" href=")" + link + "retry" + token + R"(">Try Again</a>
<a class="button secondary" href=")" + link + "settings" + token + R"(">Tor Settings…</a></p>)";
    } else {
        const int progress = std::clamp(page.progress, 0, 100);
        body = R"(<h1>Connecting to Tor…</h1>
<div class="bar" role="progressbar" aria-valuemin="0" aria-valuemax="100" aria-valuenow=")" + std::to_string(progress)
            + R"("><div style="width:)" + std::to_string(std::max(progress, 2)) + R"(%"></div></div>
<p class="status">)" + std::to_string(progress) + "% — " + EscapeHTML(page.summary.empty() ? "Starting Tor" : page.summary)
            + (page.connection.empty() ? std::string() : " · via " + EscapeHTML(page.connection)) + "</p>";
        if (!page.warning.empty())
            body += R"(<p class="warning">Tor is having trouble: )" + EscapeHTML(page.warning)
                + R"(. It keeps trying; if your network blocks Tor, a bridge in <a href=")" + link + "settings" + token
                + R"(">Tor settings</a> may help.</p>)";
        body += "<p>Nothing " + std::string(mobile ? "a Tor tab" : "this window") + " loads goes out before Tor is connected.</p>";
    }
    // Its one script runs by nonce; nothing else does (#438).
    return WithPagePolicy(R"(<!doctype html>
<html lang="en">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>)" + title + R"(</title>
<style>
*{box-sizing:border-box}html{background:#1b2030}body{margin:0;color:#ecf0f8;font:16px/1.55 system-ui,sans-serif;
background:linear-gradient(160deg,#2b2347 0%,#1e2436 55%,#171b28 100%);min-height:100vh}
main{max-width:720px;margin:auto;padding:64px 40px 40px}
.onion{display:block;margin-bottom:22px}
h1{font-size:36px;line-height:1.15;margin:0 0 14px;letter-spacing:-.5px}
p{margin:0 0 12px;color:#cfd5e6}.lead{font-size:18px;color:#ecf0f8}
a{color:#c9a6f2}
form{display:flex;margin:26px 0 30px;background:#fff;border-radius:10px;overflow:hidden;box-shadow:0 6px 24px rgba(0,0,0,.28)}
input{flex:1;border:0;padding:14px 16px;font:inherit;color:#1e1530;outline:none;min-width:0}
button,.button{border:0;background:#7d4698;color:#fff;font:inherit;font-weight:600;padding:0 20px;cursor:pointer;text-decoration:none}
.button{display:inline-block;padding:10px 20px;border-radius:8px;margin:8px 10px 0 0}.button.secondary{background:#3a4460}
button:hover,.button:hover{background:#9157ae}
.note{margin-top:26px;background:rgba(255,255,255,.07);border:1px solid rgba(255,255,255,.12);border-radius:10px;padding:16px 18px;
font-size:14px;color:#cfd5e6}
.bar{height:10px;background:rgba(255,255,255,.12);border-radius:5px;overflow:hidden;margin:26px 0 12px}
.bar div{height:100%;background:#a66fd0;transition:width .3s}
.warning{color:#ffd28a}.error{white-space:pre-wrap;background:rgba(0,0,0,.25);border-radius:8px;padding:12px 14px;color:#ffc2c2;font:13px/1.45 monospace}
.spinner{display:inline-block;width:12px;height:12px;border:2px solid #cfd5e6;border-top-color:transparent;border-radius:50%;
margin-right:8px;animation:spin 1s linear infinite}@keyframes spin{to{transform:rotate(360deg)}}
@media(max-width:620px){main{padding:40px 22px}h1{font-size:28px}}
</style>
<main>
<svg class="onion" width="56" height="64" viewBox="0 0 56 64" aria-hidden="true" focusable="false">
<g fill="none" stroke="#c9a6f2" stroke-width="3"><circle cx="28" cy="38" r="23"/><circle cx="28" cy="38" r="15"/></g>
<circle cx="28" cy="38" r="7" fill="#c9a6f2"/><path d="M28 15 C28 8 32 4 38 2" stroke="#c9a6f2" stroke-width="3" fill="none"/>
</svg>
)" + body + R"(
</main>
</html>
)", {"<script>\n// The address this tab waited for"});
}

std::optional<TorPageLink> ParseTorPageLink(std::string_view url)
{
    const std::string prefix = std::string(kTorPageScheme) + ":";
    if (url.size() > 512 || !StartsWithNoCase(url, prefix)) return std::nullopt;
    url.remove_prefix(prefix.size());
    const size_t query = url.find('?');
    TorPageLink link;
    link.action = std::string(url.substr(0, query));
    if (link.action != "retry" && link.action != "settings" && link.action != "install") return std::nullopt;
    if (query == std::string_view::npos) return std::nullopt;
    auto rest = url.substr(query + 1);
    if (rest.rfind("token=", 0) != 0) return std::nullopt;
    link.token = std::string(rest.substr(6));
    if (link.token.empty() || link.token.find('&') != std::string::npos) return std::nullopt;
    return link;
}

} // namespace summit::tor
