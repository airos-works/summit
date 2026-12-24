#include "DamagedFile.h"
#include "EnergySaver.h"
#include "Feeds.h"
#include "WebAppManifest.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <set>
#include <sstream>

namespace summit {
using json = nlohmann::json;
namespace {
constexpr size_t kMaxDocument = 16 * 1024 * 1024, kMaxDepth = 64, kMaxNodes = 300000;

std::string Lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    return text;
}
std::string Trim(std::string_view text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    const auto last = text.find_last_not_of(" \t\r\n");
    return std::string(text.substr(first, last - first + 1));
}
void AppendUTF8(std::string& out, uint32_t code)
{
    if (code == 0 || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) code = 0xFFFD;
    if (code < 0x80) out += char(code);
    else if (code < 0x800) { out += char(0xC0 | (code >> 6)); out += char(0x80 | (code & 0x3F)); }
    else if (code < 0x10000) {
        out += char(0xE0 | (code >> 12)); out += char(0x80 | ((code >> 6) & 0x3F)); out += char(0x80 | (code & 0x3F));
    } else {
        out += char(0xF0 | (code >> 18)); out += char(0x80 | ((code >> 12) & 0x3F));
        out += char(0x80 | ((code >> 6) & 0x3F)); out += char(0x80 | (code & 0x3F));
    }
}
// &amp; &#38; &#x26; and the HTML entities feeds use in practice.
std::string DecodeEntities(std::string_view text)
{
    static const std::map<std::string, uint32_t, std::less<>> named {
        {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", 0xA0}, {"ndash", 0x2013},
        {"mdash", 0x2014}, {"hellip", 0x2026}, {"lsquo", 0x2018}, {"rsquo", 0x2019}, {"ldquo", 0x201C},
        {"rdquo", 0x201D}, {"copy", 0xA9}, {"reg", 0xAE}, {"trade", 0x2122}, {"euro", 0x20AC}, {"laquo", 0xAB},
        {"raquo", 0xBB}, {"middot", 0xB7}, {"bull", 0x2022}, {"times", 0xD7}, {"deg", 0xB0}
    };
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '&') { out += text[i]; continue; }
        const auto end = text.find(';', i + 1);
        if (end == std::string_view::npos || end - i > 12) { out += '&'; continue; }
        const auto entity = text.substr(i + 1, end - i - 1);
        if (!entity.empty() && entity[0] == '#') {
            uint32_t code = 0;
            bool hex = entity.size() > 1 && (entity[1] == 'x' || entity[1] == 'X');
            bool valid = entity.size() > (hex ? 2u : 1u);
            for (size_t j = hex ? 2 : 1; j < entity.size() && valid; ++j) {
                const char c = entity[j];
                const int digit = std::isdigit(static_cast<unsigned char>(c)) ? c - '0'
                    : hex && std::isxdigit(static_cast<unsigned char>(c)) ? std::tolower(c) - 'a' + 10 : -1;
                if (digit < 0 || code > 0x10FFFF) valid = false;
                else code = code * (hex ? 16 : 10) + digit;
            }
            if (valid) { AppendUTF8(out, code); i = end; continue; }
        } else if (auto found = named.find(entity); found != named.end()) {
            AppendUTF8(out, found->second);
            i = end;
            continue;
        }
        out += '&';
    }
    return out;
}
std::string EscapeHTML(std::string_view text, bool attribute = false)
{
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (attribute && c == '"') out += "&quot;";
        else out += c;
    }
    return out;
}

class XmlParser {
public:
    explicit XmlParser(std::string_view text) : fText(text) {}
    std::optional<XmlNode> Parse()
    {
        if (fText.size() > kMaxDocument) return {};
        // A byte order mark.
        if (fText.starts_with("\xEF\xBB\xBF")) fPos = 3;
        std::vector<XmlNode> stack;
        std::optional<XmlNode> root;
        while (fPos < fText.size()) {
            if (fText[fPos] != '<') {
                const auto next = fText.find('<', fPos);
                const auto run = fText.substr(fPos, next == std::string_view::npos ? std::string_view::npos : next - fPos);
                if (!stack.empty()) stack.back().text += DecodeEntities(run);
                fPos = next == std::string_view::npos ? fText.size() : next;
                continue;
            }
            if (fText.compare(fPos, 4, "<!--") == 0) {
                const auto end = fText.find("-->", fPos + 4);
                if (end == std::string_view::npos) return {};
                fPos = end + 3;
            } else if (fText.compare(fPos, 9, "<![CDATA[") == 0) {
                const auto end = fText.find("]]>", fPos + 9);
                if (end == std::string_view::npos) return {};
                if (!stack.empty()) stack.back().text += fText.substr(fPos + 9, end - fPos - 9);
                fPos = end + 3;
            } else if (fText.compare(fPos, 2, "<?") == 0) {
                const auto end = fText.find("?>", fPos + 2);
                if (end == std::string_view::npos) return {};
                fPos = end + 2;
            } else if (fText.compare(fPos, 2, "<!") == 0) {
                // DOCTYPE, with an internal subset in brackets.
                int depth = 0;
                for (++fPos; fPos < fText.size(); ++fPos) {
                    if (fText[fPos] == '[') ++depth;
                    else if (fText[fPos] == ']') --depth;
                    else if (fText[fPos] == '>' && depth <= 0) break;
                }
                ++fPos;
            } else if (fText.compare(fPos, 2, "</") == 0) {
                const auto end = fText.find('>', fPos);
                if (end == std::string_view::npos || stack.empty()) return {};
                const auto name = Trim(fText.substr(fPos + 2, end - fPos - 2));
                if (name != stack.back().name) return {};
                fPos = end + 1;
                XmlNode done = std::move(stack.back());
                stack.pop_back();
                if (stack.empty()) { root = std::move(done); break; }
                stack.back().children.push_back(std::move(done));
            } else {
                XmlNode node;
                bool selfClosing = false;
                if (!Element(node, selfClosing) || ++fNodes > kMaxNodes) return {};
                if (selfClosing) {
                    if (stack.empty()) { root = std::move(node); break; }
                    stack.back().children.push_back(std::move(node));
                } else {
                    if (stack.size() >= kMaxDepth) return {};
                    stack.push_back(std::move(node));
                }
            }
        }
        return root;
    }

private:
    bool Element(XmlNode& node, bool& selfClosing)
    {
        ++fPos;
        const auto nameEnd = fText.find_first_of(" \t\r\n/>", fPos);
        if (nameEnd == std::string_view::npos || nameEnd == fPos) return false;
        node.name = std::string(fText.substr(fPos, nameEnd - fPos));
        fPos = nameEnd;
        while (fPos < fText.size()) {
            const char c = fText[fPos];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { ++fPos; continue; }
            if (c == '>') { ++fPos; return true; }
            if (c == '/' && fPos + 1 < fText.size() && fText[fPos + 1] == '>') { fPos += 2; selfClosing = true; return true; }
            const auto equals = fText.find('=', fPos);
            if (equals == std::string_view::npos) return false;
            const auto name = Trim(fText.substr(fPos, equals - fPos));
            auto quote = fText.find_first_not_of(" \t\r\n", equals + 1);
            if (quote == std::string_view::npos || (fText[quote] != '"' && fText[quote] != '\'')) return false;
            const auto close = fText.find(fText[quote], quote + 1);
            if (close == std::string_view::npos || name.empty()) return false;
            node.attributes[name] = DecodeEntities(fText.substr(quote + 1, close - quote - 1));
            fPos = close + 1;
        }
        return false;
    }
    std::string_view fText;
    size_t fPos = 0, fNodes = 0;
};

