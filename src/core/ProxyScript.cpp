#include "ProxyScript.h"
#include "Wording.h"

namespace summit::network {

// Without a name and password, and not longer than a page can show.
static std::string Shown(std::string_view address)
{
    std::string text(address);
    if (const auto slashes = text.find("://"); slashes != std::string::npos) {
        const auto end = text.find_first_of("/?#", slashes + 3);
        const auto at = text.rfind('@', end == std::string::npos ? end : end - 1);
        if (at != std::string::npos && at > slashes) text.erase(slashes + 3, at - slashes - 2);
    }
    if (text.size() > 200) {
        size_t cut = 200;
        while (cut && (static_cast<unsigned char>(text[cut]) & 0xc0) == 0x80) --cut;
        text = text.substr(0, cut) + "…";
    }
    return text;
}

ProxyScriptPage ProxyScriptProblem(ProxyScriptFrom from, ProxyScriptFault fault, const std::string& name, std::string_view address)
{
    std::string script = "The proxy script ";
    switch (from) {
    case ProxyScriptFrom::System: script += "of " + (name.empty() ? std::string("the system’s settings") : name); break;
    case ProxyScriptFrom::Preferences: script += "set in Summit’s " SUMMIT_SETTINGS; break;
    case ProxyScriptFrom::Extension: script += name.empty() ? std::string("of an extension") : "of the extension “" + name + "”"; break;
    }
    const std::string shown = Shown(address), where = shown.empty() ? "" : ": " + shown;
    ProxyScriptPage page;
    page.title = "The proxy script could not be loaded";
    page.tryAgain = "Try Again";
    page.without = "Load Without the Proxy";
    const std::string until = "“" + page.without + "” goes to the sites directly, until the network changes or Summit quits.";
    if (fault == ProxyScriptFault::NotAScript) {
        page.paragraphs.push_back(script + " could not be used, as the answer is not a script" + where + ". Nothing was sent.");
        page.paragraphs.push_back("This network may want you to sign in first. " + until);
    } else if (fault == ProxyScriptFault::NoAnswer) {
        page.title = "The proxy script does not work for this site";
        page.paragraphs.push_back(script + " failed when Summit asked it for this site" + where + ". Nothing was sent.");
        page.paragraphs.push_back("Whoever looks after the script can correct it. " + until);
    } else {
        page.paragraphs.push_back(script + " could not be loaded" + where + ". Nothing was sent.");
        page.paragraphs.push_back("Such a script can often be reached only in the network it belongs to, an office’s for example. " + until);
    }
    return page;
}

bool LooksLikeProxyScript(std::string_view text)
{
    const auto start = text.find_first_not_of(" \t\r\n\xef\xbb\xbf");
    return start != std::string_view::npos && text[start] != '<' && text.find("FindProxyForURL") != std::string_view::npos;
}

std::string GuardedProxyScriptAnswer(const std::string& copy)
{
    return "http://" + copy + ".invalid:9";
}

std::string GuardedProxyScript(const std::string& text, const std::string& copy)
{
    return text + R"(
;(function (script) {
    FindProxyForURL = function (url, host) {
        if (host === "proxy-script.invalid") return "PROXY )" + copy + R"(.invalid:9";
        try {
            var answer = script(url, host);
            return answer === null || answer === undefined || answer === "" ? "DIRECT" : String(answer);
        } catch (error) {
            return "PROXY 127.0.0.1:9";
        }
    };
})(FindProxyForURL);
)";
}

bool ProxyScriptChoice::Use(std::string_view script)
{
    if (script == fScript) return false;
    *this = {};
    fScript = script;
    return true;
}

bool ProxyScriptChoice::Loaded(bool usable)
{
    const bool stopped = Stops();
    fAnswered = true;
    fUsable = usable;
    // It is there: the way around it has no reason any more.
    if (usable) fWithout = false;
    return stopped != Stops();
}

void ProxyScriptChoice::NetworkChanged()
{
    fUsable = fAnswered = fWithout = fFetched = false;
}

void ProxyScriptChoice::LoadWithout(bool noAnswer)
{
    if (!fScript.empty() && (noAnswer || !fUsable)) fWithout = true;
}

bool ProxyScriptChoice::FetchNow(int64_t now, bool byPerson)
{
    if (fScript.empty() || (fUsable && !byPerson) || (fFetched && !byPerson && now - fLastFetch < kFetchInterval)) return false;
    fFetched = true;
    fLastFetch = now;
    return true;
}

} // namespace summit::network
