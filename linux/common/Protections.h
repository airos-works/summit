// Summit for Linux: the privacy protections air/OS and Android have, on the
// WPE engine (#483): the built-in ad and tracker blocker (#318, shared
// core/ContentBlockerService over the engine's webkit_summit_content_blocker_*,
// as Android's ContentBlockerJni.cpp), fingerprinting protection (#322, #323:
// webkit_summit_fingerprinting_*), and link tracking protection (#324, #326:
// core/LinkPrivacy's rules applied to the tabs' navigations).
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

private:
    Browser& fBrowser;
    std::shared_ptr<summit::linkprivacy::Rules> fRules;
    bool fStarted = false;
};

} // namespace summit::desktop