// A title or name: plain text on one line.
std::string Plain(std::string_view text) { return FeedPlainText(text); }

std::string FirstText(const XmlNode& node, std::initializer_list<std::string_view> names)
{
    for (auto name : names)
        if (const auto* child = node.Child(name)) {
            auto text = Trim(child->AllText());
            if (!text.empty()) return text;
        }
    return {};
}
// Atom text constructs: text, html or xhtml.
std::string AtomHTML(const XmlNode& node)
{
    const auto type = node.Attribute("type");
    if (type == "xhtml") return node.InnerXML();
    if (type == "html" || type == "text/html") return node.AllText();
    return EscapeHTML(Trim(node.AllText()));
}
std::string TextToHTML(std::string_view text)
{
    std::string out;
    std::string paragraph;
    std::istringstream lines{std::string(text)};
    std::string line;
    auto flush = [&] {
        if (!Trim(paragraph).empty()) out += "<p>" + EscapeHTML(Trim(paragraph)) + "</p>";
        paragraph.clear();
    };
    while (std::getline(lines, line)) {
        if (Trim(line).empty()) flush();
        else paragraph += (paragraph.empty() ? "" : " ") + line;
    }
    flush();
    return out;
}
std::string HashHex(std::string_view text)
{
    uint64_t hash = 1469598103934665603ULL;
    for (unsigned char c : text) { hash ^= c; hash *= 1099511628211ULL; }
    char buffer[17];
    std::snprintf(buffer, sizeof buffer, "%016llx", static_cast<unsigned long long>(hash));
    return buffer;
}
bool ValidYouTubeID(std::string_view id)
{
    return id.size() == 11 && id.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_") == std::string_view::npos;
}

void FinishPost(FeedPost& post, const std::string& base)
{
    post.title = Plain(post.title);
    if (!post.link.empty()) post.link = ResolveURL(base, post.link);
    if (!post.link.starts_with("http://") && !post.link.starts_with("https://")) post.link.clear();
    if (!ValidYouTubeID(post.youtube)) post.youtube = YouTubeVideoID(post.link);
    if (post.id.empty()) post.id = !post.link.empty() ? post.link : post.title + "#" + std::to_string(post.published);
    // Ids can be long URLs; the store keys posts by a short form.
    post.id = HashHex(post.id);
    post.content = SanitizeFeedHTML(post.content, post.link.empty() ? base : post.link);
    if (post.title.empty()) {
        const auto text = FeedPlainText(post.content);
        post.title = text.size() > 80 ? text.substr(0, 80) + "…" : text;
    }
    std::erase_if(post.enclosures, [&](FeedEnclosure& enclosure) {
        enclosure.url = ResolveURL(base, enclosure.url);
        return !enclosure.url.starts_with("http://") && !enclosure.url.starts_with("https://");
    });
}
void AddEnclosure(FeedPost& post, const std::string& url, const std::string& type, const std::string& length)
{
    if (url.empty() || post.enclosures.size() >= 8) return;
    FeedEnclosure enclosure {url, type, 0};
    try { enclosure.length = length.empty() ? 0 : std::stoull(length); } catch (...) {}
    post.enclosures.push_back(std::move(enclosure));
}

std::optional<ParsedFeed> ParseRSS(const XmlNode& root, const std::string& base, bool rdf)
{
    const XmlNode* channel = root.Child("channel");
    if (!channel) return {};
    ParsedFeed feed;
    feed.format = rdf ? "rdf" : "rss";
    feed.title = Plain(FirstText(*channel, {"title"}));
    feed.link = FirstText(*channel, {"link"});
    feed.description = Plain(FirstText(*channel, {"description"}));
    try { feed.ttl = std::clamp(std::stoi(FirstText(*channel, {"ttl"})), 0, 7 * 24 * 60); } catch (...) {}
    // RSS 1.0 puts its items beside the channel.
    const auto items = rdf ? root.Children("item") : channel->Children("item");
    for (const auto* item : items) {
        if (feed.posts.size() >= 500) break;
        FeedPost post;
        post.title = FirstText(*item, {"title"});
        post.link = FirstText(*item, {"link"});
        if (const auto* guid = item->Child("guid")) {
            post.id = Trim(guid->AllText());
            if (post.link.empty() && guid->Attribute("isPermaLink") != "false" && post.id.starts_with("http")) post.link = post.id;
        }
        if (rdf && post.id.empty()) post.id = item->Attribute("rdf:about");
        post.author = Plain(FirstText(*item, {"creator", "author"}));
        post.published = ParseFeedDate(FirstText(*item, {"pubDate", "date", "published", "updated"}));
        // content:encoded is the whole post; description often a summary.
        post.content = FirstText(*item, {"encoded"});
        if (post.content.empty()) post.content = FirstText(*item, {"description"});
        for (const auto* enclosure : item->Children("enclosure"))
            AddEnclosure(post, enclosure->Attribute("url"), enclosure->Attribute("type"), enclosure->Attribute("length"));
        FinishPost(post, base);
        feed.posts.push_back(std::move(post));
    }
    if (!feed.link.empty()) feed.link = ResolveURL(base, feed.link);
    // As a post's link: web addresses only (#438), never file: or javascript:.
    if (!feed.link.starts_with("http://") && !feed.link.starts_with("https://")) feed.link.clear();
    return feed;
}

