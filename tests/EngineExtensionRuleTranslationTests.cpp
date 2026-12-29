// The rules an extension gives (declarativeNetRequest) against what the engine
// makes of them, on several sites: a rule may allow less than it says where
// that cannot be expressed, never more. The translator is the engine's own;
// the list it writes is read here the way WebCore applies it.
#include "config.h"
#include "WebExtensionDeclarativeNetRequestRulesHaiku.h"

#include <cstdio>
#include <map>
#include <regex>
#include <set>
#include <string>
#include <wtf/MainThread.h>
#include <wtf/Threading.h>
#include <wtf/text/CString.h>

using namespace WebKit;
using Rules = std::vector<std::string>;

namespace {

int failures;

void check(bool ok, const std::string& what, const std::string& got = { })
{
    printf("%s %s%s%s\n", ok ? "ok  " : "FAIL", what.c_str(), ok || got.empty() ? "" : ": ", ok ? "" : got.c_str());
    failures += !ok;
}

std::string text(const String& string)
{
    auto utf8 = makeUTF8CString(string);
    return { reinterpret_cast<const char*>(utf8.data()), utf8.length() };
}

struct Load {
    std::string top, frame, request;
    std::string type { "script" };
    std::string method { "get" };
    bool childFrame { false };
};

bool matches(const JSON::Array& patterns, const std::string& url, bool caseSensitive)
{
    for (auto& pattern : patterns) {
        auto flags = std::regex::ECMAScript | (caseSensitive ? std::regex::flag_type { } : std::regex::icase);
        if (std::regex_search(url, std::regex(text(String(pattern->asString())), flags)))
            return true;
    }
    return false;
}

bool names(const JSON::Array& array, const std::string& value)
{
    for (auto& item : array) {
        if (text(String(item->asString())) == value)
            return true;
    }
    return false;
}

std::string site(const std::string& url)
{
    std::smatch found;
    std::regex_search(url, found, std::regex("([^./]+\\.[^./:]+)[:/]"));
    return found[1];
}

// Whether a trigger matches. What this does not know fails the test: a new
// condition must be looked at here too.
bool applies(const JSON::Object& trigger, const Load& load)
{
    bool result = true;
    for (auto& entry : trigger) {
        auto key = text(String(entry.key.get()));
        if (key == "url-filter-is-case-sensitive")
            continue;
        if (key == "url-filter") {
            Ref all = JSON::Array::create();
            all->pushString(entry.value->asString());
            if (RefPtr more = trigger.getArray("url-filter-alternatives"_s)) {
                for (auto& pattern : *more)
                    all->pushString(pattern->asString());
            }
            auto subject = load.request;
            if (text(String(entry.value->asString())).starts_with("^~d:")) {
                std::smatch parts;
                if (!std::regex_search(subject, parts, std::regex("^[^:]+://(?:[^/?#@]*@)?([^:/?#@]+)")))
                    return false;
                auto host = parts[1].str();
                subject = "~d:" + std::string(host.rbegin(), host.rend()) + ".";
            }
            result &= matches(all, subject, trigger.getBoolean("url-filter-is-case-sensitive"_s).value_or(false));
        } else if (key == "url-filter-alternatives")
            continue;
        else if (key == "resource-type")
            result &= names(*entry.value->asArray(), load.type);
        else if (key == "request-method")
            result &= text(String(entry.value->asString())) == load.method;
        else if (key == "load-type")
            result &= names(*entry.value->asArray(), site(load.request) == site(load.frame) ? "first-party" : "third-party");
        else if (key == "load-context")
            result &= names(*entry.value->asArray(), load.childFrame ? "child-frame" : "top-frame");
        else if (key == "url-conditions") {
            std::set<std::string> seen;
            for (auto& value : *entry.value->asArray()) {
                RefPtr group = value->asObject();
                auto type = text(group->getString("type"_s));
                // WebCore refuses the whole list then.
                if (!seen.insert(type).second)
                    check(false, "no kind of address condition twice", type);
                auto dash = type.find('-');
                auto where = type.substr(dash + 1);
                auto& url = where == "top-url" ? load.top : where == "frame-url" ? load.frame : load.request;
                bool found = matches(*group->getArray("urls"_s), url, group->getBoolean("case-sensitive"_s).value_or(false));
                result &= type.starts_with("if-") ? found : !found;
            }
        } else
            check(false, "a condition this test knows", key);
    }
    return result;
}

std::expected<WebExtensionDeclarativeNetRequestTranslationHaiku, String> translate(const Rules& rules, std::optional<double> tab = std::nullopt)
{
    std::string json = "[";
    for (auto& rule : rules)
        json += (json.size() > 1 ? "," : "") + rule;
    RefPtr value = JSON::Value::parseJSON(String::fromUTF8((json + "]").c_str()));
    RELEASE_ASSERT(value && value->asArray());
    Vector<WebExtensionDeclarativeNetRequestRulesetHaiku> rulesets;
    rulesets.append({ "_session"_s, *value->asArray() });
    return translateDeclarativeNetRequestRulesHaiku(rulesets, { }, false, std::nullopt, tab);
}

bool goesThrough(const JSON::Array& list, const Load& load)
{
    bool blocked = false;
    for (auto& value : list) {
        RefPtr item = value->asObject();
        if (!applies(*item->getObject("trigger"_s), load))
            continue;
        auto action = text(item->getObject("action"_s)->getString("type"_s));
        if (action == "ignore-following-rules")
            break;
        blocked |= action == "block";
    }
    return !blocked;
}

const std::map<std::string, std::string> sites {
    { "site", "http://site.test:8080/page/1" },
    { "sub", "http://sub.site.test:8080/page/1" },
    { "evil", "http://site.test.evil.test:8080/page/1" },
    { "my", "http://mysite.test:8080/page/1" },
    { "other", "http://page.test:8080/page/1" },
};
const std::string one = "http://one.test:8080/s/1";
const std::string two = "http://two.test:8080/s/1";

std::string rule(int id, double priority, const std::string& type, const std::string& condition)
{
    return "{\"id\":" + std::to_string(id) + ",\"priority\":" + std::to_string(static_cast<int>(priority)) + ",\"action\":{\"type\":\"" + type + "\"},\"condition\":{" + condition + "}}";
}
std::string block(const std::string& host, int id, int priority = 1)
{
    return rule(id, priority, "block", "\"urlFilter\":\"||" + host + ".test^\",\"resourceTypes\":[\"script\"]");
}
std::string allowAll(const std::string& condition, int priority = 2000000, const std::string& type = "main_frame")
{
    return rule(9000, priority, "allowAllRequests", "\"resourceTypes\":[\"" + type + "\"]" + (condition.empty() ? "" : "," + condition));
}
std::string allow(const std::string& condition) { return rule(9000, 2000000, "allow", condition); }

// What gets through on each site: "site:12 sub:2".
void sitesAllowing(const std::string& what, Rules rules, const std::string& want, std::optional<double> tab = std::nullopt)
{
    rules.push_back(block("one", 1));
    rules.push_back(block("two", 2));
    auto translation = translate(rules, tab);
    if (!translation) {
        check(false, what, text(translation.error()));
        return;
    }
    RefPtr value = JSON::Value::parseJSON(translation->json);
    std::string got;
    for (auto name : { "site", "sub", "evil", "my", "other" }) {
        auto& page = sites.at(name);
        std::string through;
        if (goesThrough(*value->asArray(), { page, page, one }))
            through += '1';
        if (goesThrough(*value->asArray(), { page, page, two }))
            through += '2';
        if (!through.empty())
            got += (got.empty() ? "" : " ") + std::string(name) + ":" + through;
    }
    check(got == want, what + ": " + (want.empty() ? "nowhere" : want), got.empty() ? "nowhere" : got);
}

void testAllowAllRequests()
{
    const std::string site = "\"requestDomains\":[\"site.test\"]";
    const std::string everywhere = "site:12 sub:12 evil:12 my:12 other:12";
    sitesAllowing("no such rule", { }, "");
    sitesAllowing("no condition", { allowAll("") }, everywhere);
    sitesAllowing("requestDomains", { allowAll(site) }, "site:12 sub:12");
    sitesAllowing("excludedRequestDomains", { allowAll("\"excludedRequestDomains\":[\"site.test\"]") }, "evil:12 my:12 other:12");
    sitesAllowing("requestDomains and excludedRequestDomains", { allowAll(site + ",\"excludedRequestDomains\":[\"sub.site.test\"]") }, "site:12");
    sitesAllowing("urlFilter", { allowAll("\"urlFilter\":\"||site.test^\"") }, "site:12 sub:12");
    sitesAllowing("urlFilter and excludedRequestDomains", { allowAll("\"urlFilter\":\"||site.test^\",\"excludedRequestDomains\":[\"sub.site.test\"]") }, "site:12");
    sitesAllowing("regexFilter", { allowAll("\"regexFilter\":\"^http://site[.]test:\"") }, "site:12");
    // Not to be told from the document's address: less than the rule says.
    sitesAllowing("urlFilter and requestDomains", { allowAll("\"urlFilter\":\"page\"," + site) }, "");
    sitesAllowing("initiatorDomains", { allowAll("\"initiatorDomains\":[\"page.test\"]") }, "");
    sitesAllowing("domains", { allowAll("\"domains\":[\"page.test\"]") }, "");
    sitesAllowing("initiatorDomains and requestDomains", { allowAll("\"initiatorDomains\":[\"page.test\"]," + site) }, "");
    sitesAllowing("excludedInitiatorDomains", { allowAll("\"excludedInitiatorDomains\":[\"page.test\"]") }, "");
    sitesAllowing("excludedDomains", { allowAll("\"excludedDomains\":[\"page.test\"]") }, "");
    sitesAllowing("domainType", { allowAll("\"domainType\":\"thirdParty\"") }, "");
    sitesAllowing("requestMethods", { allowAll("\"requestMethods\":[\"post\"]") }, "");
    sitesAllowing("excludedRequestMethods", { allowAll("\"excludedRequestMethods\":[\"get\"]") }, "");
    // Priorities.
    sitesAllowing("a block above it", { allowAll(site), block("one", 9001, 2000001) }, "site:2 sub:2");
    sitesAllowing("a block as high", { allowAll(site), block("one", 9001, 2000000) }, "site:12 sub:12");
    sitesAllowing("below a block", { allowAll("", 1), block("one", 9001, 5) }, "site:2 sub:2 evil:2 my:2 other:2");
    // Frames only: not the page itself.
    sitesAllowing("sub_frame", { allowAll(site, 2000000, "sub_frame") }, "");
    sitesAllowing("sub_frame, requestMethods", { allowAll("\"requestMethods\":[\"post\"]", 2000000, "sub_frame") }, "");
    check(!translate({ allowAll("\"responseHeaders\":[{\"header\":\"x\"}]") }), "response headers are refused");
    check(!translate({ allowAll("\"unheardOf\":true") }), "an unknown condition is refused");
}

void testFrames()
{
    auto& site = sites.at("site");
    auto& other = sites.at("other");
    auto through = [](const std::string& rule, const Load& load) {
        auto translation = translate({ rule, block("one", 1) });
        return translation && goesThrough(*JSON::Value::parseJSON(translation->json)->asArray(), load);
    };
    auto page = allowAll("\"requestDomains\":[\"site.test\"]");
    check(through(page, { site, other, one, "script", "get", true }), "a frame of another site in the page is allowed as the page is");
    check(!through(page, { other, site, one, "script", "get", true }), "a frame of the site in another page is not");
    auto frame = allowAll("\"requestDomains\":[\"site.test\"]", 2000000, "sub_frame");
    check(through(frame, { other, site, one, "script", "get", true }), "sub_frame: a frame of the site is allowed");
    check(!through(frame, { site, other, one, "script", "get", true }), "sub_frame: another frame in a page of the site is not");
}

void testAllow()
{
    sitesAllowing("allow, initiatorDomains", { allow("\"requestDomains\":[\"one.test\"],\"initiatorDomains\":[\"site.test\"]") }, "site:1 sub:1");
    sitesAllowing("allow, excludedInitiatorDomains", { allow("\"requestDomains\":[\"one.test\"],\"excludedInitiatorDomains\":[\"site.test\"]") }, "evil:1 my:1 other:1");
    sitesAllowing("allow, requestMethods", { allow("\"requestDomains\":[\"one.test\"],\"requestMethods\":[\"post\"]") }, "");
    sitesAllowing("allow, a domain that only looks like it", { allow("\"requestDomains\":[\"ne.test\"]") }, "");
}

void testHostGroups()
{
    auto json = "[" + block("one", 1) + "," + block("two", 2) + ","
        + block("three", 3, 2) + "," + rule(4, 1, "allow", "\"urlFilter\":\"||safe.one.test^\"") + "]";
    RefPtr value = JSON::Value::parseJSON(String::fromUTF8(json.c_str()));
    Vector<WebExtensionDeclarativeNetRequestRulesetHaiku> lists;
    lists.append({ "static"_s, *value->asArray(), true });
    auto merged = translateDeclarativeNetRequestRulesHaiku(lists);
    check(merged && merged->ruleCount == 4 && merged->identifiers.get("static"_s).size() == 4, "grouped rules retain their IDs and count");
    if (!merged)
        return;
    auto output = JSON::Value::parseJSON(merged->json)->asArray();
    check(output->length() == 5, "only equivalent block rules share actions");
    check(!merged->json.contains("url-filter-is-case-sensitive"_s), "default case matching costs no output bytes");
    for (auto& url : { one, two, std::string("https://sub.two.test:8888/a"), std::string("https://user@sub.one.test/") })
        check(!goesThrough(*output, { one, one, url }), "host group blocks " + url);
    for (auto url : { "https://safe.one.test/", "https://one.test.invalid/", "https://nottwo.test/", "https://two.test@else.test/", "https://one.test./", "https://else.test/two.test/" })
        check(goesThrough(*output, { one, one, url }), std::string("host group allows ") + url);
    auto reports = translateDeclarativeNetRequestRulesHaiku(lists, { }, true);
    check(reports && JSON::Value::parseJSON(reports->json)->asArray()->length() == 5, "feedback keeps equivalent hosts grouped");
    if (reports) {
        auto actions = JSON::Value::parseJSON(reports->json)->asArray();
        unsigned groups = 0;
        for (auto& action : *actions) {
            auto item = action->asObject();
            auto id = item->getValue("_identifier"_s);
            if (!id || id->asDouble() != 0)
                continue;
            ++groups;
            auto matched = [&](StringView host) {
                double identifier = 0;
                String ruleset = item->getString("_rulesetIdentifier"_s);
                return resolveHostRuleHaiku(host, identifier, ruleset) && ruleset == "static"_s ? identifier : 0;
            };
            check(matched("one.test"_s) == 1, "report the first host");
            check(matched("sub.TWO.test"_s) == 2, "report the original rule for a subdomain");
            check(!matched("nottwo.test"_s), "a host suffix must start at a label boundary");
        }
        check(groups == 1, "only the shared block action needs a group report");
    }
    check(!translateDeclarativeNetRequestRulesHaiku(lists, { 3 }), "grouping does not bypass the rule limit");
}

void testLargeHostReports()
{
    // Enabling feedback used to expand the whole list again (#1276).
    std::string json = "[";
    for (int id = 1; id <= 4097; ++id) {
        if (id > 1)
            json += ",";
        json += block("host" + std::to_string(id), id);
    }
    json += "]";
    auto rules = JSON::Value::parseJSON(String::fromUTF8(json.c_str()))->asArray();
    Vector<WebExtensionDeclarativeNetRequestRulesetHaiku> lists;
    lists.append({ "large"_s, *rules, true, { 4096 } });
    auto extra = JSON::Value::parseJSON(String::fromUTF8(("[" + block("other", 1) + "]").c_str()))->asArray();
    lists.append({ "extra"_s, *extra, true });
    auto reports = translateDeclarativeNetRequestRulesHaiku(lists, { 5000, 512 * 1024 }, true);
    check(reports && reports->ruleCount == 4097, "a large list with reports fits the translation budget");
    if (!reports)
        return;
    auto actions = JSON::Value::parseJSON(reports->json)->asArray();
    check(actions->length() == 66, "reports have bounded groups of 128 hosts and a separate ruleset");
    unsigned last = 0;
    for (auto& action : *actions) {
        auto item = action->asObject();
        auto id = item->getValue("_identifier"_s);
        if (!id)
            continue;
        double identifier = id->asDouble().value_or(-1);
        String ruleset = item->getString("_rulesetIdentifier"_s);
        if (identifier) {
            check(identifier == 1 && ruleset == "extra"_s, "ordinary reports retain the ruleset and ID");
            continue;
        }
        check(!resolveHostRuleHaiku("host4096.test"_s, identifier, ruleset), "disabled host is absent");
        if (resolveHostRuleHaiku("host4097.test"_s, identifier, ruleset) && identifier == 4097 && ruleset == "large"_s)
            ++last;
    }
    check(last == 1, "the last rule in the last group reports once");
}

void testTabs()
{
    auto named = allowAll("\"requestDomains\":[\"site.test\"],\"tabIds\":[7]");
    sitesAllowing("tabIds: other tabs", { named }, "");
    sitesAllowing("tabIds: that tab", { named }, "site:12 sub:12", 7);
    auto none = allow("\"initiatorDomains\":[\"site.test\"],\"tabIds\":[-1]");
    sitesAllowing("requests of no tab: in a tab", { none }, "");
    sitesAllowing("requests of no tab", { none }, "site:12 sub:12", -1);
}

} // namespace

int main()
{
    WTF::initializeMainThread();
    testAllowAllRequests();
    testFrames();
    testAllow();
    testTabs();
    testHostGroups();
    testLargeHostReports();
    printf("%d failures\n", failures);
    return !!failures;
}
