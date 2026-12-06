// Summit for Linux: the privacy protections air/OS and Android have, on the
// WPE engine (#483): the built-in ad and tracker blocker (#318, shared
// core/ContentBlockerService over the engine's webkit_summit_content_blocker_*,
// as Android's ContentBlockerJni.cpp), fingerprinting protection (#322, #323:
// webkit_summit_fingerprinting_*), and link tracking protection (#324, #326:
// core/LinkPrivacy's rules applied to the tabs' navigations, Brave's lists
// updated weekly as air/OS's LinkPrivacyService does).
#pragma once

#include <wpe/webkit.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace summit::linkprivacy {
class Rules;
}

namespace summit::desktop {

class Browser;

// A file of resources/ built into Summit ("content-blocker/easylist.txt"),
// or "" when there is none.
std::string_view BuiltInResource(std::string_view path);

class Protections {
public:
    explicit Protections(Browser&);
    ~Protections();

    // Once, before the first page: the lists compiled at an earlier start
    // apply, and the updater starts (its first check waits a while).
    void start(const std::filesystem::path& directory);
    // A network session was made: its fingerprinting choices.
    void sessionCreated(WebKitNetworkSession*);
    // Preferences changed: the blocker's level and fingerprinting protection
    // for the pages loaded from now on.
    void apply();
    // Whether the engine has the blocker (false: Preferences says so).
    bool blockerAvailable() const;

    // A tab's navigation to url from the page at source ("" for none): where
    // it should go instead (a tracking redirector skipped, tracking
    // parameters removed), or nullopt to let it go.
    std::optional<std::string> filterNavigation(const std::string& url, const std::string& source, bool isPrivate) const;
    // Copy Clean Link.
    std::string cleanForSharing(const std::string& url) const;
    // A site's shield choices changed (or were forgotten): the engine gets
    // them for its next pages.
    void siteChanged(const std::string& site);
    // A tab's page was made: click-to-load placeholders for the embedded
    // players and posts the "summit-embeds" list stops (#469).
    void pageCreated(WebKitWebView*);

private:
    void loadLinkRules();
    void scheduleLinkListUpdate(unsigned seconds);
    void updateLinkLists();
    static void embedsMessage(WebKitUserContentManager*, JSCValue*, WebKitScriptMessageReply*, gpointer self);
    static void protectionEvent(guint64 page, const char* kind, const char* url, const char* list, const char* type, const char* cname,
        const char* pageURL, gpointer self);

    Browser& fBrowser;
    std::shared_ptr<summit::linkprivacy::Rules> fRules;
    std::filesystem::path fLinkListDirectory;
    guint fLinkListSource = 0;
    bool fStarted = false;
};

} // namespace summit::desktop