std::optional<ParsedFeed> ParseAtom(const XmlNode& root, const std::string& base)
{
    ParsedFeed feed;
    feed.format = "atom";
    auto alternate = [](const XmlNode& node) {
        std::string first;
        for (const auto* link : node.Children("link")) {
            const auto rel = link->Attribute("rel");
            if (rel.empty() || rel == "alternate") return link->Attribute("href");
            if (first.empty() && rel != "self" && rel != "enclosure" && rel != "hub") first = link->Attribute("href");
        }
        return first;
    };
    if (const auto* title = root.Child("title")) feed.title = Plain(AtomHTML(*title));
    feed.link = alternate(root);
    if (!feed.link.empty()) feed.link = ResolveURL(base, feed.link);
    // As a post's link: web addresses only (#438), never file: or javascript:.
    if (!feed.link.starts_with("http://") && !feed.link.starts_with("https://")) feed.link.clear();
    if (const auto* subtitle = root.Child("subtitle")) feed.description = Plain(AtomHTML(*subtitle));
    for (const auto* entry : root.Children("entry")) {
        if (feed.posts.size() >= 500) break;
        FeedPost post;
        if (const auto* title = entry->Child("title")) post.title = AtomHTML(*title);
        post.link = alternate(*entry);
        post.id = FirstText(*entry, {"id"});
        if (const auto* author = entry->Child("author")) post.author = Plain(FirstText(*author, {"name"}));
        post.published = ParseFeedDate(FirstText(*entry, {"published", "updated"}));
        if (const auto* content = entry->Child("content"); content && content->Attribute("src").empty())
            post.content = AtomHTML(*content);
        if (post.content.empty())
            if (const auto* summary = entry->Child("summary")) post.content = AtomHTML(*summary);
        // YouTube's channel feeds: the video and its description.
        post.youtube = FirstText(*entry, {"videoId"});
        if (const auto* group = entry->Child("group"); group && post.content.empty())
            if (const auto* description = group->Child("description")) post.content = TextToHTML(description->AllText());
        for (const auto* link : entry->Children("link"))
            if (link->Attribute("rel") == "enclosure")
                AddEnclosure(post, link->Attribute("href"), link->Attribute("type"), link->Attribute("length"));
        FinishPost(post, base);
        feed.posts.push_back(std::move(post));
    }
    return feed;
}

std::optional<ParsedFeed> ParseJSONFeed(std::string_view body, const std::string& base)
{
    const auto data = json::parse(body, nullptr, false);
    auto text = [](const json& object, const char* key) {
        auto it = object.find(key);
        return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    if (!data.is_object() || !text(data, "version").starts_with("https://jsonfeed.org/version/")) return {};
    if (!data.contains("items") || !data["items"].is_array()) return {};
    ParsedFeed feed;
    feed.format = "json";
    feed.title = Plain(text(data, "title"));
    feed.link = text(data, "home_page_url");
    if (!feed.link.empty()) feed.link = ResolveURL(base, feed.link);
    // As a post's link: web addresses only (#438), never file: or javascript:.
    if (!feed.link.starts_with("http://") && !feed.link.starts_with("https://")) feed.link.clear();
    feed.description = Plain(text(data, "description"));
    for (const auto& item : data["items"]) {
        if (!item.is_object() || feed.posts.size() >= 500) continue;
        FeedPost post;
        post.id = item.contains("id") && item["id"].is_number() ? item["id"].dump() : text(item, "id");
        post.title = text(item, "title");
        post.link = text(item, "url");
        post.content = text(item, "content_html");
        if (post.content.empty()) post.content = TextToHTML(text(item, "content_text"));
        if (post.content.empty()) post.content = EscapeHTML(text(item, "summary"));
        post.published = ParseFeedDate(text(item, "date_published"));
        if (item.contains("authors") && item["authors"].is_array() && !item["authors"].empty() && item["authors"][0].is_object())
            post.author = Plain(text(item["authors"][0], "name"));
        else if (item.contains("author") && item["author"].is_object()) post.author = Plain(text(item["author"], "name"));
        if (item.contains("attachments") && item["attachments"].is_array())
            for (const auto& attachment : item["attachments"])
                if (attachment.is_object())
                    AddEnclosure(post, text(attachment, "url"), text(attachment, "mime_type"),
                        attachment.contains("size_in_bytes") && attachment["size_in_bytes"].is_number_unsigned()
                            ? std::to_string(attachment["size_in_bytes"].get<uint64_t>()) : std::string());
        FinishPost(post, base);
        feed.posts.push_back(std::move(post));
    }
    return feed;
}

// At most limit bytes, never half a letter: JSON refuses that when it is saved.
std::string Shorter(const std::string& text, size_t limit)
{
    if (text.size() <= limit) return text;
    while (limit && (static_cast<unsigned char>(text[limit]) & 0xC0) == 0x80) --limit;
    return text.substr(0, limit);
}
std::string ReadFile(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}
bool WriteFile(const std::filesystem::path& path, const std::string& text)
{
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    const auto temporary = path.string() + ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << text;
        if (!file.flush()) { std::remove(temporary.c_str()); return false; }
    }
    std::filesystem::rename(temporary, path, error);
    return !error;
}
json PostJSON(const FeedPost& post)
{
    json enclosures = json::array();
    for (const auto& enclosure : post.enclosures)
        enclosures.push_back({{"url", enclosure.url}, {"type", enclosure.type}, {"length", enclosure.length}});
    return {{"id", post.id}, {"title", post.title}, {"link", post.link}, {"author", post.author}, {"content", post.content},
        {"published", post.published}, {"enclosures", enclosures}, {"youtube", post.youtube}, {"read", post.read},
        {"starred", post.starred}, {"received", post.received}};
}
FeedPost PostFromJSON(const json& value)
{
    FeedPost post;
    post.id = damaged::Value(value, "id", "");
    post.title = damaged::Value(value, "title", "");
    post.link = damaged::Value(value, "link", "");
    post.author = damaged::Value(value, "author", "");
    post.content = damaged::Value(value, "content", "");
    post.published = damaged::Value(value, "published", int64_t(0));
    post.youtube = damaged::Value(value, "youtube", "");
    if (!ValidYouTubeID(post.youtube)) post.youtube = YouTubeVideoID(post.link);
    post.read = damaged::Value(value, "read", false);
    post.starred = damaged::Value(value, "starred", false);
    post.received = damaged::Value(value, "received", int64_t(0));
    if (value.contains("enclosures") && value["enclosures"].is_array())
        for (const auto& enclosure : value["enclosures"])
            if (enclosure.is_object())
                post.enclosures.push_back({damaged::Value(enclosure, "url", ""), damaged::Value(enclosure, "type", ""), damaged::Value(enclosure, "length", uint64_t(0))});
    return post;
}
}

std::string XmlNode::LocalName() const
{
    const auto colon = name.find(':');
    return colon == std::string::npos ? name : name.substr(colon + 1);
}
const XmlNode* XmlNode::Child(std::string_view localName) const
{
    for (const auto& child : children)
        if (child.LocalName() == localName) return &child;
    return nullptr;
}
std::vector<const XmlNode*> XmlNode::Children(std::string_view localName) const
{
    std::vector<const XmlNode*> result;
    for (const auto& child : children)
        if (child.LocalName() == localName) result.push_back(&child);
    return result;
}
std::string XmlNode::Attribute(const std::string& attribute) const
{
    auto found = attributes.find(attribute);
    return found == attributes.end() ? std::string() : found->second;
}
std::string XmlNode::AllText() const
{
    std::string result = text;
    for (const auto& child : children) result += child.AllText();
    return result;
}
std::string XmlNode::InnerXML() const
{
    // The element's own text comes before its children's here, which is
    // where it stands in the documents feeds have (a div around paragraphs).
    std::string result = EscapeHTML(text);
    for (const auto& child : children) {
        result += "<" + child.LocalName();
        for (const auto& [key, value] : child.attributes)
            if (!key.starts_with("xmlns")) result += " " + key + "=\"" + EscapeHTML(value, true) + "\"";
        result += ">" + child.InnerXML() + "</" + child.LocalName() + ">";
    }
    return result;
}
std::optional<XmlNode> ParseXML(std::string_view text) { return XmlParser(text).Parse(); }

std::optional<ParsedFeed> ParseFeed(std::string_view body, const std::string& baseURL)
{
    const auto start = body.find_first_not_of(" \t\r\n\xEF\xBB\xBF");
    if (start == std::string_view::npos) return {};
    if (body[start] == '{') return ParseJSONFeed(body, baseURL);
    const auto root = ParseXML(body);
    if (!root) return {};
    const auto name = root->LocalName();
    if (name == "rss") return ParseRSS(*root, baseURL, false);
    if (name == "RDF") return ParseRSS(*root, baseURL, true);
    if (name == "feed") return ParseAtom(*root, baseURL);
    return {};
}

int64_t ParseFeedDate(std::string_view input)
{
    std::string text = Trim(input);
    if (text.empty()) return 0;
    auto days = [](int year, int month, int day) {
        // Days since 1970-01-01 (proleptic Gregorian).
        year -= month <= 2;
        const int era = (year >= 0 ? year : year - 399) / 400;
        const int yoe = year - era * 400;
        const int doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
        const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        return int64_t(era) * 146097 + doe - 719468;
    };
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
    // RFC 3339: 2026-12-03T10:00:00.123+01:00
    if (text.size() >= 10 && std::isdigit(static_cast<unsigned char>(text[0])) && text[4] == '-') {
        if (std::sscanf(text.c_str(), "%4d-%2d-%2d", &year, &month, &day) != 3) return 0;
        size_t pos = 10;
        if (pos < text.size() && (text[pos] == 'T' || text[pos] == 't' || text[pos] == ' ')) {
            if (std::sscanf(text.c_str() + pos + 1, "%2d:%2d", &hour, &minute) != 2) return 0;
            pos += 6;
            if (pos < text.size() && text[pos] == ':') { std::sscanf(text.c_str() + pos + 1, "%2d", &second); pos += 3; }
            while (pos < text.size() && (text[pos] == '.' || std::isdigit(static_cast<unsigned char>(text[pos])))) ++pos;
        }
        int offset = 0;
        if (pos < text.size() && (text[pos] == '+' || text[pos] == '-')) {
            int h = 0, m = 0;
            if (std::sscanf(text.c_str() + pos + 1, "%2d:%2d", &h, &m) >= 1 || std::sscanf(text.c_str() + pos + 1, "%2d%2d", &h, &m) >= 1)
                offset = (text[pos] == '+' ? 1 : -1) * (h * 3600 + m * 60);
        }
        if (month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59 || second > 60) return 0;
        return days(year, month, day) * 86400 + hour * 3600 + minute * 60 + second - offset;
    }
    // RFC 822: [Tue, ]03 Dec 2026 10:00[:00] +0000|GMT|EST...
    if (auto comma = text.find(','); comma != std::string::npos && comma < 10) text = Trim(text.substr(comma + 1));
    char monthName[16] = {}, zone[16] = {};
    const int fields = std::sscanf(text.c_str(), "%d %15s %d %d:%d:%d %15s", &day, monthName, &year, &hour, &minute, &second, zone);
    if (fields < 3) return 0;
    if (fields == 5 || (fields < 6 && text.find(':') != std::string::npos)) {
        // No seconds: "10:00 GMT".
        second = 0;
        std::sscanf(text.c_str(), "%d %15s %d %d:%d %15s", &day, monthName, &year, &hour, &minute, zone);
    }
    static const char* months[] = {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"};
    const auto name = Lower(std::string(monthName).substr(0, 3));
    for (int i = 0; i < 12; ++i) if (name == months[i]) month = i + 1;
    if (!month || day < 1 || day > 31 || year < 0 || year > 9999 || hour < 0 || hour > 23 || minute < 0 || minute > 59
        || second < 0 || second > 60) return 0;
    if (year < 100) year += year < 70 ? 2000 : 1900;
    int offset = 0;
    const std::string z = zone;
    if ((z[0] == '+' || z[0] == '-') && z.size() >= 5) {
        const int value = std::atoi(z.substr(1, 4).c_str());
        offset = (z[0] == '+' ? 1 : -1) * ((value / 100) * 3600 + (value % 100) * 60);
    } else {
        static const std::map<std::string, int> zones {{"EST", -5}, {"EDT", -4}, {"CST", -6}, {"CDT", -5}, {"MST", -7},
            {"MDT", -6}, {"PST", -8}, {"PDT", -7}};
        if (auto found = zones.find(z); found != zones.end()) offset = found->second * 3600;
    }
    return days(year, month, day) * 86400 + hour * 3600 + minute * 60 + second - offset;
}

std::string FeedPlainText(std::string_view html)
{
    std::string text;
    bool inTag = false;
    for (char c : html) {
        if (c == '<') { inTag = true; text += ' '; }
        else if (c == '>' && inTag) inTag = false;
        else if (!inTag) text += c;
    }
    text = DecodeEntities(text);
    std::string out;
    bool space = false;
    for (char c : text) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') space = true;
        else {
            if (space && !out.empty()) out += ' ';
            space = false;
            out += c;
        }
    }
    // A no-break space at the ends.
    while (out.starts_with("\xC2\xA0")) out.erase(0, 2);
    while (out.ends_with("\xC2\xA0")) out.erase(out.size() - 2);
    return out;
}

std::string YouTubeVideoID(const std::string& url)
{
    for (const char* prefix : {"https://www.youtube.com/watch?v=", "https://youtube.com/watch?v=", "https://m.youtube.com/watch?v=",
             "https://youtu.be/", "https://www.youtube.com/shorts/", "https://www.youtube.com/embed/"})
        if (url.starts_with(prefix)) {
            const auto id = url.substr(std::string_view(prefix).size(), 11);
            if (ValidYouTubeID(id)) return id;
        }
    return {};
}

std::string SanitizeFeedHTML(std::string_view html, const std::string& baseURL, bool images)
{
    static const std::set<std::string> allowed {"a", "abbr", "b", "blockquote", "br", "caption", "cite", "code", "dd", "del",
        "details", "div", "dl", "dt", "em", "figcaption", "figure", "h1", "h2", "h3", "h4", "h5", "h6", "hr", "i", "img",
        "ins", "kbd", "li", "mark", "ol", "p", "pre", "q", "s", "small", "span", "strong", "sub", "summary", "sup",
        "table", "tbody", "td", "tfoot", "th", "thead", "time", "tr", "u", "ul", "picture", "audio", "video", "source"};
    // Dropped with everything inside.
    static const std::set<std::string> dropped {"script", "style", "iframe", "frame", "frameset", "object", "embed", "noscript",
        "template", "form", "svg", "math", "head", "title", "textarea", "select", "button", "canvas", "applet", "base",
        "link", "meta", "input"};
    static const std::set<std::string> voids {"br", "hr", "img", "source", "wbr", "input", "meta", "link", "base"};
    auto safeURL = [&](const std::string& value) {
        const auto url = ResolveURL(baseURL, DecodeEntities(Trim(value)));
        return url.starts_with("http://") || url.starts_with("https://") ? url : std::string();
    };
    std::string out;
    std::vector<std::string> open;
    size_t pos = 0;
    while (pos < html.size()) {
        const auto lt = html.find('<', pos);
        // Text: re-escaped (entities kept as they are).
        auto text = html.substr(pos, lt == std::string_view::npos ? std::string_view::npos : lt - pos);
        for (char c : text) {
            if (c == '<') out += "&lt;";
            else if (c == '>') out += "&gt;";
            else out += c;
        }
        if (lt == std::string_view::npos) break;
        pos = lt;
        if (html.compare(pos, 4, "<!--") == 0) {
            const auto end = html.find("-->", pos + 4);
            pos = end == std::string_view::npos ? html.size() : end + 3;
            continue;
        }
        if (html.compare(pos, 9, "<![CDATA[") == 0) {
            const auto end = html.find("]]>", pos + 9);
            const auto inner = html.substr(pos + 9, (end == std::string_view::npos ? html.size() : end) - pos - 9);
            out += EscapeHTML(inner);
            pos = end == std::string_view::npos ? html.size() : end + 3;
            continue;
        }
        // The tag, with quoted attribute values that may hold '>'.
        size_t end = pos + 1;
        char quote = 0;
        for (; end < html.size(); ++end) {
            const char c = html[end];
            if (quote) { if (c == quote) quote = 0; }
            else if (c == '"' || c == '\'') quote = c;
            else if (c == '>') break;
        }
        if (end >= html.size()) { out += "&lt;"; ++pos; continue; }
        std::string_view tag = html.substr(pos + 1, end - pos - 1);
        pos = end + 1;
        const bool closing = !tag.empty() && tag[0] == '/';
        if (closing) tag.remove_prefix(1);
        if (tag.empty() || !std::isalpha(static_cast<unsigned char>(tag[0]))) {
            // "</ a>", "<!x>" and "<?x>" are bogus comments to HTML parsers.
            if (closing || (!tag.empty() && (tag[0] == '!' || tag[0] == '?'))) continue;
            out += "&lt;" + EscapeHTML(tag) + "&gt;";
            continue;
        }
        const auto nameEnd = tag.find_first_of(" \t\r\n/");
        const auto name = Lower(std::string(tag.substr(0, nameEnd)));
        if (dropped.contains(name)) {
            if (closing || voids.contains(name) || tag.ends_with('/')) continue;
            // Skip to its end tag.
            const auto lower = Lower(std::string(html.substr(pos)));
            const auto close = lower.find("</" + name);
            if (close == std::string::npos) { pos = html.size(); continue; }
            const auto closeEnd = html.find('>', pos + close);
            pos = closeEnd == std::string_view::npos ? html.size() : closeEnd + 1;
            continue;
        }
        if (!allowed.contains(name)) continue;
        if (closing) {
            auto found = std::find(open.rbegin(), open.rend(), name);
            if (found == open.rend()) continue;
            while (!open.empty()) {
                const auto last = open.back();
                open.pop_back();
                out += "</" + last + ">";
                if (last == name) break;
            }
            continue;
        }
        // The attributes.
        std::map<std::string, std::string> attributes;
        if (nameEnd != std::string_view::npos) {
            auto rest = tag.substr(nameEnd);
            size_t i = 0;
            while (i < rest.size()) {
                while (i < rest.size() && (std::isspace(static_cast<unsigned char>(rest[i])) || rest[i] == '/')) ++i;
                const auto keyStart = i;
                while (i < rest.size() && !std::isspace(static_cast<unsigned char>(rest[i])) && rest[i] != '=' && rest[i] != '/') ++i;
                const auto key = Lower(std::string(rest.substr(keyStart, i - keyStart)));
                while (i < rest.size() && std::isspace(static_cast<unsigned char>(rest[i]))) ++i;
                std::string value;
                if (i < rest.size() && rest[i] == '=') {
                    ++i;
                    while (i < rest.size() && std::isspace(static_cast<unsigned char>(rest[i]))) ++i;
                    if (i < rest.size() && (rest[i] == '"' || rest[i] == '\'')) {
                        const char q = rest[i];
                        const auto close = rest.find(q, i + 1);
                        value = std::string(rest.substr(i + 1, (close == std::string_view::npos ? rest.size() : close) - i - 1));
                        i = close == std::string_view::npos ? rest.size() : close + 1;
                    } else {
                        const auto start = i;
                        while (i < rest.size() && !std::isspace(static_cast<unsigned char>(rest[i]))) ++i;
                        value = std::string(rest.substr(start, i - start));
                    }
                }
                if (!key.empty()) attributes.emplace(key, value);
                if (keyStart == i) ++i;
            }
        }
        auto attribute = [&](const char* key) {
            auto found = attributes.find(key);
            return found == attributes.end() ? std::string() : found->second;
        };
        auto number = [&](const char* key) {
            const auto value = attribute(key);
            return !value.empty() && std::all_of(value.begin(), value.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })
                && value.size() < 6 ? value : std::string();
        };
        std::string element = "<" + name;
        if (name == "a") {
            const auto href = safeURL(attribute("href"));
            if (!href.empty()) element += " href=\"" + EscapeHTML(href, true) + "\" target=\"_blank\" rel=\"noopener noreferrer\"";
            if (const auto title = attribute("title"); !title.empty()) element += " title=\"" + EscapeHTML(DecodeEntities(title), true) + "\"";
        } else if (name == "img") {
            auto source = safeURL(attribute("src"));
            if (source.empty()) source = safeURL(attribute("data-src"));
            const auto width = number("width"), height = number("height");
            // Tracking pixels.
            if (source.empty() || (!width.empty() && std::stoi(width) <= 2) || (!height.empty() && std::stoi(height) <= 2)) continue;
            const auto alt = DecodeEntities(attribute("alt"));
            if (!images) {
                out += "<a href=\"" + EscapeHTML(source, true) + "\" target=\"_blank\" rel=\"noopener noreferrer\">[Image"
                    + (alt.empty() ? std::string() : ": " + EscapeHTML(alt)) + "]</a>";
                continue;
            }
            element += " src=\"" + EscapeHTML(source, true) + "\" loading=\"lazy\" referrerpolicy=\"no-referrer\"";
            if (!alt.empty()) element += " alt=\"" + EscapeHTML(alt, true) + "\"";
            // Comics keep their joke there.
            if (const auto title = DecodeEntities(attribute("title")); !title.empty())
                element += " title=\"" + EscapeHTML(title, true) + "\"";
            if (!width.empty()) element += " width=\"" + width + "\"";
            if (!height.empty()) element += " height=\"" + height + "\"";
        } else if (name == "audio" || name == "video" || name == "source") {
            const auto source = safeURL(attribute("src"));
            if (!source.empty()) element += " src=\"" + EscapeHTML(source, true) + "\"";
            if (name != "source") element += " controls preload=\"none\"";
            if (name == "source" && !attribute("type").empty()) element += " type=\"" + EscapeHTML(attribute("type"), true) + "\"";
        } else if (name == "td" || name == "th") {
            for (const char* key : {"colspan", "rowspan"})
                if (const auto value = number(key); !value.empty()) element += std::string(" ") + key + "=\"" + value + "\"";
        } else if (name == "ol") {
            if (const auto value = number("start"); !value.empty()) element += " start=\"" + value + "\"";
        } else if (name == "time") {
            if (const auto value = attribute("datetime"); !value.empty()) element += " datetime=\"" + EscapeHTML(DecodeEntities(value), true) + "\"";
        }
        element += ">";
        out += element;
        if (!voids.contains(name)) {
            if (open.size() >= 64) { out += "</" + name + ">"; continue; }
            open.push_back(name);
        }
    }
    while (!open.empty()) { out += "</" + open.back() + ">"; open.pop_back(); }
    return out;
}

std::vector<OpmlFeed> ParseOPML(std::string_view body)
{
    std::vector<OpmlFeed> feeds;
    const auto root = ParseXML(body);
    if (!root || root->LocalName() != "opml") return feeds;
    const auto* bodyNode = root->Child("body");
    if (!bodyNode) return feeds;
    std::function<void(const XmlNode&, const std::string&)> walk = [&](const XmlNode& node, const std::string& folder) {
        for (const auto* outline : node.Children("outline")) {
            if (feeds.size() >= 5000) return;
            const auto url = outline->Attribute("xmlUrl");
            auto title = outline->Attribute("title");
            if (title.empty()) title = outline->Attribute("text");
            if (!url.empty()) {
                if (url.starts_with("http://") || url.starts_with("https://"))
                    feeds.push_back({FeedPlainText(title), url, outline->Attribute("htmlUrl"), folder});
            } else walk(*outline, folder.empty() ? FeedPlainText(title) : folder + "/" + FeedPlainText(title));
        }
    };
    walk(*bodyNode, "");
    return feeds;
}

std::string ExportOPML(const std::vector<FeedSubscription>& feeds)
{
    std::map<std::string, std::vector<const FeedSubscription*>> folders;
    for (const auto& feed : feeds) folders[feed.folder].push_back(&feed);
    std::string out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<opml version=\"2.0\">\n<head><title>Summit feeds</title></head>\n<body>\n";
    auto outline = [](const FeedSubscription& feed, const char* indent) {
        return std::string(indent) + "<outline type=\"rss\" text=\"" + EscapeHTML(feed.title, true) + "\" title=\""
            + EscapeHTML(feed.title, true) + "\" xmlUrl=\"" + EscapeHTML(feed.url, true) + "\""
            + (feed.siteURL.empty() ? "" : " htmlUrl=\"" + EscapeHTML(feed.siteURL, true) + "\"") + "/>\n";
    };
    for (const auto& [folder, list] : folders) {
        if (folder.empty()) {
            for (const auto* feed : list) out += outline(*feed, " ");
            continue;
        }
        out += " <outline text=\"" + EscapeHTML(folder, true) + "\">\n";
        for (const auto* feed : list) out += outline(*feed, "  ");
        out += " </outline>\n";
    }
    return out + "</body>\n</opml>\n";
}

int64_t NextFeedCheck(const FeedSubscription& feed, bool succeeded, int64_t now)
{
    if (feed.interval <= 0) return 0;
    constexpr int64_t day = 24 * 3600;
    int64_t wait = int64_t(feed.interval) * 60;
    if (succeeded) {
        // A feed's own ttl or max-age, up to a day.
        wait = std::max({wait, std::min<int64_t>(int64_t(feed.ttl) * 60, day), std::min<int64_t>(feed.maxAge, day)});
    } else {
        // Back off: twice as long after each failure in a row.
        wait = std::min<int64_t>(std::max<int64_t>(wait, 5 * 60) << std::min(feed.failures, 8), day);
    }
    // Less often while Energy Saver saves (#626).
    return now + energy::BackgroundInterval(wait);
}

std::string FeedID(const std::string& url) { return HashHex(url); }

std::shared_ptr<FeedStore> FeedStore::Open(const std::filesystem::path& directory)
{
    static std::mutex lock;
    static std::map<std::string, std::weak_ptr<FeedStore>> stores;
    std::lock_guard guard(lock);
    auto& slot = stores[directory.string()];
    if (auto store = slot.lock()) return store;
    auto store = std::make_shared<FeedStore>(directory);
    slot = store;
    return store;
}

FeedStore::FeedStore(std::filesystem::path directory) : fDirectory(std::move(directory)) { Load(); }

void FeedStore::Load()
{
    const auto read = damaged::Read(fDirectory / "feeds.json");
    fUnreadable = read.unreadable;
    const auto& data = read.value;
    if (!data.is_object() || !data.contains("feeds") || !data["feeds"].is_array()) return;
    for (const auto& item : data["feeds"]) {
        if (!item.is_object()) continue;
        FeedSubscription feed;
        feed.id = damaged::Value(item, "id", "");
        feed.url = damaged::Value(item, "url", "");
        if (feed.id.empty() || !(feed.url.starts_with("http://") || feed.url.starts_with("https://"))) continue;
        feed.title = damaged::Value(item, "title", "");
        feed.siteURL = damaged::Value(item, "siteURL", "");
        feed.folder = damaged::Value(item, "folder", "");
        feed.interval = std::clamp(damaged::Value(item, "interval", 60), 0, 7 * 24 * 60);
        feed.notify = damaged::Value(item, "notify", false);
        feed.etag = damaged::Value(item, "etag", "");
        feed.lastModified = damaged::Value(item, "lastModified", "");
        feed.error = damaged::Value(item, "error", "");
        feed.lastChecked = damaged::Value(item, "lastChecked", int64_t(0));
        feed.lastSuccess = damaged::Value(item, "lastSuccess", int64_t(0));
        feed.nextCheck = damaged::Value(item, "nextCheck", int64_t(0));
        feed.failures = damaged::Value(item, "failures", 0);
        feed.ttl = damaged::Value(item, "ttl", 0);
        feed.maxAge = damaged::Value(item, "maxAge", 0);
        fFeeds.push_back(std::move(feed));
    }
}

std::vector<FeedPost>& FeedStore::PostsOf(const std::string& id) const
{
    auto found = fPosts.find(id);
    if (found != fPosts.end()) return found->second;
    auto& list = fPosts[id];
    const auto posts = json::parse(ReadFile(fDirectory / ("posts-" + id + ".json")), nullptr, false);
    if (posts.is_array())
        for (const auto& post : posts)
            if (post.is_object() && list.size() < kPostLimit * 2) list.push_back(PostFromJSON(post));
    return list;
}

bool FeedStore::SaveFeeds() const
{
    if (fUnreadable) return false;
    json feeds = json::array();
    for (const auto& feed : fFeeds)
        feeds.push_back({{"id", feed.id}, {"url", feed.url}, {"title", feed.title}, {"siteURL", feed.siteURL},
            {"folder", feed.folder}, {"interval", feed.interval}, {"notify", feed.notify}, {"etag", feed.etag},
            {"lastModified", feed.lastModified}, {"error", feed.error}, {"lastChecked", feed.lastChecked},
            {"lastSuccess", feed.lastSuccess}, {"nextCheck", feed.nextCheck}, {"failures", feed.failures},
            {"ttl", feed.ttl}, {"maxAge", feed.maxAge}});
    return WriteFile(fDirectory / "feeds.json", json({{"version", 1}, {"feeds", feeds}}).dump(1, ' ', false, json::error_handler_t::replace));
}

bool FeedStore::SavePosts(const std::string& id) const
{
    json posts = json::array();
    for (const auto& post : PostsOf(id)) posts.push_back(PostJSON(post));
    return WriteFile(fDirectory / ("posts-" + id + ".json"), posts.dump(-1, ' ', false, json::error_handler_t::replace));
}

std::vector<FeedSubscription> FeedStore::Feeds() const
{
    std::lock_guard lock(fMutex);
    return fFeeds;
}
std::optional<FeedSubscription> FeedStore::Find(const std::string& id) const
{
    std::lock_guard lock(fMutex);
    for (const auto& feed : fFeeds) if (feed.id == id) return feed;
    return {};
}
std::optional<FeedSubscription> FeedStore::FindURL(const std::string& url) const
{
    std::lock_guard lock(fMutex);
    for (const auto& feed : fFeeds) if (feed.url == url) return feed;
    return {};
}
std::string FeedStore::Follow(const std::string& url, const std::string& title, const std::string& siteURL,
    const std::string& folder, int interval)
{
    if (!(url.starts_with("http://") || url.starts_with("https://")) || url.size() > 2048) return {};
    std::lock_guard lock(fMutex);
    for (const auto& feed : fFeeds) if (feed.url == url) return feed.id;
    if (fFeeds.size() >= 2000) return {};
    FeedSubscription feed;
    feed.id = FeedID(url);
    feed.url = url;
    feed.title = title.empty() ? url : Shorter(title, 300);
    feed.siteURL = siteURL;
    feed.folder = Shorter(folder, 200);
    feed.interval = std::clamp(interval, 0, 7 * 24 * 60);
    fFeeds.push_back(feed);
    SaveFeeds();
    return feed.id;
}
bool FeedStore::Unfollow(const std::string& id)
{
    std::lock_guard lock(fMutex);
    const auto before = fFeeds.size();
    std::erase_if(fFeeds, [&](const FeedSubscription& feed) { return feed.id == id; });
    if (fFeeds.size() == before) return false;
    fPosts.erase(id);
    std::error_code error;
    std::filesystem::remove(fDirectory / ("posts-" + id + ".json"), error);
    SaveFeeds();
    return true;
}
bool FeedStore::Update(const std::string& id, const std::function<void(FeedSubscription&)>& change)
{
    std::lock_guard lock(fMutex);
    for (auto& feed : fFeeds) {
        if (feed.id != id) continue;
        const auto before = feed;
        change(feed);
        feed.id = before.id;
        if (feed == before) return false;
        SaveFeeds();
        return true;
    }
    return false;
}
std::vector<FeedPost> FeedStore::Merge(const std::string& id, ParsedFeed parsed, int64_t now)
{
    std::lock_guard lock(fMutex);
    auto feed = std::find_if(fFeeds.begin(), fFeeds.end(), [&](const FeedSubscription& item) { return item.id == id; });
    if (feed == fFeeds.end()) return {};
    if ((feed->title.empty() || feed->title == feed->url) && !parsed.title.empty()) feed->title = parsed.title;
    if (feed->siteURL.empty()) feed->siteURL = parsed.link;
    feed->ttl = parsed.ttl;
    auto& posts = PostsOf(id);
    std::map<std::string, size_t> index;
    for (size_t i = 0; i < posts.size(); ++i) index[posts[i].id] = i;
    std::vector<FeedPost> added;
    for (auto& post : parsed.posts) {
        if (auto found = index.find(post.id); found != index.end()) {
            auto& existing = posts[found->second];
            post.read = existing.read;
            post.starred = existing.starred;
            post.received = existing.received;
            if (!post.published) post.published = existing.published;
            existing = std::move(post);
            continue;
        }
        post.received = now;
        index[post.id] = posts.size();
        added.push_back(post);
        posts.push_back(std::move(post));
    }
    // Newest first; posts without a date by when they arrived.
    auto when = [](const FeedPost& post) { return post.published ? post.published : post.received; };
    std::stable_sort(posts.begin(), posts.end(), [&](const FeedPost& a, const FeedPost& b) { return when(a) > when(b); });
    // Over the limit: the oldest unstarred go.
    size_t kept = 0;
    std::erase_if(posts, [&](const FeedPost& post) { return !post.starred && ++kept > kPostLimit; });
    std::stable_sort(added.begin(), added.end(), [&](const FeedPost& a, const FeedPost& b) { return when(a) > when(b); });
    std::erase_if(added, [&](const FeedPost& post) {
        return std::none_of(posts.begin(), posts.end(), [&](const FeedPost& kept) { return kept.id == post.id; });
    });
    SaveFeeds();
    SavePosts(id);
    return added;
}
std::vector<FeedPost> FeedStore::Posts(const std::string& id) const
{
    std::lock_guard lock(fMutex);
    if (std::none_of(fFeeds.begin(), fFeeds.end(), [&](const FeedSubscription& feed) { return feed.id == id; })) return {};
    return PostsOf(id);
}
size_t FeedStore::Unread(const std::string& id) const
{
    std::lock_guard lock(fMutex);
    if (std::none_of(fFeeds.begin(), fFeeds.end(), [&](const FeedSubscription& feed) { return feed.id == id; })) return 0;
    const auto& posts = PostsOf(id);
    return std::count_if(posts.begin(), posts.end(), [](const FeedPost& post) { return !post.read; });
}
bool FeedStore::SetRead(const std::string& feed, const std::string& post, bool read)
{
    std::lock_guard lock(fMutex);
    if (std::none_of(fFeeds.begin(), fFeeds.end(), [&](const FeedSubscription& item) { return item.id == feed; })) return false;
    for (auto& item : PostsOf(feed))
        if (item.id == post && item.read != read) { item.read = read; SavePosts(feed); return true; }
    return false;
}
bool FeedStore::SetStarred(const std::string& feed, const std::string& post, bool starred)
{
    std::lock_guard lock(fMutex);
    if (std::none_of(fFeeds.begin(), fFeeds.end(), [&](const FeedSubscription& item) { return item.id == feed; })) return false;
    for (auto& item : PostsOf(feed))
        if (item.id == post && item.starred != starred) { item.starred = starred; SavePosts(feed); return true; }
    return false;
}
bool FeedStore::MarkAllRead(const std::string& feed)
{
    std::lock_guard lock(fMutex);
    bool changed = false;
    for (const auto& subscription : fFeeds) {
        if (!feed.empty() && subscription.id != feed) continue;
        bool any = false;
        for (auto& post : PostsOf(subscription.id)) if (!post.read) { post.read = true; any = true; }
        if (any) { SavePosts(subscription.id); changed = true; }
    }
    return changed;
}
std::vector<FeedSubscription> FeedStore::Due(int64_t now) const
{
    std::lock_guard lock(fMutex);
    std::vector<FeedSubscription> due;
    for (const auto& feed : fFeeds)
        if (feed.interval > 0 && (feed.nextCheck == 0 || feed.nextCheck <= now)) due.push_back(feed);
    return due;
}
}
