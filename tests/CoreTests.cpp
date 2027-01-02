#include "core/Address.h"
#include "core/AutoFill.h"
#include "core/UserAgent.h"
#include "core/Profile.h"
#include "core/SyncTabs.h"
#include "core/ProfileWriter.h"
#include "core/Favicon.h"
#include "core/PrintPaper.h"
#include "core/Spelling.h"
#include "core/InternalPages.h"
#include "core/Zoom.h"
#include "core/TabSelection.h"
#include "core/TabFreezing.h"
#include "core/LinkPreview.h"
#include "core/Suggest.h"
#include "core/DownloadText.h"
#include "core/DownloadHistory.h"
#include "core/FormHistory.h"
#include "core/LoadError.h"
#include "core/FileLock.h"
#include "core/ProfileLock.h"
#include "core/BrowserProfiles.h"
#include "core/PageProtections.h"
#include "core/ExtensionPrivacy.h"
#include "core/ContainerRules.h"
#include <algorithm>
#include <iterator>
#include <map>
#include <set>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <sys/stat.h>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include <thread>
#include "TestPosix.h"

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::cerr << __FILE__ << ':' << __LINE__ << ": " #x "\n"; } } while (0)

int main()
{
    // Container website rules (#635): the longest host match wins.
    {
        std::vector<summit::ContainerRule> rules;
        CHECK(summit::SetContainerRule(rules, "https://www.Facebook.com/login", 2) && rules.size() == 1 && rules[0].host == "facebook.com");
        CHECK(!summit::SetContainerRule(rules, "facebook.com", 2));
        CHECK(summit::SetContainerRule(rules, "business.facebook.com", 3));
        CHECK(!summit::SetContainerRule(rules, "not a host", 3) && !summit::SetContainerRule(rules, "", 1));
        CHECK(summit::ContainerForHost(rules, "facebook.com") == 2u && summit::ContainerForHost(rules, "m.facebook.com") == 2u);
        CHECK(summit::ContainerForHost(rules, "https://business.facebook.com/x?y") == 3u
            && summit::ContainerForHost(rules, "ads.business.facebook.com") == 3u);
        CHECK(!summit::ContainerForHost(rules, "notfacebook.com") && !summit::ContainerForHost(rules, "facebook.com.evil.example")
            && !summit::ContainerForHost(rules, "example.com"));
        CHECK(summit::ContainerRuleSite("https://m.facebook.com/home") == "facebook.com" && summit::ContainerRuleSite("about:blank").empty()
            && summit::ContainerRuleSite("https://news.bbc.co.uk/") == "bbc.co.uk");
        CHECK(summit::ContainerRuleHosts(rules, 2) == std::vector<std::string> { "facebook.com" });
        CHECK(summit::SetContainerRule(rules, "work.example", 5) && summit::PruneContainerRules(rules, { 2, 3 }) == 1 && rules.size() == 2);
        CHECK(summit::SetContainerRule(rules, "facebook.com", 0) && !summit::ContainerForHost(rules, "www.facebook.com"));
        CHECK(summit::SetContainerRule(rules, "facebook.com", 2));
        // A navigation moves once: into the rule's container, never out of
        // a tab a rule opened by a redirect or a page moving on by itself.
        using Action = summit::ContainerRoute::Action;
        summit::ContainerNavigation navigation { .url = "https://www.facebook.com/", .userStarted = true };
        auto route = summit::RouteContainerNavigation(rules, navigation);
        CHECK(route.action == Action::Move && route.container == 2);
        navigation.tabContainer = 2;
        CHECK(summit::RouteContainerNavigation(rules, navigation).action == Action::Stay);
        navigation = { .url = "https://business.facebook.com/", .tabContainer = 2, .redirect = true, .userStarted = true, .routed = true };
        CHECK(summit::RouteContainerNavigation(rules, navigation).action == Action::Stay);
        navigation.redirect = false;
        navigation.userStarted = false;
        CHECK(summit::RouteContainerNavigation(rules, navigation).action == Action::Stay);
        // Its first load (the browser's) stays too; once the user navigates
        // in it, the front end no longer calls it routed.
        navigation.userStarted = true;
        CHECK(summit::RouteContainerNavigation(rules, navigation).action == Action::Stay);
        navigation.routed = false;
        CHECK(summit::RouteContainerNavigation(rules, navigation).action == Action::Move);
        navigation = { .url = "https://www.facebook.com/", .redirect = true };
        CHECK(summit::RouteContainerNavigation(rules, navigation).action == Action::Move);
        navigation = { .url = "https://www.facebook.com/login", .formSubmission = true, .userStarted = true };
        route = summit::RouteContainerNavigation(rules, navigation);
        CHECK(route.action == Action::NotMoved && route.container == 2);
        navigation = { .url = "https://example.com/", .tabContainer = 3, .userStarted = true };
        CHECK(summit::RouteContainerNavigation(rules, navigation).action == Action::Stay);
        navigation = { .url = "https://facebook.com/", .userStarted = true, .privateTab = true };
        CHECK(summit::RouteContainerNavigation(rules, navigation).action == Action::Stay);
        navigation = { .url = "ftp://facebook.com/", .userStarted = true };
        CHECK(summit::RouteContainerNavigation(rules, navigation).action == Action::Stay);
        // Saved and read back with the profile.
        summit::Profile profile;
        profile.containerRules = rules;
        profile.temporaryContainers = { 7, 9 };
        profile.newTabContainer = summit::kNewTabsTemporary;
        std::string error;
        auto read = summit::Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error);
        CHECK(read.containerRules == rules && read.temporaryContainers == profile.temporaryContainers && read.newTabContainer == summit::kNewTabsTemporary);
        // A damaged rule is left out, not the profile.
        auto damaged = nlohmann::json::parse(profile.Serialize());
        damaged["containerRules"].push_back({{"host", 5}, {"container", 2}});
        damaged["containerRules"].push_back({{"container", 2}});
        error.clear();
        read = summit::Profile::FromJSON(damaged, error);
        CHECK(error.empty() && read.containerRules == rules);
    }
    // Temporary containers (#634): two-word names, a colour that is not the
    // grey of no container, and the ones nothing holds any more.
    {
        std::set<std::string> names;
        for (uint32_t random = 0; random < 2000; random += 7) {
            const auto name = summit::TemporaryContainerName(random);
            CHECK(std::count(name.begin(), name.end(), ' ') == 1 && name.size() >= 7);
            names.insert(name);
            CHECK(summit::TemporaryContainerColor(random) != "toolbar" && !summit::TemporaryContainerColor(random).empty());
        }
        CHECK(names.size() > 100);
        const std::vector<std::set<uint32_t>> held { { 5 }, { 6, 1 } };
        CHECK((summit::UnusedTemporaryContainers({ 5, 6, 7, 8 }, held, { { 8, 100 } }, 105, 10) == std::vector<uint32_t> { 7 }));
        CHECK((summit::UnusedTemporaryContainers({ 5, 6, 7, 8 }, held, { { 8, 100 } }, 111, 10) == std::vector<uint32_t> { 7, 8 }));
        CHECK(summit::UnusedTemporaryContainers({ 5 }, held, { }, 0, 10).empty());
    }
    // Compatibility mode (#628): shields down, the default user agent, web
    // fonts allowed and extensions off; the site's own choices come back.
    {
        summit::SiteShieldChoices choices;
        CHECK(summit::ApplyShieldChange(choices, "user-agent", 4) && summit::ApplyShieldChange(choices, "web-fonts", 1)
            && summit::ApplyShieldChange(choices, "content-blocker", 2));
        auto policy = [](const summit::SiteShieldChoices& choices, const std::string& name) {
            for (const auto& [each, value] : summit::ShieldSitePolicies(choices))
                if (each == name) return value;
            return -2;
        };
        CHECK(policy(choices, "extensions") == -1 && policy(choices, "content-blocker") == 2);
        CHECK(summit::ApplyShieldChange(choices, "compatibility", 1) && choices.shields.compatibility);
        CHECK(policy(choices, "extensions") == 0 && policy(choices, "content-blocker") == 0 && policy(choices, "cross-site-cookies") == 1
            && policy(choices, "fingerprinting") == 0);
        CHECK(choices.shields.UserAgentChoice().empty() && choices.shields.WebFontsChoice() == "allow");
        summit::Profile profile;
        CHECK(profile.SetShieldChoices("www.example.com", choices));
        CHECK(profile.CompatibilitySites() == std::set<std::string> { "example.com" } && profile.BlockerSitesOff().count("example.com")
            && profile.WebFontsFor("example.com") == "allow" && profile.WebFontSites().at("example.com") == "allow");
        std::string error;
        auto read = summit::Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error);
        CHECK(read.ShieldChoices("example.com").shields.compatibility);
        CHECK(summit::ApplyShieldChange(choices, "compatibility", -1) && !choices.shields.compatibility);
        CHECK(choices.shields.UserAgentChoice() == "mobile" && choices.shields.WebFontsChoice() == "third-party"
            && policy(choices, "content-blocker") == 2 && policy(choices, "extensions") == -1);
        CHECK(profile.SetShieldChoices("example.com", choices) && profile.CompatibilitySites().empty());
    }
    // Per-site user agent, web fonts and Reader (#639).
    {
        summit::SiteShieldChoices choices;
        CHECK(summit::ApplyShieldChange(choices, "user-agent", 4) && choices.shields.userAgent == "mobile");
        CHECK(summit::ApplyShieldChange(choices, "web-fonts", 1) && choices.shields.webFonts == "third-party");
        CHECK(summit::ApplyShieldChange(choices, "web-fonts", 0) && choices.shields.webFonts == "allow");
        CHECK(summit::ApplyShieldChange(choices, "web-fonts", 2) && choices.shields.webFonts.empty());
        CHECK(summit::ApplyShieldChange(choices, "web-fonts", 1));
        CHECK(summit::ApplyShieldChange(choices, "reader", 1) && choices.shields.readerAlways);
        CHECK(std::string(summit::SiteUserAgent("mobile")) == summit::MobileUserAgent() && !summit::SiteUserAgent("")
                && std::string(summit::SiteUserAgent("safari")).find("Version/") != std::string::npos);
        summit::Profile profile;
        profile.webFonts = "third-party";
        CHECK(profile.SetShieldChoices("www.cnn.com", choices));
        std::string error;
        auto read = summit::Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error);
        const auto again = read.ShieldChoices("cnn.com").shields;
        CHECK(again.userAgent == "mobile" && again.webFonts == "third-party" && again.readerAlways && read.webFonts == "third-party");
        read.webFonts = "allow";
        CHECK(read.WebFontsFor("cnn.com") == "third-party" && read.WebFontsFor("other.example") == "allow");
        CHECK(summit::ApplyShieldChange(choices, "user-agent", -1) && choices.shields.userAgent.empty()
                && summit::ApplyShieldChange(choices, "web-fonts", -1) && choices.shields.webFonts.empty()
                && summit::ApplyShieldChange(choices, "reader", -1) && !choices.shields.readerAlways);
    }

    using namespace summit;
    CHECK(std::string(FindUserAgentPreset("unknown").id) == "default");
    CHECK(std::string(FindUserAgentPreset("").agent).empty());
    std::set<std::string> userAgentIDs;
    for (const auto& preset : UserAgentPresets()) {
        CHECK(userAgentIDs.insert(preset.id).second);
        CHECK(&FindUserAgentPreset(preset.id) == &preset);
        CHECK(std::string(preset.agent).find_first_of("\r\n") == std::string::npos);
        if (std::string(preset.id) == "default") continue;
        const std::string agent = preset.agent, id = preset.id;
        CHECK(agent.rfind("Mozilla/5.0 ", 0) == 0);
        CHECK(agent.find(id.find("windows") != std::string::npos ? "Windows NT" : "Macintosh") != std::string::npos);
        CHECK(agent.find(id.rfind("edge", 0) == 0 ? "Edg/" : id.rfind("firefox", 0) == 0 ? "Firefox/"
            : id.rfind("chrome", 0) == 0 ? "Chrome/" : "Version/") != std::string::npos);
    }
    {
        // Summit's own connections (#625): ids, switches, the master switch
        // and the consent for connections a later schema adds.
        std::set<std::string> ids;
        for (const auto& connection : kOwnConnections) {
            CHECK(ids.insert(connection.id).second);
            CHECK(FindOwnConnection(connection.id) == &connection);
            CHECK(connection.since >= 1 && connection.since <= kOwnConnectionsSchema);
            CHECK(!connection.switchable || std::string(connection.whenOff).size() > 10);
            CHECK(connection.switchable || std::string(connection.control).size() > 3);
        }
        CHECK(kOwnConnectionsSchema == 1);
        // Only Tor windows (#831): what goes by a schedule waits, what is asked for does not.
        CHECK(!ScheduledConnectionsWait());
        SetOnlyTorWindows(true);
        CHECK(ScheduledConnectionsWait() && OwnConnectionAllowed("filter-lists"));
        // Lists and update checks need not wait when they go through Tor.
        CHECK(network::ScheduledUpdatesWait());
        network::SetUpdateCurlHook([](void*) { return true; });
        CHECK(ScheduledConnectionsWait() && !network::ScheduledUpdatesWait());
        network::SetUpdateCurlHook(nullptr);
        SetOnlyTorWindows(false);
        CHECK(!ScheduledConnectionsWait());
        OwnConnectionChoices fresh;
        CHECK(fresh.acceptedSchema == kOwnConnectionsSchema && fresh.enabled && fresh.off.empty());
        CHECK(OwnConnectionAllowed(fresh, "updates") && OwnConnectionAllowed(fresh, "captive-portal"));
        CHECK(!OwnConnectionAllowed(fresh, "no-such-connection"));
        CHECK(PendingOwnConnections(fresh).empty());
        OwnConnectionChoices master = fresh;
        master.enabled = false;
        for (const auto& connection : kOwnConnections)
            CHECK(OwnConnectionAllowed(master, connection.id) == !connection.switchable);
        OwnConnectionChoices one = fresh;
        CHECK(SetOwnConnectionOn(one, "filter-lists", false) && !SetOwnConnectionOn(one, "filter-lists", false));
        CHECK(!OwnConnectionAllowed(one, "filter-lists") && OwnConnectionAllowed(one, "updates"));
        CHECK(!SetOwnConnectionOn(one, "sync", false) && !SetOwnConnectionOn(one, "unknown", false));
        CHECK(SetOwnConnectionOn(one, "filter-lists", true) && OwnConnectionAllowed(one, "filter-lists"));
        // A release that adds a connection: off until answered.
        const std::array table { kOwnConnections[0], OwnConnection { .id = "new", .name = "New thing", .destination = "new.example",
            .when = "daily", .control = "", .whenOff = "nothing new", .hosts = "new.example", .since = 2 } };
        OwnConnectionChoices old = fresh;
        old.acceptedSchema = 1;
        CHECK(OwnConnectionsSchema(table) == 2);
        CHECK(PendingOwnConnections(old, table).size() == 1 && !OwnConnectionAllowed(old, "new", table));
        CHECK(OwnConnectionAllowed(old, "updates", table));
        CHECK(OwnConnectionsNotice(PendingOwnConnections(old, table)).find("new.example for New thing") != std::string::npos);
        OwnConnectionChoices kept = old;
        CHECK(AnswerPendingOwnConnections(kept, false, table));
        CHECK(kept.acceptedSchema == 2 && kept.off.contains("new") && !OwnConnectionAllowed(kept, "new", table));
        CHECK(PendingOwnConnections(kept, table).empty() && !AnswerPendingOwnConnections(kept, true, table));
        OwnConnectionChoices allowed = old;
        allowed.off.insert("new");
        CHECK(AnswerPendingOwnConnections(allowed, true, table));
        CHECK(allowed.acceptedSchema == 2 && !allowed.off.contains("new") && OwnConnectionAllowed(allowed, "new", table));
        // The process-wide gate the senders ask.
        SetOwnConnectionChoices(master);
        CHECK(!OwnConnectionAllowed("updates") && OwnConnectionAllowed("tor"));
        CHECK(OwnConnectionOffText("updates").find("own connections are off") != std::string::npos);
        SetOwnConnectionChoices(one);
        CHECK(OwnConnectionAllowed("updates"));
        SetOwnConnectionChoices(fresh);
        // profile.json: a profile from before #625 accepted schema 1; the
        // choices are written and read back; unknown ids are dropped.
        std::string error;
        auto older = nlohmann::json::parse(Profile().Serialize());
        older.erase("services");
        auto before = Profile::FromJSON(older, error);
        CHECK(error.empty() && before.services.acceptedSchema == 1 && before.services.enabled);
        Profile saved;
        saved.services.enabled = false;
        saved.services.off = { "feeds", "updates" };
        auto document = nlohmann::json::parse(saved.Serialize());
        document["services"]["off"].push_back("bogus");
        auto loaded = Profile::FromJSON(document, error);
        CHECK(error.empty() && loaded.services == saved.services);
    }
    CHECK(FormatByteSize(0) == "0 bytes");
    CHECK(FormatByteSize(1) == "1 byte");
    CHECK(FormatByteSize(1023) == "1023 bytes");
    CHECK(FormatByteSize(1536) == "1.5 KiB");
    CHECK(FormatByteSize(150 * 1024) == "150 KiB");
    CHECK(FormatByteSize(3 * 1024 * 1024 + 104858) == "3.1 MiB");
    CHECK(FormatByteSize(1342177280ull) == "1.25 GiB");
    CHECK(FormatByteProgress(512 * 1024, 15 * 1024 * 1024) == "0.5 of 15.0 MiB");
    CHECK(FormatTimeLeft(4.2) == "5 seconds left");
    CHECK(FormatTimeLeft(0.2) == "1 second left");
    CHECK(FormatTimeLeft(125) == "2 minutes left");
    CHECK(FormatTimeLeft(3599) == "1 hour left");
    CHECK(FormatTimeLeft(3900) == "1 hour 5 minutes left");
    CHECK(FormatTimeLeft(7200) == "2 hours left");
    CHECK(FormatTimeLeft(-1).empty());
    CHECK(DownloadFraction(5, 10) == 0.5 && DownloadFraction(5, -1) == -1 && DownloadFraction(20, 10) == 1);
    CHECK(IsConnectionFailure("CurlErrorDomain", 28) && IsConnectionFailure("CurlErrorDomain", 56) && IsConnectionFailure("CurlErrorDomain", 7));
    CHECK(!IsConnectionFailure("CurlErrorDomain", 23) && !IsConnectionFailure("CurlErrorDomain", 22) && !IsConnectionFailure("HaikuDownload", 28));
    CHECK(DownloadRetryDelay(0) == 2 && DownloadRetryDelay(6) == 120 && DownloadRetryDelay(7) == -1);
    {
        DownloadStatus status;
        CHECK(DownloadStatusText(status) == "Starting…");
        status.received = 3 * 1024 * 1024;
        status.expected = 15 * 1024 * 1024;
        status.rate = 1024 * 1024;
        CHECK(DownloadStatusText(status) == "3.0 of 15.0 MiB — 1.0 MiB/s, 12 seconds left");
        status.expected = -1;
        CHECK(DownloadStatusText(status) == "3.0 MiB — 1.0 MiB/s");
        status.state = DownloadStatus::State::Succeeded;
        status.host = "example.com";
        CHECK(DownloadStatusText(status) == "3.0 MiB — example.com");
        status.missing = true;
        CHECK(DownloadStatusText(status) == "File moved or missing");
        status.state = DownloadStatus::State::Failed;
        status.error = "Connection reset";
        CHECK(DownloadStatusText(status) == "Failed at 3.0 MiB — Connection reset");
        status.expected = 15 * 1024 * 1024;
        CHECK(DownloadStatusText(status) == "Failed at 3.0 of 15.0 MiB — Connection reset");
        status.received = 0;
        CHECK(DownloadStatusText(status) == "Failed — Connection reset");
        status.received = 3 * 1024 * 1024;
        status.reconnecting = true;
        status.expected = 15 * 1024 * 1024;
        CHECK(DownloadStatusText(status) == "Connection lost, reconnecting — 3.0 of 15.0 MiB");
        status.reconnecting = false;
        status.state = DownloadStatus::State::Cancelled;
        CHECK(DownloadStatusText(status) == "Cancelled");
        status = DownloadStatus();
        status.state = DownloadStatus::State::Paused;
        CHECK(DownloadStatusText(status) == "Paused");
        status.received = 400 * 1024 * 1024;
        status.expected = 1000 * 1024 * 1024;
        CHECK(DownloadStatusText(status) == "Paused — 400 of 1000 MiB");
        status.interrupted = true;
        CHECK(DownloadStatusText(status) == "Interrupted — 400 of 1000 MiB");
        status.resumable = false;
        CHECK(DownloadStatusText(status) == "Interrupted — will start over");
        status = DownloadStatus();
        status.restarted = true;
        CHECK(DownloadStatusText(status) == "Starting over…");
        status.received = 1024 * 1024;
        status.expected = 4 * 1024 * 1024;
        CHECK(DownloadStatusText(status) == "Starting over — 1.0 of 4.0 MiB");
    }
    {
        DownloadRecord paused;
        paused.url = "https://cdn.example.com/a.iso?sig=1";
        paused.requestURL = "https://example.com/a.iso";
        paused.path = "/boot/home/Downloads/a.iso";
        paused.filename = "a.iso";
        paused.state = DownloadStatus::State::Paused;
        paused.received = 5000;
        paused.expected = 9000;
        paused.validator = "\"abc\"";
        paused.acceptsRanges = true;
        paused.partial = true;
        paused.started = 1700000000;
        CHECK(paused.CanResume());
        DownloadRecord active = paused;
        active.state = DownloadStatus::State::Active;
        active.partial = false;
        active.requestURL = active.url;
        DownloadRecord done;
        done.url = done.requestURL = "https://example.com/b.zip";
        done.path = "/boot/home/Downloads/b.zip";
        done.state = DownloadStatus::State::Succeeded;
        done.received = 12;
        done.finished = 1700000100;
        DownloadRecord failed = done;
        failed.state = DownloadStatus::State::Failed;
        failed.error = "Transferred a partial file";
        failed.httpsOnly = true;
        failed.container = 6;
        // Windows keeps what has come beside the file's own place.
        failed.partial = true;
        failed.partialFile = "b.zip.download";
        const auto records = DecodeDownloads(EncodeDownloads({paused, active, done, failed}));
        CHECK(records.size() == 4);
        if (records.size() == 4) {
            CHECK(records[0].requestURL == paused.requestURL && records[0].url == paused.url && records[0].path == paused.path
                && records[0].state == DownloadStatus::State::Paused && records[0].received == 5000 && records[0].expected == 9000
                && records[0].validator == "\"abc\"" && records[0].acceptsRanges && records[0].partial && !records[0].interrupted
                && records[0].started == 1700000000);
            // Still active when Summit stopped: a crash. It comes back paused, with its file.
            CHECK(records[1].state == DownloadStatus::State::Paused && records[1].interrupted && records[1].partial
                && records[1].requestURL == records[1].url);
            CHECK(records[2].state == DownloadStatus::State::Succeeded && !records[2].partial && records[2].finished == 1700000100
                && records[2].expected == -1 && !records[2].CanResume());
            CHECK(records[3].state == DownloadStatus::State::Failed && records[3].error == "Transferred a partial file" && records[3].httpsOnly
                && !records[2].httpsOnly && records[3].container == 6 && !records[2].container
                && records[3].partial && records[3].partialFile == "b.zip.download" && records[0].partialFile.empty());
        }
        // A name, never another place.
        for (const char* name : { "../x", "C:\\x", "C:x", ".." }) {
            failed.partialFile = name;
            const auto read = DecodeDownloads(EncodeDownloads({failed}));
            CHECK(read.size() == 1 && read[0].partialFile.empty() && !read[0].partial);
        }
        DownloadRecord unresumable = paused;
        unresumable.acceptsRanges = false;
        CHECK(!unresumable.CanResume());
    {
        CHECK(summit::IsAttachmentDisposition("attachment"));
        CHECK(summit::IsAttachmentDisposition(" ATTACHMENT\t; filename=\"test.txt\""));
        CHECK(!summit::IsAttachmentDisposition("inline; filename=attachment"));
        CHECK(!summit::IsAttachmentDisposition("attachment-extension"));
        CHECK(!summit::IsAttachmentDisposition("attachment\r\nInjected: header"));
        // What a paused download is continued by (#955).
        summit::DownloadAnswer answer { 200, "bytes", "", "\"abc\"", "Mon, 21 Dec 2026 10:00:00 GMT" };
        CHECK(summit::DownloadValidator(answer) == "\"abc\"");
        answer.etag = "W/\"abc\""; // says only that it means the same
        CHECK(summit::DownloadValidator(answer) == answer.lastModified);
        answer.etag = answer.lastModified = "";
        CHECK(summit::DownloadValidator(answer).empty());
        answer.etag = "\"abc\"";
        answer.contentEncoding = "gzip";
        CHECK(summit::DownloadValidator(answer).empty());
        answer.contentEncoding = "";
        answer.acceptRanges = "none";
        CHECK(summit::DownloadValidator(answer).empty());
        answer.status = 206;
        CHECK(summit::DownloadValidator(answer) == "\"abc\"");
    }
        CHECK(DecodeDownloads("").empty() && DecodeDownloads("{\"version\":2,\"downloads\":[]}").empty()
            && DecodeDownloads("[1,2]").empty());
        const auto mixed = DecodeDownloads("{\"version\":1,\"downloads\":[{\"state\":\"bogus\",\"url\":\"x\"},"
            "{\"state\":\"failed\"},{\"state\":\"succeeded\",\"url\":\"https://e.com/f\",\"received\":-5},7]}");
        CHECK(mixed.size() == 1 && mixed[0].received == 0 && mixed[0].url == "https://e.com/f");
    }
    // Page text in Summit's interface, the address field's text, secure
    // origins (#415, #434, #440).
    CHECK(DisplayText("  Hello \t\n world  ", 100) == "Hello world");
    CHECK(DisplayText("pay\xe2\x80\xaelatot\x07", 100) == "paylatot");
    CHECK(DisplayText("abcdefghij", 5) == "abcd\xe2\x80\xa6");
    CHECK(DisplayAddress("https://accounts.google.com@evil.example/a?b@c") == "https://evil.example/a?b@c");
    CHECK(DisplayAddress("https://host/a@b") == "https://host/a@b");
    CHECK(WithoutUserInfo("https://ann:secret@host:81/a@b?c") == "https://host:81/a@b?c");
    CHECK(WithoutUserInfo("https://host/a@b") == "https://host/a@b" && WithoutUserInfo("about:blank") == "about:blank");
    {
        // History never keeps the password of an address.
        Profile visited;
        CHECK(visited.Visit({"https://ann:secret@host/x", "One"}) && visited.Visit({"https://host/x", "Two"}));
        CHECK(visited.history.size() == 1 && visited.history[0].url == "https://host/x" && visited.history[0].visits == 2);
        Profile imported;
        CHECK(imported.ImportHistory({{"https://ann:secret@host/y", "Y", 1700000000}}) == 1);
        CHECK(imported.history[0].url == "https://host/y");
        // One kept by an earlier version is cleaned when the profile is read.
        std::string wrong;
        auto earlier = nlohmann::json::parse(visited.Serialize());
        earlier["history"][0]["url"] = "https://ann:secret@host/x";
        const auto cleaned = Profile::FromJSON(earlier, wrong);
        CHECK(wrong.empty() && cleaned.history.size() == 1 && cleaned.history[0].url == "https://host/x");
        CHECK(visited.RememberTypedRedirect({"https://ann:secret@host/", "https://bob:pw@other.example/", "Other", 1}, 1700000000));
        CHECK(visited.typedRedirects[0].url == "https://host/" && visited.typedRedirects[0].target == "https://other.example/");
        CHECK(visited.Serialize().find("secret") == std::string::npos);
        // So are the copies kept beside it, with the first save.
        {
            const auto folder = std::filesystem::temp_directory_path() / ("summit-clean-" + std::to_string(getpid()));
            const auto file = folder / "profile.json";
            std::filesystem::create_directories(folder);
            const auto text = [&](const char* name) {
                std::ifstream in(folder / name);
                return std::string((std::istreambuf_iterator<char>(in)), {});
            };
            std::ofstream(file) << earlier.dump();
            // A copy has a content of its own, and a setting that this version
            // does not know. Another one is damaged.
            auto older = earlier;
            older["fromTheFuture"] = {{"kept", 1}};
            older["homeURL"] = "https://older.example/";
            older["history"][0]["title"] = older["history"][0]["url"];
            older["typedRedirects"] = {{{"url", "https://ann:secret@host/"}, {"target", "https://bob:secret@other.example/"}}};
            const auto damaged = earlier.dump().substr(0, 200) + " https://ann:secret@host/";
            std::ofstream(folder / "profile.json.1") << older.dump();
            std::ofstream(folder / "profile-backup-2023-11-12.json") << older.dump();
            std::ofstream(folder / "profile-backup-2023-11-11.json") << damaged;
            const auto date = std::filesystem::file_time_type::clock::now() - std::chrono::hours(50);
            std::filesystem::last_write_time(folder / "profile-backup-2023-11-12.json", date);
            auto loaded = Profile::LoadOrRestore(file, 1700000000);
            CHECK(loaded.error.empty() && loaded.profile.history.size() == 1);
            const Profile snapshot = loaded.profile; // as ProfileWriter takes one
            CHECK(snapshot.Save(file, wrong, 1700000000));
            // profile.json.1 is now the file this save replaced.
            earlier["history"][0]["url"] = "https://host/x";
            CHECK(nlohmann::json::parse(text("profile.json.1")) == earlier);
            older["history"][0]["title"] = older["history"][0]["url"] = "https://host/x";
            older["typedRedirects"] = {{{"url", "https://host/"}, {"target", "https://other.example/"}}};
            CHECK(nlohmann::json::parse(text("profile-backup-2023-11-12.json")) == older);
            CHECK(std::chrono::abs(std::filesystem::last_write_time(folder / "profile-backup-2023-11-12.json") - date) < std::chrono::seconds(2));
            CHECK(text("profile-backup-2023-11-11.json") == damaged);
            CHECK(text("profile.json").find("secret") == std::string::npos);
            CHECK(std::distance(std::filesystem::directory_iterator(folder), {}) == 6); // and profile.json.lock
            CHECK(!loaded.profile.cleanCopies->load());
            std::filesystem::remove_all(folder);
        }
        // What a save leaves behind when Summit is killed goes away (#849).
        {
            const auto folder = std::filesystem::temp_directory_path() / ("summit-unfinished-" + std::to_string(getpid()));
            const auto file = folder / "profile.json";
            std::filesystem::create_directories(folder);
            const std::set<std::string> leftovers = {"profile.json.3zN28Y", "profile.json.tmp-aB3dE9", "profile.json.tmp-4242-998877",
                "profile.json.1.tmp-aB3dE9", "profile-backup-2023-11-12.json.Qw3rTy"};
            // Copies of the user's own, and other files' leftovers.
            const std::set<std::string> others = {"profile.json.backup", "profile.json.Broken", "profile.json.SECOND", "profile.json.251223",
                "profile.json.old", "profile.json.3zN28Y7", "profile.json.tmp-", "profile.json.tmp-a b", "other.json.3zN28Y",
                "myprofile.json.3zN28Y", "form-history.json.3zN28Y", "profile-backup-2023-11-12.json"};
            const auto names = [&] {
                std::set<std::string> result;
                for (const auto& entry : std::filesystem::directory_iterator(folder)) result.insert(entry.path().filename().string());
                return result;
            };
            const auto put = [&](const std::string& name, int minutes) {
                std::ofstream(folder / name) << visited.Serialize();
                std::filesystem::permissions(folder / name, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
                std::filesystem::last_write_time(folder / name, std::filesystem::file_time_type::clock::now() - std::chrono::minutes(minutes));
            };
            for (const auto& name : leftovers) put(name, 10);
            for (const auto& name : others) put(name, 10);
            put("profile.json", 10);
            // Of the old name, but no profile, or for others to read.
            std::ofstream(folder / "profile.json.aB1cD2") << "notes";
            std::filesystem::permissions(folder / "profile.json.aB1cD2", std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
            std::filesystem::last_write_time(folder / "profile.json.aB1cD2", std::filesystem::file_time_type::clock::now() - std::chrono::minutes(10));
            put("profile.json.tmp-New123", 1); // perhaps another Summit's, at work
            std::filesystem::create_directory(folder / "profile.json.tmp-folder");
            auto expected = others;
            expected.insert({"profile.json", "profile.json.aB1cD2", "profile.json.tmp-New123", "profile.json.tmp-folder"});
            std::error_code noLink; // Windows may refuse one
            std::filesystem::create_symlink(folder / "other.json.3zN28Y", folder / "profile.json.tmp-link", noLink);
            if (!noLink) expected.insert("profile.json.tmp-link");
            CHECK(Profile::LoadOrRestore(file).error.empty() && names() == expected);
            // Clearing the history takes every one, however new.
            Profile::ScrubBackups(file, [](Profile& profile) { profile.ClearHistory(); });
            expected.erase("profile.json.tmp-New123");
            CHECK(names() == expected);
            // Another file: its own only.
            RemoveUnfinishedFiles(folder / "form-history.json", 0);
            expected.erase("form-history.json.3zN28Y");
            CHECK(names() == expected);
            CHECK(visited.Save(file, wrong) && !names().contains("profile.json.tmp-New123"));
            std::filesystem::remove_all(folder);
        }
        // A save that was cut short after its file was whole is used (#908).
        {
            const auto folder = std::filesystem::temp_directory_path() / ("summit-cut-short-" + std::to_string(getpid()));
            const auto file = folder / "profile.json", previous = folder / "profile.json.1";
            const auto home = [](const char* name) { return "https://" + std::string(name) + ".example/"; };
            const auto with = [&](const char* name) {
                Profile profile = visited;
                profile.homeURL = home(name);
                return profile;
            };
            const auto anew = [&](int saves = 2) {
                std::filesystem::remove_all(folder);
                std::filesystem::create_directories(folder);
                for (int save = 1; save <= saves; ++save) CHECK(with(save == saves ? "saved" : "before").Save(file, wrong));
            };
            // The process's own count goes on from one case to the next.
            const auto count = [&] { return Profile::Load(file, wrong).saves; };
            const auto name = [](uint64_t save, const std::string& data, const char* end = "aB3dE9") {
                uint64_t hash = 0xcbf29ce484222325;
                for (const unsigned char c : data) hash = (hash ^ c) * 0x100000001b3;
                char text[128];
                std::snprintf(text, sizeof text, "profile.json.tmp-%llu-%zu-%016llx-%s", static_cast<unsigned long long>(save), data.size(),
                    static_cast<unsigned long long>(hash), end);
                return std::string(text);
            };
            const auto put = [&](const std::string& leftover, const std::string& data) {
                std::ofstream(folder / leftover, std::ios::binary) << data;
                std::filesystem::permissions(folder / leftover, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
            };
            const auto leave = [&](uint64_t save, const char* page) {
                const auto data = with(page).Serialize(save);
                put(name(save, data), data);
                return folder / name(save, data);
            };
            const auto homeOf = [&](const std::filesystem::path& path) { return Profile::Load(path, wrong).homeURL; };
            const auto kept = [&] { // the saved one, as without a leftover
                const auto load = Profile::LoadOrRestore(file);
                return load.error.empty() && load.writable && load.profile.homeURL == home("saved") && homeOf(file) == home("saved")
                    && homeOf(previous) == home("before");
            };
            // Later than the profile: used, in its place, and saving goes on.
            anew();
            auto saves = count();
            CHECK(saves >= 2 && Profile::Load(previous, wrong).saves == saves - 1);
            auto leftover = leave(saves + 1, "later");
            std::filesystem::last_write_time(leftover, std::filesystem::file_time_type::clock::now() - std::chrono::hours(5));
            auto load = Profile::LoadOrRestore(file);
            CHECK(load.error.empty() && load.restoredFrom.empty() && load.damagedCopy.empty() && load.writable);
            CHECK(load.profile.homeURL == home("later") && load.profile.saves == saves + 1 && load.profile.history.size() == visited.history.size());
            CHECK(homeOf(file) == home("later") && homeOf(previous) == home("saved") && !std::filesystem::exists(leftover));
            CHECK(Profile::DamagedCopies(file).empty());
            CHECK(load.profile.Save(file, wrong) && count() == saves + 2);
            // A profile put together anew counts on.
            CHECK(with("anew").Save(file, wrong) && count() == saves + 3);
            // An older one, however new its file is: also after a clearing.
            for (const int behind : {0, 1}) {
                anew();
                leave(count() - behind, "older");
                CHECK(kept());
            }
            anew();
            leftover = leave(count() + 1, "older");
            Profile::ScrubBackups(file, [](Profile& profile) { profile.ClearHistory(); });
            CHECK(!std::filesystem::exists(leftover));
            auto cleared = with("saved");
            cleared.ClearHistory();
            CHECK(cleared.Save(file, wrong));
            leave(count() - 1, "older");
            load = Profile::LoadOrRestore(file);
            CHECK(load.profile.history.empty() && load.profile.homeURL == home("saved"));
            // Not whole: cut, empty or zero-filled, changed, no profile, or of another count than its name says.
            anew();
            saves = count();
            const auto whole = with("later").Serialize(saves + 1);
            auto changed = whole;
            changed[changed.find("later")] = 'L';
            for (const auto& data : {whole.substr(0, whole.size() / 2), std::string(), std::string(whole.size(), '\0'), changed}) {
                put(name(saves + 1, whole), data);
                CHECK(kept());
            }
            std::filesystem::remove(folder / name(saves + 1, whole));
            for (const auto& data : {std::string("notes"), std::string("{\"version\":1"), with("later").Serialize(saves + 2), with("later").Serialize()}) {
                put(name(saves + 1, data), data);
                CHECK(kept());
                std::filesystem::remove(folder / name(saves + 1, data));
            }
            // A newer version's, and too large.
            auto newer = nlohmann::json::parse(whole);
            newer["version"] = 2;
            put(name(saves + 1, newer.dump()), newer.dump());
            CHECK(kept());
            const std::string large = "profile.json.tmp-" + std::to_string(saves + 1) + "-67108865-0000000000000000-aB3dE9";
            put(large, "{}");
            std::filesystem::resize_file(folder / large, 67108865);
            CHECK(kept());
            // An older Summit's names, and a link.
            anew();
            saves = count();
            put("profile.json.tmp-aB3dE9", whole);
            put("profile.json.tmp-4242-998877", whole);
            put("profile.json.3zN28Y", whole);
            CHECK(kept());
            const auto later = with("later").Serialize(saves + 1);
            put("elsewhere.json", later);
            std::error_code noLink;
            std::filesystem::create_symlink(folder / "elsewhere.json", folder / name(saves + 1, later), noLink);
            CHECK(kept());
            // An older Summit has saved since: it writes no count.
            anew();
            saves = count();
            leave(saves + 1, "older");
            auto uncounted = nlohmann::json::parse(with("saved").Serialize());
            CHECK(!uncounted.contains("saves"));
            std::ofstream(file) << uncounted.dump();
            CHECK(kept());
            // Several: the newest that is whole.
            anew();
            saves = count();
            leave(saves + 1, "older");
            leave(saves + 3, "later");
            leave(saves + 2, "older");
            const auto cut = with("cut").Serialize(saves + 4);
            put(name(saves + 4, cut), cut.substr(1));
            load = Profile::LoadOrRestore(file);
            CHECK(load.profile.homeURL == home("later") && load.profile.saves == saves + 3);
            load = Profile::LoadOrRestore(file); // and again: none of the others
            CHECK(load.profile.homeURL == home("later") && homeOf(previous) == home("saved"));
            // Another Summit saves the profile now.
            anew();
            leftover = leave(count() + 1, "later");
            {
                const int other = file::Open(folder / "profile.json.lock");
                CHECK(other >= 0 && !file::Lock(other, false));
                const auto start = std::chrono::steady_clock::now();
                CHECK(kept() && std::filesystem::exists(leftover));
                CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5)); // it does not hang
#ifndef _WIN32
                CHECK(fcntl(other, F_GETFD) & FD_CLOEXEC); // no page process keeps the lock
#endif
                file::Close(other);
            }
            CHECK(Profile::LoadOrRestore(file).profile.homeURL == home("later"));
#ifndef _WIN32
            // A read-only folder, or no room: as without the lock and the leftover.
            if (geteuid()) {
                anew();
                std::filesystem::remove(folder / "profile.json.lock");
                leftover = leave(count() + 1, "later");
                std::filesystem::permissions(folder, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);
                std::string failure;
                CHECK(kept() && std::filesystem::exists(leftover) && !with("later").Save(file, failure) && failure == std::strerror(EACCES));
                CHECK(kept() && !std::filesystem::exists(folder / "profile.json.lock"));
                std::filesystem::permissions(folder, std::filesystem::perms::owner_all);
                CHECK(Profile::LoadOrRestore(file).profile.homeURL == home("later") && with("later").Save(file, wrong));
            }
#ifndef __HAIKU__ // no limit for a file's size there
            {
                anew();
                const auto files = [&] { return std::distance(std::filesystem::directory_iterator(folder), {}); };
                const auto before = files();
                struct rlimit limit, small;
                CHECK(!getrlimit(RLIMIT_FSIZE, &limit));
                small = limit;
                small.rlim_cur = 100;
                const auto old = std::signal(SIGXFSZ, SIG_IGN);
                CHECK(!setrlimit(RLIMIT_FSIZE, &small));
                std::string failure;
                const bool written = with("later").Save(file, failure);
                CHECK(!setrlimit(RLIMIT_FSIZE, &limit));
                std::signal(SIGXFSZ, old);
                CHECK(!written && failure == std::strerror(EFBIG) && kept() && files() == before);
                CHECK(with("later").Save(file, wrong) && homeOf(file) == home("later"));
            }
#endif
#endif
            // The profile is gone (cut short between the two renames) or
            // damaged: later than the copy, which stays.
            for (const bool damaged : {false, true}) {
                anew();
                leave(count() + 1, "later");
                if (damaged) std::ofstream(file, std::ios::binary) << std::string(4096, '\0');
                else std::filesystem::remove(file);
                load = Profile::LoadOrRestore(file);
                CHECK(load.error.empty() && load.restoredFrom.empty() && load.writable && load.profile.homeURL == home("later"));
                CHECK(homeOf(file) == home("later") && homeOf(previous) == home("before") && load.damagedCopy.empty() != damaged);
            }
#ifndef _WIN32
            // Ended after each step of a save: the start has the new profile
            // as soon as its file is whole, and the one before it until then.
            {
                static int left;
                int step = 0;
                for (bool ended = true; ended; ++step) {
                    anew();
                    const auto child = fork();
                    CHECK(child >= 0);
                    if (!child) {
                        left = step;
                        gWriteStepForTests = [] {
                            if (!left--) _exit(7);
                        };
                        std::string failure;
                        _exit(with("later").Save(file, failure) ? 0 : 1);
                    }
                    int status = 0;
                    CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) && (WEXITSTATUS(status) == 7 || !WEXITSTATUS(status)));
                    ended = WEXITSTATUS(status) == 7;
                    const bool whole = step > 0;
                    CHECK(step != 3 || !std::filesystem::exists(file)); // between the two renames
                    for (int start = 0; start < 2; ++start) {
                        load = Profile::LoadOrRestore(file);
                        CHECK(load.error.empty() && load.writable && load.restoredFrom.empty() && load.damagedCopy.empty());
                        CHECK(load.profile.homeURL == home(whole ? "later" : "saved") && homeOf(file) == load.profile.homeURL);
                    }
                    CHECK(homeOf(previous) == home(whole ? "saved" : "before"));
                    CHECK(load.profile.Save(file, wrong) && homeOf(file) == load.profile.homeURL);
                }
                CHECK(step == 7);
            }
#endif
            // A profile that was deleted does not come back.
            anew();
            saves = count();
            std::filesystem::remove_all(folder);
            std::filesystem::create_directories(folder);
            leave(saves + 1, "older");
            load = Profile::LoadOrRestore(file);
            CHECK(load.error.empty() && load.profile.homeURL.empty() && load.profile.history.empty() && !std::filesystem::exists(file));
            // A newer Summit's profile is left alone.
            anew();
            saves = count();
            std::ofstream(file) << newer.dump();
            leave(saves + 9, "older");
            load = Profile::LoadOrRestore(file);
            CHECK(!load.writable && !load.error.empty() && nlohmann::json::parse(std::ifstream(file)) == newer);
            // Sync's receipt stays. Something in it is left out: a copy is kept, as of the profile.
            anew();
            saves = count();
            auto odd = nlohmann::json::parse(with("later").Serialize(saves + 1));
            odd["syncReceipt"] = std::string(32, 'a');
            put(name(saves + 1, odd.dump()), odd.dump());
            load = Profile::LoadOrRestore(file);
            CHECK(load.profile.homeURL == home("later") && load.profile.syncReceipt == std::string(32, 'a'));
            // ...and Sync is joined anew (#961).
            odd["saves"] = saves + 2;
            odd["history"].push_back({{"url", 5}});
            put(name(saves + 2, odd.dump()), odd.dump());
            load = Profile::LoadOrRestore(file);
            CHECK(load.profile.homeURL == home("later") && load.profile.leftOut == 1 && load.profile.syncReceipt.empty() && Profile::DamagedCopies(file).size() == 1);
            std::filesystem::remove_all(folder);
        }
        // A tab whose address has a password is not listed for other devices.
        CHECK(sync::TabsToSync({{"https://ann:secret@host/z", "T"}}).empty());
    }
    CHECK(DisplayAddress("https://ex\xe2\x80\x8b" "ample.com/") == "https://example.com/");
    CHECK(SecureOrigin("https://example.com") && SecureOrigin("http://localhost:8000") && SecureOrigin("http://[::1]"));
    CHECK(!SecureOrigin("http://example.com") && !SecureOrigin("http://localhost.example.com"));
    CHECK(InsecurePage("http://example.com/") && !InsecurePage("http://127.0.0.1:80/") && !InsecurePage("https://example.com/"));
    CHECK(AddressHost("https://u:p@Example.COM:8443/a") == "example.com");
    CHECK(ResolveAddress("").url == "summit:home");
    CHECK(ResolveAddress("  example.com  ").url == "https://example.com");
    CHECK(ResolveAddress("localhost:8080/test").url == "http://localhost:8080/test");
    // Ctrl+Enter (#824).
    CHECK(WordAddress("wikipedia") == "www.wikipedia.com" && WordAddress("  my-shop2 ") == "www.my-shop2.com");
    CHECK(WordAddress("m\xc3\xbcnchen") == "www.m\xc3\xbcnchen.com");
    CHECK(ResolveAddress(WordAddress("Wikipedia")).url == "https://www.Wikipedia.com");
    for (const auto* text : {"", "example.org", "two words", "localhost:8080", "https://example", "summit:history", "a/b", "!w", "user@host",
             "-x", "x-", "what?", "#tag", "C++"})
        CHECK(WordAddress(text).empty());
    CHECK(WordAddress(std::string(64, 'a')).empty());
    CHECK(ResolveAddress("duckduckgogg42xjoc72x3sjasowoarfbgcmvfimaftt6twagswzczad.ONION/about").url == "http://duckduckgogg42xjoc72x3sjasowoarfbgcmvfimaftt6twagswzczad.ONION/about");
    CHECK(ResolveAddress("summit:tor").url == "summit:tor");
    // #478: addresses from other apps are http(s) or a search.
    CHECK(ResolveExternalAddress("https://example.com/a").url == "https://example.com/a");
    CHECK(ResolveExternalAddress("HTTP://example.com").url == "http://example.com");
    CHECK(ResolveExternalAddress("example.com").url == "https://example.com");
    CHECK(ResolveExternalAddress("file:///sdcard/Download/x.html").search);
    CHECK(ResolveExternalAddress("/data/data/works.airos.summit/files/profile.json").search);
    CHECK(ResolveExternalAddress("webkit-extension://abc/options.html?x").search);
    CHECK(ResolveExternalAddress("chrome-extension://abc/popup.html").search);
    CHECK(ResolveExternalAddress("summit:history").search);
    CHECK(ResolveExternalAddress("summit:nothing").search);
    CHECK(ResolveExternalAddress("javascript:alert(1)").search);
    CHECK(ResolveExternalAddress("about:blank").search);
    CHECK(ResolveExternalAddress("intent://x#Intent;end").search);
    CHECK(ResolveExternalAddress("hello world").search);
    CHECK(ResolveExternalAddress("").url.empty());
    CHECK(ResolveExternalAddress("a\x01b").url.empty());
    CHECK(ResolveAddress("[::1]:8000/test").url == "http://[::1]:8000/test");
    CHECK(ResolveAddress("example.com:8443/a").url == "https://example.com:8443/a");
    // Local network addresses are not https first (no fallback after a failed typed https address).
    CHECK(ResolveAddress("10.0.2.2:8790/links.html").url == "http://10.0.2.2:8790/links.html");
    CHECK(ResolveAddress("192.168.1.1").url == "http://192.168.1.1");
    CHECK(ResolveAddress("nas.local:5000").url == "http://nas.local:5000");
    CHECK(ResolveAddress("printer.home.arpa/status").url == "http://printer.home.arpa/status");
    CHECK(ResolveAddress("1.2.3.4.example.com").url == "https://1.2.3.4.example.com");
    CHECK(ResolveAddress("local.com").url == "https://local.com");
    CHECK(ResolveAddress("HTTPS://example.com/a").url == "https://example.com/a");
    CHECK(ResolveAddress("http://10.0.2.2:8765/").url == "http://10.0.2.2:8765/");
    CHECK(ResolveAddress("about:blank").url == "about:blank");
    CHECK(ResolveAddress("webkit-extension://12345678-1234-4234-8234-123456789abc/view.html?kind=tab").url
        == "webkit-extension://12345678-1234-4234-8234-123456789abc/view.html?kind=tab");
    CHECK(ResolveAddress("WEBKIT-EXTENSION://12345678-1234-4234-8234-123456789abc/options.html").url
        == "webkit-extension://12345678-1234-4234-8234-123456789abc/options.html");
    CHECK(ResolveAddress("moz-extension://12345678-1234-4234-8234-123456789abc/options.html").url
        == "moz-extension://12345678-1234-4234-8234-123456789abc/options.html");
    CHECK(ResolveAddress("/boot/home/test.html").url == "file:///boot/home/test.html");
    CHECK(ResolveAddress("/").url == "file:///");
    CHECK(ResolveAddress("/boot/home/a #?%/café.html").url == "file:///boot/home/a%20%23%3F%25/caf%C3%A9.html");
    CHECK(FileURL("/boot/home/ report .html ") == "file:///boot/home/%20report%20.html%20");
    CHECK(ResolveAddress("file:///boot/home/a%20%23.html").url == "file:///boot/home/a%20%23.html");
    CHECK(FileURL("relative.html").empty());
    CHECK(ResolveAddress("kunanyi walking tracks").search);
    CHECK(ResolveAddress("site:example.com").url == "site:example.com");
    CHECK(ResolveAddress("tel:12345").url == "tel:12345");
    CHECK(ResolveAddress("MAILTO:person@example.com").url == "mailto:person@example.com");
    CHECK(ResolveAddress("web+demo:123").url == "web+demo:123");
    CHECK(ResolveAddress("hello & goodbye").url == "https://duckduckgo.com/?q=hello%20%26%20goodbye");
    CHECK(ResolveAddress("example.com query").search);
    CHECK(!ResolveAddress("javascript:alert(1)").error.empty());
    CHECK(!ResolveAddress("https://example.com\r\nother").error.empty());
    CHECK(!ResolveAddress(std::string("https://host\0evil", 17)).error.empty());
    CHECK(!ResolveAddress(std::string(65537, 'x')).error.empty());
    CHECK(PercentEncode("café") == "caf%C3%A9");
    CHECK(EscapeHTML("<&\"'>") == "&lt;&amp;&quot;&#39;&gt;");
    CHECK(ResolveAddress("summit:history").url == "summit:history");
    CHECK(ResolveAddress("Summit:Bookmarks").url == "summit:bookmarks");
    CHECK(!ResolveAddress("summit:nothing").error.empty());

    // External link dispatch: allowed registration schemes, trusted templates,
    // encoding one complete URL (never shell arguments), and credential removal.
    CHECK(URLScheme("MAILTO:hello@example.com") == "mailto");
    CHECK(URLScheme("1mail:bad").empty() && URLScheme("mail to:bad").empty());
    CHECK(URLScheme("mailto:bad\naddress").empty());
    CHECK(!IsExternalScheme("javascript") && !IsExternalScheme("https") && !IsExternalScheme("file"));
    CHECK(!IsExternalScheme("chrome-extension") && !IsExternalScheme("webkit-extension") && !IsExternalScheme("moz-extension"));
    CHECK(IsExtensionPageURL("moz-extension://12345678-1234-4234-8234-123456789abc/popup.html"));
    CHECK(IsExtensionPageURL("chrome-extension://abcdefghijklmnopabcdefghijklmnop/ask.html")
        && IsExtensionPageURL("webkit-extension://abc/page.html") && !IsExtensionPageURL("https://chrome-extension.example/"));
    CHECK(ResolveAddress("chrome-extension://abcdefghijklmnopabcdefghijklmnop/ask.html?aid=1").url
        == "chrome-extension://abcdefghijklmnopabcdefghijklmnop/ask.html?aid=1");
    CHECK(IsExternalScheme("haiku-app") && IsWebHandlerScheme("mailto") && IsWebHandlerScheme("web+demo"));
    CHECK(!IsWebHandlerScheme("https") && !IsWebHandlerScheme("web+") && !IsWebHandlerScheme("web+demo1"));
    CHECK(ProtocolOrigin("HTTPS://MAIL.Example:443/path?q=%s") == "https://mail.example");
    CHECK(ProtocolOrigin("http://[::1]:080/path") == "http://[::1]");
    CHECK(ProtocolOrigin("https://mail.example:8443/path") == "https://mail.example:8443");
    CHECK(ProtocolOrigin("https://good@evil/path").empty());
    CHECK(ProtocolOrigin("https://good:99999/path").empty());
    CHECK(ProtocolOrigin("https://good:abc/path").empty());
    CHECK(ProtocolOrigin("https://good\\evil/path").empty());
    const ProtocolHandler mail {"web", "https://mail.example/compose?url=%s&other=%s", "https://mail.example"};
    CHECK(ValidProtocolHandler("mailto", mail));
    CHECK(!ValidProtocolHandler("http", mail));
    CHECK(!ValidProtocolHandler("mailto", {"web", "https://evil.example/?url=%s", mail.origin}));
    CHECK(!ValidProtocolHandler("mailto", {"web", "javascript:alert('%s')", mail.origin}));
    CHECK(!ValidProtocolHandler("mailto", {"web", "https://mail.example/", mail.origin}));
    CHECK(!ValidProtocolHandler("mailto", {"app", "relative", ""}));
    CHECK(ValidProtocolHandler("magnet", {"extension", "moz-extension://1234/open.html?u=%s", "Torrents"}));
    CHECK(!ValidProtocolHandler("magnet", {"extension", "moz-extension://1234/open.html", "Torrents"}));
    CHECK(ProtocolHandlerURL({"extension", "moz-extension://1234/open.html?u=%s", "Torrents"}, "magnet:?xt=1")
        == "moz-extension://1234/open.html?u=magnet%3A%3Fxt%3D1");
    CHECK(!ValidProtocolHandler("mailto", {"app", "/boot/apps/Mail\n", ""}));
    CHECK(ProtocolHandlerURL(mail, "mailto:café@example.com?subject=A&B")
        == "https://mail.example/compose?url=mailto%3Acaf%C3%A9%40example.com%3Fsubject%3DA%26B&other=%s");
    const ProtocolHandler ftp {"web", "https://files.example/open?url=%s", "https://files.example"};
    CHECK(ProtocolHandlerURL(ftp, "ftp://user:password@host/file@name")
        == "https://files.example/open?url=ftp%3A%2F%2Fhost%2Ffile%40name");
    CHECK(ProtocolHandlerURL(ftp, "ftp://host/file@name")
        == "https://files.example/open?url=ftp%3A%2F%2Fhost%2Ffile%40name");
    CHECK(ProtocolHandlerURL(mail, "javascript:alert(1)").empty());

    // Search engines.
    CHECK(CurrentSearchEngine().id == std::string("duckduckgo") && SearchEngines().size() == 3);
    SetSearchEngine("google");
    CHECK(ResolveAddress("hello & goodbye").url == "https://www.google.com/search?q=hello%20%26%20goodbye");
    CHECK(ResolveAddress("example.com").url == "https://example.com");
    SetSearchEngine("bing");
    CHECK(SearchURL("  café  ") == "https://www.bing.com/search?q=caf%C3%A9" && CurrentSearchEngine().name == std::string("Bing"));
    SetSearchEngine("altavista");
    CHECK(CurrentSearchEngine().id == std::string("duckduckgo"));
    CHECK(SearchURL("example.com") == "https://duckduckgo.com/?q=example.com");
    SetSearchEngine("extension:orchard");
    SetExtensionSearchEngines({ { "extension:orchard", "Orchard", "https://orchard.example/{searchTerms}?q={searchTerms}&lang=en", "trees" } });
    CHECK(CurrentSearchEngine().name == "Orchard" && SearchEngines().size() == 4);
    CHECK(SearchURL("a/b") == "https://orchard.example/a%2Fb?q=a%2Fb&lang=en");
    SetSearchEngine("bing");
    CHECK(ResolveAddress("trees red oak").url == "https://orchard.example/red%20oak?q=red%20oak&lang=en");
    CHECK(CurrentSearchEngine().id == "bing");
    Profile searchProfile;
    CHECK(searchProfile.ChooseSearchEngine("bing"));
    CHECK(searchProfile.ChooseSearchEngine("extension:orchard"));
    CHECK(searchProfile.searchEngineFallback == "bing");
    SetExtensionSearchEngines({});
    CHECK(CurrentSearchEngine().id == "bing");
    CHECK(searchProfile.ForgetExtensionSearchEngine("orchard") && searchProfile.searchEngine == "bing");
    CHECK(SearchEngines().size() == 3 && ResolveAddress("trees red oak").url == SearchURL("trees red oak"));
    SetSearchEngine("duckduckgo");
    {
        const auto page = RenderPrivateStartPage("Google", "https://www.google.com/search?q={searchTerms}");
        CHECK(page.find("action=\"https://www.google.com/search\"") != std::string::npos);
        CHECK(page.find("Search with Google") != std::string::npos && page.find("name=\"q\"") != std::string::npos);
        CHECK(RenderPrivateStartPage("<x>", "https://a.example/?q={searchTerms}").find("Search with &lt;x&gt;") != std::string::npos);
    }

    // Zoom.
    CHECK(NextZoomLevel(1, 1) == 1.1 && NextZoomLevel(1, -1) == 0.9);
    CHECK(NextZoomLevel(1.05, 1) == 1.1 && NextZoomLevel(1.05, -1) == 1.0);
    CHECK(NextZoomLevel(5, 1) == 5 && NextZoomLevel(0.3, -1) == 0.3 && NextZoomLevel(9, -1) == 5);
    CHECK(NextZoomLevel(1.2, 1) == 1.33 && NextZoomLevel(1.33, 1) == 1.5);
    CHECK(IsDefaultZoom(1.0001) && !IsDefaultZoom(1.1));
    CHECK(ZoomLabel(1.1) == "110%" && ZoomLabel(0.67) == "67%" && ZoomLabel(1.33) == "133%");
    CHECK(ZoomKey("https://WWW.Example.com:8443/a?b") == "example.com:8443");
    CHECK(ZoomKey("http://user@news.example.org/") == "news.example.org");
    CHECK(ZoomKey("file:///boot/home/a.html") == "file" && ZoomKey("summit:history") == "summit:history");
    CHECK(ZoomKey("about:blank").empty() && ZoomKey("webkit-extension://abc/page.html").empty());

    // @page defaults in the printer's points (#1023).
    {
        struct { double width, height; } paper { 612, 792 };
        CHECK(printing::ApplySize("landscape", paper) && paper.width == 792 && paper.height == 612);
        CHECK(printing::ApplySize("portrait", paper) && paper.width == 612 && paper.height == 792);
        CHECK(printing::ApplySize("59528,41953", paper) && paper.width == 595.28 && paper.height == 419.53);
        for (auto invalid : { "", "0,1", "79200,", "61200,79200!", "61200,999999999999", "1,2,3" })
            CHECK(!printing::ApplySize(invalid, paper) && paper.width == 595.28 && paper.height == 419.53);
    }

    // Favicons.
    CHECK(FaviconKey("https://WWW.Example.com:8443/a?b") == "www.example.com");
    CHECK(FaviconKey("http://user@[::1]:80/") == "___1_");
    CHECK(FaviconKey("file:///boot/home").empty() && FaviconKey("summit:history").empty());
    CHECK(FaviconKey("https://docs.google.com/document/d/abc/edit?tab=t.0") == "document.docs.google.com");
    CHECK(FaviconKey("https://docs.google.com/spreadsheets/u/0/") == "spreadsheets.docs.google.com");
    CHECK(FaviconKey("https://docs.google.com/a/example.com/presentation/d/x") == "presentation.docs.google.com");
    CHECK(FaviconKey("https://docs.google.com") == "docs.google.com" && FaviconKey("https://docs.google.com/a") == "docs.google.com");
    CHECK(FaviconKey("https://docs.google.com/?x=/document") == "docs.google.com");
    CHECK(FaviconKey("https://docs.google.com?x=/document/") == "docs.google.com");
    CHECK(FaviconKey("https://example.com/document/d") == "example.com");
    CHECK(FaviconHost("https://docs.google.com/document/d/abc") == "docs.google.com");
    CHECK(Base64("") == "" && Base64("f") == "Zg==" && Base64("fo") == "Zm8=" && Base64("foobar") == "Zm9vYmFy");
    {
        // A 2x2 32-bit icon (bottom-up rows) and a 1-bit one, both in one .ico.
        auto le16 = [](std::string& s, unsigned v) { s += char(v & 255); s += char(v >> 8); };
        auto le32 = [&](std::string& s, unsigned v) { le16(s, v & 0xffff); le16(s, v >> 16); };
        auto dib = [&](int width, int bpp, const std::string& pixels, const std::string& palette) {
            std::string d;
            le32(d, 40); le32(d, width); le32(d, width * 2); le16(d, 1); le16(d, bpp); le32(d, 0);
            le32(d, 0); le32(d, 0); le32(d, 0); le32(d, palette.size() / 4); le32(d, 0);
            return d + palette + pixels;
        };
        // BGRA rows, bottom row first: bottom = blue, green; top = red, transparent.
        std::string rgba32 = std::string("\xff\0\0\xff\0\xff\0\xff", 8) + std::string("\0\0\xff\xff\0\0\0\0", 8);
        std::string first = dib(2, 32, rgba32 + std::string(8, '\0'), { });
        // 1-bit 16x16: palette black/white, all white, mask transparent on the top row.
        std::string bits(16 * 4, '\xff'), mask(16 * 4, '\0');
        mask[15 * 4] = mask[15 * 4 + 1] = '\xff';
        std::string second = dib(16, 1, bits + mask, std::string("\0\0\0\0\xff\xff\xff\0", 8));
        std::string ico;
        le16(ico, 0); le16(ico, 1); le16(ico, 2);
        const unsigned base = 6 + 32;
        ico += char(2); ico += char(2); ico += char(0); ico += char(0); le16(ico, 1); le16(ico, 32);
        le32(ico, first.size()); le32(ico, base);
        ico += char(16); ico += char(16); ico += char(0); ico += char(0); le16(ico, 1); le16(ico, 1);
        le32(ico, second.size()); le32(ico, base + first.size());
        ico += first + second;
        CHECK(IsIco(ico));
        auto entry = SelectIcoEntry(ico, 32);
        CHECK(entry.kind == IcoEntryKind::DIB && entry.width == 16);
        Image image;
        CHECK(DecodeDIB(entry.bytes, image) && image.width == 16 && image.height == 16);
        CHECK(image.rgba[3] == 0 && image.rgba[0 + 16 * 4 * 1 + 3] == 255 && image.rgba[16 * 4 + 0] == 255);
        entry = SelectIcoEntry(ico, 2);
        CHECK(entry.width == 2 && DecodeDIB(entry.bytes, image));
        CHECK(image.rgba[0] == 255 && image.rgba[3] == 255);        // top-left red
        CHECK(image.rgba[7] == 0);                                   // top-right transparent
        CHECK(image.rgba[8 + 2] == 255 && image.rgba[12 + 1] == 255); // blue, green
        auto scaled = ScaleImage(image, 1);
        CHECK(scaled.width == 1 && scaled.rgba[3] > 180 && scaled.rgba[3] < 200);
        CHECK(scaled.rgba[0] > 80 && scaled.rgba[1] > 80 && scaled.rgba[2] > 80);
        auto wide = ScaleImage(Image{4, 2, std::vector<uint8_t>(32, 255)}, 4);
        CHECK(wide.rgba[3] == 0 && wide.rgba[(1 * 4) * 4 + 3] == 255 && wide.rgba[(3 * 4) * 4 + 3] == 0);
        auto png = EncodePNG(scaled);
        CHECK(png.size() > 8 && png.substr(1, 3) == "PNG" && png.find("IEND") != std::string::npos);
        CHECK(!IsIco("\x89PNG") && SelectIcoEntry("junk").kind == IcoEntryKind::None);

        // 16-bit BI_RGB defaults to RGB555. Two rows and an AND mask.
        std::string rgb555 = dib(2, 16, std::string("\x1f\0\xe0\x03\0\x7c\xff\x7f", 8)
            + std::string("\0\0\0\0\x40\0\0\0", 8), {});
        Image colour;
        CHECK(DecodeDIB(rgb555, colour));
        CHECK(colour.rgba == std::vector<uint8_t>({255, 0, 0, 255, 255, 255, 255, 0, 0, 0, 255, 255, 0, 255, 0, 255}));
        auto fields = [&](unsigned depth, unsigned red, unsigned green, unsigned blue, unsigned pixel) {
            auto data = dib(1, depth, {}, {});
            data[16] = 3; // BI_BITFIELDS
            for (unsigned word : {red, green, blue, pixel}) le32(data, word);
            return data;
        };
        auto rgb565 = fields(16, 0xf800, 0x07e0, 0x001f, 0x07ff);
        CHECK(DecodeDIB(rgb565, colour) && colour.rgba == std::vector<uint8_t>({0, 255, 255, 255}));
        auto rgba = fields(32, 0xff, 0xff00, 0xff0000, 0xff0040ff);
        CHECK(DecodeDIB(rgba, colour) && colour.rgba == std::vector<uint8_t>({255, 64, 0, 255}));
        rgba[0] = 56; // embedded masks, including alpha
        rgba.insert(52, std::string("\0\0\0\xff", 4));
        rgba[59] = char(128);
        CHECK(DecodeDIB(rgba, colour) && colour.rgba == std::vector<uint8_t>({255, 64, 0, 128}));
        CHECK(!DecodeDIB(rgb565.substr(0, 50), colour));
        CHECK(!DecodeDIB(rgb565.substr(0, 55), colour));
        CHECK(!DecodeDIB(fields(16, 0xf800, 0x07e0, 0x003f, 0), colour)); // overlap
        CHECK(!DecodeDIB(fields(16, 0xf800, 0x07e0, 0x10000, 0), colour)); // outside pixel
        CHECK(!DecodeDIB(fields(16, 0xf800, 0x07e0, 0x0015, 0), colour)); // non-contiguous

        // SVG favicons: a red square on the left half of a 2:1 picture, centred.
        const std::string svg = "<?xml version=\"1.0\"?>\n<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 64 32\">"
            "<rect x=\"0\" y=\"0\" width=\"32\" height=\"32\" fill=\"#ff0000\"/></svg>";
        CHECK(IsSvg(svg) && !IsSvg("\x89PNG") && !IsSvg("<html><body></body></html>"));
        Image vector;
        CHECK(RasterizeSvg(svg, 32, vector) && vector.width == 32 && vector.height == 32);
        const auto at = [&](int x, int y) { return &vector.rgba[(size_t(y) * 32 + x) * 4]; };
        CHECK(at(4, 4)[3] == 0);                                   // above the picture
        CHECK(at(4, 16)[0] == 255 && at(4, 16)[3] == 255);           // red
        CHECK(at(24, 16)[3] == 0);                                  // right half empty
        // An incomplete matrix must not repeat the preceding translation.
        CHECK(RasterizeSvg(R"svg(<svg viewBox="0 0 32 32"><rect width="8" height="8" transform="translate(8) matrix(1)"/></svg>)svg", 32, vector));
        CHECK(at(12, 4)[3] == 255 && at(20, 4)[3] == 0);
        CHECK(!RasterizeSvg("<svg xmlns=\"http://www.w3.org/2000/svg\"></svg>", 32, vector) && vector.Empty());
        CHECK(!RasterizeSvg("<svg", 32, vector) && !RasterizeSvg(svg, 0, vector));
        CHECK(!RasterizeSvg("<svg viewBox=\"0 0 16 16\"><path d=\"M1 1h1e30v1e30z\"/></svg>", 32, vector) && vector.Empty());
        // Dashes are expanded even beyond the viewport. Keep ordinary gaps,
        // but discard the whole icon if expansion exhausts its budget.
        CHECK(RasterizeSvg(R"(<svg viewBox="0 0 32 32"><path d="M0 8h32" stroke="red" stroke-width="2" stroke-dasharray="4"/></svg>)", 32, vector));
        CHECK(at(2, 8)[3] == 255 && at(6, 8)[3] == 0);
        CHECK(!RasterizeSvg(R"(<svg viewBox="0 0 32 32"><rect width="8" height="8"/><path d="M8 0v5000" stroke="red" stroke-dasharray="1"/></svg>)", 32, vector));
        CHECK(vector.Empty() && vector.rgba.empty());
        // Damaged input must not crash.
        for (size_t cut = 0; cut < svg.size(); cut += 7) RasterizeSvg(svg.substr(0, cut), 16, vector);
    }

    // Spelling dictionaries and the languages given to the engine.
    {
        const auto root = std::filesystem::temp_directory_path() / ("summit-spelling-" + std::to_string(::getpid()));
        std::filesystem::create_directories(root / "a");
        std::filesystem::create_directories(root / "b");
        for (const char* name : {"a/de_DE.aff", "a/de_DE.dic", "a/en_US.aff", "a/en_US.dic", "b/en_AU.aff", "b/en_AU.dic",
                "b/fr_FR.aff", "b/de_DE.aff", "b/de_DE.dic"})
            std::ofstream(root / name) << "x";
        const auto found = SpellingDictionaries({(root / "a").string(), (root / "b").string(), (root / "missing").string()});
        CHECK((found == std::vector<std::string>{"de_DE", "en_AU", "en_US"}));
        CHECK(SpellingLanguages("", {"de"}, found) == "de_DE,en_US");
        CHECK(SpellingLanguages("", {"en-AU", "de_CH"}, found) == "en_AU,de_DE,en_US");
        CHECK(SpellingLanguages("", {"fr"}, found) == "en_US");
        CHECK(SpellingLanguages("en_AU", {"de"}, found) == "en_AU,en_US");
        CHECK(SpellingLanguages("it_IT", {"de"}, found) == "de_DE,en_US");
        CHECK(SpellingLanguages("", {}, {}) == "en_US");
        std::filesystem::remove_all(root);
    }

    // History grouped by day, and the built-in pages.
    setenv("TZ", "UTC", 1);
    tzset();
    const int64_t now = 1790380800 + 15 * 3600; // Saturday, 26 September 2026, 15:00 UTC
    std::vector<PageRecord> visits = {
        {"https://a.example/", "A <b>", now - 60}, {"https://b.example/", "", now - 3600},
        {"https://c.example/", "C", now - 86400}, {"https://d.example/", "D", now - 2 * 86400},
        {"https://e.example/", "E", 0}};
    auto days = GroupHistoryByDay(visits, now);
    CHECK(days.size() == 4 && days[0].label == "Today" && days[0].visits.size() == 2);
    CHECK(days[1].label == "Yesterday" && days[2].label == "Thursday, 24 September 2026" && days[3].label == "Earlier");
    auto html = RenderHistoryPage(visits, now, [](const std::string& url) {
        return url == "https://a.example/" ? std::string("data:image/png;base64,QUJD") : std::string();
    });
    CHECK(html.find("<title>History</title>") != std::string::npos && html.find("A &lt;b&gt;") != std::string::npos);
    CHECK(html.find("href=\"https://b.example/\"") != std::string::npos && html.find(">14:59<") != std::string::npos);
    CHECK(html.find(".i0{background-image:url(data:image/png;base64,QUJD)}") != std::string::npos);
    CHECK(html.find("icon letter\">B<") != std::string::npos);
    for (char delimiter : std::string("\"'()\\<>")) {
        const auto invalid = "data:image/png;base64," + std::string(5600, 'A') + delimiter;
        const auto page = RenderHistoryPage(visits, now, [&](const std::string&) { return invalid; });
        CHECK(page.find("background-image:url(") == std::string::npos);
    }
    CHECK(RenderHistoryPage({}, now, nullptr).find("Pages you visit") != std::string::npos);
    // A page visited on three days is under each of them, and a time range
    // can be forgotten.
    {
        Profile profile;
        CHECK(profile.Visit({"https://daily.example/", "Daily"}, now - 2 * 86400) && profile.Visit({"https://daily.example/", "Daily"}, now - 86400));
        CHECK(profile.Visit({"https://daily.example/", "Daily"}, now - 7200) && profile.Visit({"https://daily.example/", "Daily"}, now - 60));
        CHECK(profile.Visit({"https://once.example/", "Once"}, now - 600));
        CHECK(profile.history.size() == 2 && profile.history[0].earlier.size() == 2 && profile.history[0].visits == 4);
        auto grouped = GroupHistoryByDay(profile.history, now);
        CHECK(grouped.size() == 3 && grouped[0].visits.size() == 2 && grouped[1].label == "Yesterday" && grouped[2].visits.size() == 1);
        CHECK(grouped[1].visits[0].page->url == "https://daily.example/" && grouped[1].visits[0].time == now - 86400);
        // Saved and read back.
        const auto folder = std::filesystem::temp_directory_path() / ("summit-visits-" + std::to_string(::getpid()));
        std::filesystem::create_directories(folder);
        std::string error;
        CHECK(profile.Save(folder / "profile.json", error));
        auto loaded = Profile::Load(folder / "profile.json", error);
        CHECK(error.empty() && loaded.history.size() == 2 && loaded.history[0].earlier == profile.history[0].earlier);
        std::filesystem::remove_all(folder);
        // The last hour: once.example goes, daily.example falls back to its
        // earlier visit today; the older days remain too.
        CHECK(profile.ForgetVisitsSince(now - 3600) == 2);
        CHECK(profile.history.size() == 1 && profile.history[0].visited == now - 7200 && profile.history[0].earlier.size() == 2);
        CHECK(profile.ForgetVisitsSince(now - 30 * 86400) == 3 && profile.history.empty());
        // Pages from before visits had times stay.
        profile.history.push_back({"https://old.example/", "Old"});
        CHECK(profile.ForgetVisitsSince(now - 3600) == 0 && profile.history.size() == 1);
    }
    Bookmarks marks;
    CHECK(marks.Add({"https://x.example/", "X"}, kBookmarksBarFolder) && !marks.Add({"data:text/html,bad", "J"}, kOtherBookmarksFolder));
    CHECK(marks.AddFolder(kOtherBookmarksFolder, "Reading"));
    auto bookmarksHTML = RenderBookmarksPage(marks,
        [](const std::string&) { return std::string("data:image/png;base64,\"evil"); }, "abc123");
    CHECK(bookmarksHTML.find("Bookmarks Bar") != std::string::npos && bookmarksHTML.find("Other Bookmarks") != std::string::npos);
    CHECK(bookmarksHTML.find("href=\"javascript") == std::string::npos && bookmarksHTML.find("evil") == std::string::npos);

    // Address field type-ahead.
    {
        std::vector<PageRecord> history = {
            {"https://www.pulsetasmania.com/events/", "Pulse Tasmania", now - 3600, false, 6},
            {"https://pulsetasmania.com/about", "About", now - 7200, false, 1},
            {"https://publicholidays.com.au/", "Public holidays", now - 30 * 86400, false, 2},
            {"https://github.com/jmgasper/summit/issues", "Issues · jmgasper/summit", now - 60, false, 9},
            {"https://github.com/jmgasper/haiku", "Haiku fork", now - 600, false, 2},
            {"https://github.com/WebKit/WebKit", "WebKit", now - 86400, false, 1},
            {"http://192.168.1.1/login", "UniFi OS", now - 86400, false, 3},
            {"http://localhost:8790/index.html", "Test", now - 100, false, 1},
            {"https://user@secret.example/", "Credentials", now, false, 50}};
        std::vector<PageRecord> bookmarks = {{"https://pubs.example.org/menu", "Pub menu"}};
        auto fill = AutofillAddress(history, bookmarks, "pul", now);
        CHECK(fill.text == "pulsetasmania.com/" && fill.url == "https://www.pulsetasmania.com/");
        CHECK(AutofillAddress(history, bookmarks, "PuL", now).text == "PuLsetasmania.com/");
        CHECK(AutofillAddress(history, bookmarks, "pu", now).text == "pulsetasmania.com/");
        CHECK(AutofillAddress(history, bookmarks, "pubs", now).url == "https://pubs.example.org/");
        CHECK(AutofillAddress(history, bookmarks, "www.pul", now).text == "www.pulsetasmania.com/");
        CHECK(AutofillAddress(history, bookmarks, "https://pul", now).text == "https://pulsetasmania.com/");
        CHECK(AutofillAddress(history, bookmarks, "http://pul", now).Empty());
        CHECK(AutofillAddress(history, bookmarks, "pulsetasmania.com", now).text == "pulsetasmania.com/");
        CHECK(AutofillAddress(history, bookmarks, "pulsetasmania.com/", now).Empty() == false);
        CHECK(AutofillAddress(history, bookmarks, "pulsetasmania.com/", now).text == "pulsetasmania.com/events/");
        fill = AutofillAddress(history, bookmarks, "github.com/jm", now);
        CHECK(fill.text == "github.com/jmgasper/" && fill.url == "https://github.com/jmgasper/");
        fill = AutofillAddress(history, bookmarks, "github.com/jmgasper/s", now);
        CHECK(fill.text == "github.com/jmgasper/summit/" && fill.url == "https://github.com/jmgasper/summit/");
        CHECK(AutofillAddress(history, bookmarks, "github.com/jmgasper/summit/i", now).text == "github.com/jmgasper/summit/issues");
        CHECK(AutofillAddress(history, bookmarks, "github.com/webk", now).url == "https://github.com/WebKit/");
        CHECK(AutofillAddress(history, bookmarks, "192.168", now).url == "http://192.168.1.1/");
        CHECK(AutofillAddress(history, bookmarks, "localhost:87", now).text == "localhost:8790/");
        CHECK(AutofillAddress(history, bookmarks, "pul tas", now).Empty());
        CHECK(AutofillAddress(history, bookmarks, "secret", now).Empty());
        CHECK(AutofillAddress(history, bookmarks, "zzz", now).Empty());
        CHECK(AutofillAddress(history, bookmarks, "", now).Empty());
        CHECK(AutofillAddress(history, bookmarks, "/boot", now).Empty());

        auto pages = SuggestPages(history, bookmarks, "pu", now, 10);
        CHECK(pages.size() == 4 && pages[0].url == "https://www.pulsetasmania.com/events/");
        CHECK(pages.back().url == "https://pubs.example.org/menu" || pages.back().url == "https://publicholidays.com.au/");
        pages = SuggestPages(history, bookmarks, "jmgasper issues", now, 10);
        CHECK(pages.size() == 1 && pages[0].title == "Issues · jmgasper/summit");
        pages = SuggestPages(history, bookmarks, "WEBKIT", now, 10);
        CHECK(pages.size() == 1 && pages[0].url == "https://github.com/WebKit/WebKit");
        CHECK(SuggestPages(history, bookmarks, "unifi", now, 10).size() == 1);
        CHECK(SuggestPages(history, bookmarks, "   ", now, 10).empty());
        CHECK(SuggestPages(history, bookmarks, "github", now, 2).size() == 2);
        std::vector<PageRecord> marked = {{"https://pubs.example.org/menu", "Pub menu"}};
        pages = SuggestPages(history, marked, "menu", now, 10);
        CHECK(pages.size() == 1 && pages[0].kind == Suggestion::Kind::Bookmark);
        history.push_back({"https://pubs.example.org/menu", "Pub menu", now, false, 3});
        pages = SuggestPages(history, marked, "menu", now, 10);
        CHECK(pages.size() == 1 && pages[0].kind == Suggestion::Kind::Bookmark);
        // Combine duplicate weights before limiting, then break ties in profile order.
        const std::vector<PageRecord> tied = {
            {"https://zone.example/b", "", now}, {"https://zone.example/a", "", now},
            {"https://zone.example/c", "", now}};
        auto combined = MatchAddress(tied, {{"https://zone.example/c", "Saved"}}, "zo", now, 2, true);
        CHECK(combined.fill.text == "zone.example/" && combined.pages.size() == 2);
        CHECK(combined.pages[0].title == "Saved" && combined.pages[0].kind == Suggestion::Kind::Bookmark);
        CHECK(combined.pages[1].url == tied[0].url);
        // Completion ties use the lexical key, suggestions retain input order.
        auto lexical = MatchAddress({{"https://zoom.test/", "", now}, {"http://www.ZONE.test/Path", "", now}},
            {}, "Zo", now, 1, true);
        CHECK(lexical.fill.text == "Zone.test/" && lexical.fill.url == "http://www.zone.test/");
        CHECK(lexical.pages.size() == 1 && lexical.pages.front().url == "https://zoom.test/");
        auto path = MatchAddress({}, {{"https://www.zone.test/Upper/Leaf", "Bookmark"}}, "zone.test/u", now, 8, true);
        CHECK(path.fill.text == "zone.test/upper/" && path.fill.url == "https://www.zone.test/Upper/");
        CHECK(ShortAddress("https://www.pulsetasmania.com/") == "pulsetasmania.com");
        CHECK(ShortAddress("https://GitHub.com/jmgasper/Summit") == "github.com/jmgasper/Summit");
        CHECK(ShortAddress("summit:history") == "summit:history");
        CHECK(ShortAddress("https://User:secret@www.Example.com/Page") == "example.com/Page" && ShortAddress("https://user@example.com/") == "example.com");
        CHECK(ShortAddress("ftp://user:secret@example.com/a") == "ftp://example.com/a" && ShortAddress("https://example.com/@name") == "example.com/@name");
        CHECK(Frecency({"https://a/", "", now, false, 3}, now) > Frecency({"https://a/", "", now - 100 * 86400, false, 10}, now));
    }

    {
        const LinkPreview idle;
        CHECK(idle.Target("HTTPS://example.org/article", 7, 7, true) == "https://example.org/article");
        CHECK(idle.Target("http://a/", 7, 6, true).empty());
        CHECK(idle.Target("http://a/", 7, 7, false).empty());
        CHECK(idle.Target("http://a/", 0, 0, true).empty());
        CHECK(!idle.Finish(0, true));
        const LinkPreview preview { 7, 12 };
        CHECK(preview.Target("http://b/", 12, 12, true).empty());
        CHECK(!preview.Finish(11, true) && !preview.Finish(11, false));
        CHECK(preview.Finish(12, true) == 12);
        CHECK(preview.Finish(12, false) == 7);
        CHECK(WebActionURL(std::string_view("https://h\0x", 11)).empty());
        CHECK(WebActionURL("  HTTPS://docs.example/a%20b?x=1#here  ") == "https://docs.example/a%20b?x=1#here");
        for (const auto* text : {"", "two words", "kw", "javascript:alert(1)", "tel:123", "/tmp/test", "file:///x",
                "summit:history", "https://user:pass@host", "https://", "https://a\nhttps://b", "https://a b"})
            CHECK(WebActionURL(text).empty() && idle.Target(text, 7, 7, true).empty());
        SetSearchEngine("duckduckgo");
        CHECK(SearchOnce("bing", "C++ café & tea", false) == "https://www.bing.com/search?q=C%2B%2B%20caf%C3%A9%20%26%20tea");
        CHECK(CurrentSearchEngine().id == "duckduckgo");
        CHECK(SuggestionSearchEngine(false).URL("next search") == "https://duckduckgo.com/?q=next%20search");
        CHECK(SuggestionSearchEngine(true).URL("a + b").ends_with(".onion/?q=a%20%2B%20b"));
        CHECK(SearchChoices("https://example.com/", false).empty());
        UpdateExtensionSearchEngine("test", SearchEngine{"extension:test", "Other", "https://elsewhere.test/?q={searchTerms}", "other"});
        CHECK(SearchChoices("other topic", false).empty());
        CHECK(SearchOnce("extension:test", "topic", true).empty());
        CHECK(SearchOnce("extension:test", "topic", false) == "https://elsewhere.test/?q=topic");
        UpdateExtensionSearchEngine("test", std::nullopt);
        CHECK(SearchOnce("extension:test", "topic", false).empty());

        std::vector<OpenTab> tabs{{2, "https://d.example/", "Draft", "Work"}, {3, "https://d.example/", "Draft", "Home"}};
        auto matches = MatchAddress({{"https://d.example/", "Draft"}}, {}, "draft", 0, 8, false);
        AddOpenTabs(matches, tabs, "draFT d.example", 8);
        CHECK(matches.pages.size() == 2 && matches.pages[0].tabID == 2 && matches.pages[1].label == "Home");
        tabs.erase(tabs.begin());
        CHECK(!HasOpenTab(tabs, 2) && HasOpenTab(tabs, 3));
        RecentTabCycle<int> cycle;
        const std::vector<int> order{2, 3, 1};
        CHECK(cycle.Step(order, false) == 3);
        CHECK(cycle.Step({2, 1, 3, 4}, false) == 1);
        CHECK(cycle.Step(order, true) == 3);
        CHECK(cycle.Finish({2, 1}) == 0 && !cycle.Active());
        CHECK(cycle.Step(order, true) == 1);
        cycle.Cancel();
        CHECK(cycle.Finish(order) == 0);
        CHECK(cycle.Step(order, false) == 3 && cycle.Finish(order) == 3);
        CHECK(cycle.Step({3, 2, 1}, false) == 2);
        CHECK(cycle.Step({3, 2}, false) == 3);
    }
    {
        // Freezing hidden tabs (#617): after 5 minutes hidden, waking for
        // 10 s every 5 minutes, at once when shown or exempt, a minute after
        // a refusal, and asking again when an answer never comes.
        const FreezeTimings timings;
        TabFreezer tab;
        TabFreezer::Facts hidden { true, false, false }, shown { true, true, false }, exempt { true, false, true };
        CHECK(tab.Update(shown, 0, timings) == FreezeAction::None && !tab.NextCheck());
        CHECK(tab.Update(hidden, 1000, timings) == FreezeAction::None && tab.NextCheck() == 301000);
        CHECK(tab.Update(hidden, 300999, timings) == FreezeAction::None);
        CHECK(tab.Update(hidden, 301000, timings) == FreezeAction::Freeze);
        CHECK(tab.Update(hidden, 302000, timings) == FreezeAction::None && tab.NextCheck() == 311000);
        tab.Answered(false, true, 303000, timings);
        CHECK(!tab.Frozen() && tab.Update(hidden, 304000, timings) == FreezeAction::None && tab.NextCheck() == 363000);
        CHECK(tab.Update(hidden, 363000, timings) == FreezeAction::Freeze);
        tab.Answered(true, false, 363500, timings);
        CHECK(tab.Frozen() && tab.Update(hidden, 364000, timings) == FreezeAction::None && tab.NextCheck() == 663500);
        CHECK(tab.Update(hidden, 663500, timings) == FreezeAction::Thaw && tab.Wakes() == 1);
        tab.Answered(false, false, 663600, timings);
        CHECK(tab.Update(hidden, 664000, timings) == FreezeAction::None && tab.NextCheck() == 673500);
        CHECK(tab.Update(hidden, 673500, timings) == FreezeAction::Freeze);
        tab.Answered(true, false, 673600, timings);
        CHECK(tab.Update(shown, 700000, timings) == FreezeAction::Thaw);
        tab.Answered(false, false, 700100, timings);
        CHECK(tab.Update(shown, 701000, timings) == FreezeAction::None && !tab.Frozen());
        // Hidden again: a new wait. Exempt or turned off: woken, never frozen.
        CHECK(tab.Update(hidden, 800000, timings) == FreezeAction::None && tab.NextCheck() == 1100000);
        CHECK(tab.Update(hidden, 1100000, timings) == FreezeAction::Freeze);
        tab.Answered(true, false, 1100000, timings);
        CHECK(tab.Update(exempt, 1200000, timings) == FreezeAction::Thaw);
        tab.Answered(false, false, 1200000, timings);
        CHECK(tab.Update(exempt, 2000000, timings) == FreezeAction::None);
        CHECK(tab.Update({ false, false, false }, 2000000, timings) == FreezeAction::None);
        // An answer that never comes (the process went away): asked again.
        TabFreezer lost;
        CHECK(lost.Update(hidden, 0, timings) == FreezeAction::None);
        CHECK(lost.Update(hidden, 300000, timings) == FreezeAction::Freeze);
        CHECK(lost.Update(hidden, 309999, timings) == FreezeAction::None);
        CHECK(lost.Update(hidden, 310000, timings) == FreezeAction::Freeze);
        lost.Reset();
        CHECK(!lost.Frozen() && !lost.NextCheck());
    }

    const auto created = summit::MakeTestFolder("summit-core");
    if (created.empty()) return 2;
    const auto path = std::filesystem::path(created) / "profile/profile.json";
    std::string error;
    CHECK(Profile::Load(path, error).windows.empty() && error.empty());
    CHECK(Profile::Load(path, error).interfaceStyle == "haiku");
    {
        // What was saved can be read, also at and above every limit.
        Profile many;
        WindowSession full;
        for (int i = 0; i < 1300; ++i) full.tabs.push_back({"https://example.com/" + std::to_string(i), std::to_string(i)});
        full.tabs[700] = {"data:image/png;base64," + std::string(100000, 'A'), "Picture"};
        full.tabs[701].title = std::string(70000, 't');
        full.tabs[702].title = "cut in a letter \xE6\xB5";
        full.selected = 1299;
        full.pinned = 1;
        full.groups = {{"Late", "blue", false}};
        full.tabGroups.assign(1300, 0);
        full.tabGroups[1200] = 1;
        many.windows.assign(80, WindowSession {{{"https://one.example/", "One"}}, 0});
        many.windows.push_back(full);
        many.RecordClosedSession(full.tabs, true, 0);
        CHECK(!many.closedSessions.empty());
        uint64_t batch = 0;
        for (int i = 0; i < 1300; ++i) many.RecordClosedSession({full.tabs[i]}, false, i, &batch);
        many.homeURL = "https://home.example/" + std::string(70000, 'h');
        for (int i = 0; i < 12000; ++i) {
            const auto host = "h" + std::to_string(i) + ".example";
            many.siteZoom[host] = 1.5;
            many.unpinnedExtensions.insert(host);
            many.SetSitePermission("camera", "https://" + host, true);
            if (i < 1200) many.TrustCertificate({host, std::string(64, 'a'), "", 1});
            many.history.push_back({"https://" + host + "/", i == 5 ? std::string(70000, 't') : host, 1});
            many.AddBookmark({"https://" + host + "/", i == 5 ? std::string(70000, 't') : host}, false);
        }
        many.AddBookmark({"javascript:" + std::string(60000, 'j'), "Long"}, false);
        many.AddBookmark({"javascript:" + std::string(70000, 'j'), "Longer"}, false);
        CHECK(many.Save(path, error));
        const auto read = Profile::Load(path, error);
        CHECK(error.empty() && read.windows.size() == 81);
        const auto& window = read.windows.back();
        CHECK(window.tabs.size() == 1300 && window.selected == 1299 && window.tabs[1299].title == "1299" && window.tabGroups[1200] == 1);
        CHECK(window.tabs[700].url == "summit:home" && window.tabs[701].url == "summit:home" && window.tabs[703].title == "703"
            && window.tabs[702].title.rfind("cut in a letter ", 0) == 0);
        CHECK(read.closedSessions.size() == many.closedSessions.size() && !read.closedSessions.empty());
        CHECK(read.siteZoom.size() == 5000 && read.unpinnedExtensions.size() == 1000 && read.trustedCertificates.size() == 1000
            && read.sitePermissions.at("camera").size() == 10000);
        CHECK(read.history.size() == 2000 && read.history[5].title == "h6.example" && read.bookmarks.Count() > 9900 && read.homeURL != many.homeURL);
        // More than a file may have: the oldest visits go, the rest is saved.
        for (auto& page : many.history) page.url += std::string(9000, 'u');
        CHECK(many.Save(path, error) && std::filesystem::file_size(path) <= 64 * 1024 * 1024);
        CHECK(Profile::Load(path, error).windows.size() == 81 && error.empty());
        std::filesystem::remove(path);
    }
    Profile profile;
    profile.windows = {{{{"https://example.com/", "Example"}, {"summit:home", "Start Page"}}, 1, {10, 20, 810, 620}, true},
        {{{"https://second.example/", "Second"}}, 0}};
    CHECK(!profile.recentTabOrder);
    profile.recentTabOrder = true;
    profile.windows.front().pinned = 1;
    profile.windows.front().pinTargets = {"https://example.com/inbox"};
    profile.windows.back().pinned = 1; // Older session with no target.
    profile.interfaceStyle = "safari";
    profile.searchEngine = "bing";
    profile.userAgent = "firefox-macos";
    profile.siteZoom = {{"example.com", 1.5}, {"file", 0.8}};
    profile.unpinnedExtensions = {"ext-1", "ext-2"};
    CHECK(profile.RememberExtensionActionArea("tabs-action", "tabstrip"));
    CHECK(!profile.RememberExtensionActionArea("tabs-action", "navbar"));
    CHECK(profile.RememberExtensionActionArea("menu-action", "menupanel"));
    CHECK(profile.SetExtensionActionPinned("menu-action", true));
    // Tab groups: the second tab in a collapsed, named group.
    profile.windows[0].groups = {{"Reading", "green", true}};
    profile.windows[0].tabGroups = {0, 1};
    const std::string routerCertificate(64, 'a');
    CHECK(profile.TrustCertificate({"Router.LAN", std::string(64, 'A'), "/CN=UniFi", 100}));
    // Accepted again: the same entry, its week from the later date (#409).
    CHECK(profile.TrustCertificate({"router.lan", routerCertificate, "", 200}));
    CHECK(!profile.TrustCertificate({"router.lan", routerCertificate, "", 150}));
    CHECK(!summit::TrustedCertificateExpired(profile.trustedCertificates[0], 200 + summit::kTrustedCertificateLifetime));
    CHECK(summit::TrustedCertificateExpired(profile.trustedCertificates[0], 201 + summit::kTrustedCertificateLifetime));
    CHECK(summit::TrustedCertificateExpired({"nas.lan", routerCertificate, "", 0}, 1000));
    CHECK(profile.TrustCertificate({"router.lan", std::string(64, 'b'), "", 300}));
    CHECK(profile.trustedCertificates.size() == 2 && profile.trustedCertificates[0].host == "router.lan"
        && profile.trustedCertificates[0].sha256 == routerCertificate);
    // What a request of Summit's own may accept: this host's, not lapsed.
    CHECK(profile.AcceptedCertificates("router.lan", 300) == std::vector<std::string>({routerCertificate, std::string(64, 'b')}));
    CHECK(profile.AcceptedCertificates("router.lan", 201 + summit::kTrustedCertificateLifetime) == std::vector<std::string>({std::string(64, 'b')}));
    CHECK(profile.AcceptedCertificates("nas.lan", 300).empty() && profile.AcceptedCertificates("", 300).empty());
    profile.AddBookmark({"https://webkit.org", "WebKit — 浏览器"}, false);
    profile.Visit({"https://example.com/", "First title"});
    profile.Visit({"https://webkit.org/", "WebKit"});
    profile.Visit({"https://example.com/", "Updated title"});
    CHECK(!profile.Visit({"file:///boot/home/private", "Local file"}));
    CHECK(profile.history.size() == 2);
    CHECK(profile.history.front().title == "Updated title");
    CHECK(profile.history.front().visited > 0);
    CHECK(profile.history.front().visits == 2 && profile.history.back().visits == 1);
    profile.AddBookmark({"https://bar.example/", "Bar"}, true);
    profile.AddBookmark({"https://webkit.org", "ignored"}, true);
    CHECK(profile.bookmarks.Count() == 2 && profile.bookmarks.OnBar("https://webkit.org")
        && profile.bookmarks.FindURL("https://webkit.org")->title == "WebKit — 浏览器");
    CHECK(profile.SetSitePermission("notifications", "https://github.com", true));
    CHECK(!profile.SetSitePermission("notifications", "https://github.com", true));
    CHECK(profile.SetSitePermission("geolocation", "https://maps.example:8443", false));
    CHECK(profile.SetSitePermission("protected-media", "https://video.example", true));
    CHECK(profile.SetSitePermission("protected-media", "https://video.example", std::nullopt));
    CHECK(!profile.SetSitePermission("unknown-permission", "https://github.com", true));
    CHECK(profile.SetSitePermission("camera", "https://github.com", true));
    CHECK(profile.SetSitePermission("microphone", "https://github.com", false));
    CHECK(!profile.SetSitePermission("notifications", "https://github.com/path", true));
    CHECK(!profile.SetSitePermission("notifications", "javascript:alert(1)", true));
    CHECK(!profile.SetSitePermission("notifications", "https://", true));
    CHECK(profile.SetSitePermission("notifications", "http://old.example", true));
    CHECK(profile.SetSitePermission("notifications", "http://old.example", std::nullopt));
    CHECK(!profile.SetSitePermission("notifications", "http://old.example", std::nullopt));
    // Answers for a time (#344): replaced by a lasting one, dropped when due.
    CHECK(profile.SetSitePermission("camera", "https://call.example", true, 2000));
    CHECK(profile.SitePermissionUntil("camera", "https://call.example") == 2000);
    CHECK(!profile.SetSitePermission("camera", "https://call.example", true, 2000));
    CHECK(profile.SetSitePermission("camera", "https://call.example", true, 3000));
    CHECK(profile.DropExpiredSitePermissions(2999).empty());
    CHECK(profile.DropExpiredSitePermissions(3000).size() == 1 && !profile.sitePermissions["camera"].count("https://call.example"));
    CHECK(profile.SetSitePermission("camera", "https://call.example", false, 4000));
    CHECK(profile.SetSitePermission("camera", "https://call.example", false));
    CHECK(profile.SitePermissionUntil("camera", "https://call.example") == 0 && profile.DropExpiredSitePermissions(5000).empty());
    CHECK(profile.SetSitePermission("camera", "https://call.example", std::nullopt));
    // Storage access is answered for a site pair (#141).
    CHECK(profile.SetSitePermission("storage-access", "news.example comments.example", true));
    CHECK(!profile.SetSitePermission("storage-access", "https://news.example", true));
    CHECK(!profile.SetSitePermission("storage-access", "news.example  comments.example", true));
    CHECK(!profile.SetSitePermission("notifications", "news.example comments.example", true));
    CHECK(CrossSiteCookieSite(" https://Login.Microsoftonline.com:443/common?x ") == "login.microsoftonline.com");
    CHECK(CrossSiteCookieSite("www.example.com") == "example.com" && CrossSiteCookieSite("teams.microsoft.com") == "teams.microsoft.com");
    CHECK(CrossSiteCookieSite("").empty() && CrossSiteCookieSite("bad host").empty() && CrossSiteCookieSite("a..b").empty());
    CHECK(profile.preventCrossSiteTracking);
    profile.preventCrossSiteTracking = false;
    profile.crossSiteCookieSites.insert("teams.microsoft.com");
    CHECK(profile.contentBlocking == "standard" && profile.contentBlockingOff.empty() && !profile.contentBlockingNoticeShown);
    profile.contentBlocking = "aggressive";
    profile.contentBlockingOff.insert("news.example");
    profile.contentBlockingNoticeShown = true;
    CHECK(profile.fingerprintingProtection && profile.fingerprintingOff.empty());
    profile.fingerprintingProtection = false;
    profile.fingerprintingOff.insert("maps.example");
    CHECK(!profile.fingerprintingBlendIn && profile.deviceAccess && profile.WebRTCIPPolicyValue() == 1);
    CHECK(!profile.vpnTimeZoneLookup);
    profile.fingerprintingBlendIn = true;
    profile.vpnTimeZoneLookup = true;
    profile.deviceAccess = false;
    CHECK(!profile.SetWebRTCIPPolicy("invalid") && profile.WebRTCIPPolicyValue() == 1);
    CHECK(profile.SetWebRTCIPPolicy("default") && profile.WebRTCIPPolicyValue() == 0);
    SetExtensionPrivacyValues(R"({"network.webRTCIPHandlingPolicy":"disable_non_proxied_udp","controllers":{"network.webRTCIPHandlingPolicy":"One"}})",
        R"({"network.webRTCIPHandlingPolicy":"default_public_interface_only","controllers":{"network.webRTCIPHandlingPolicy":"One"}})");
    CHECK(WebRTCIPPolicyInForce(profile, false) == 3 && WebRTCIPPolicyInForce(profile, true) == 2);
    SetExtensionPrivacyValues("{}", "{}");
    CHECK(WebRTCIPPolicyInForce(profile, false) == 0);
    profile.network.proxy.mode = "manual";
    profile.network.proxy.http = "http://127.0.0.1:8080";
    CHECK(WebRTCIPPolicyInForce(profile, false) == 3);
    SetExtensionPrivacyValues(R"({"network.webRTCIPHandlingPolicy":"default_public_interface_only","controllers":{"network.webRTCIPHandlingPolicy":"One"}})", "{}");
    CHECK(WebRTCIPPolicyInForce(profile, false) == 3);
    SetExtensionPrivacyValues("{}", "{}");
    profile.network.proxy = {};
    {
        // Values that no extension controls leave the user's own in force.
        Profile own;
        const char* engine = R"({"websites.thirdPartyCookiesAllowed":true,"services.passwordSavingEnabled":true,"services.autofillEnabled":true,"services.autofillAddressEnabled":true,
            "services.autofillCreditCardEnabled":true,"websites.trackingProtectionMode":false,"websites.resistFingerprinting":false,
            "network.webRTCIPHandlingPolicy":"default_public_and_private_interfaces","controllers":{}})";
        own.savePasswords = own.autoFill = false;
        own.preventCrossSiteTracking = own.fingerprintingProtection = true;
        own.contentBlocking = "standard";
        CHECK(own.SetWebRTCIPPolicy("disable_non_proxied_udp"));
        SetExtensionPrivacyValues(engine, engine);
        for (bool privateWindow : { false, true }) {
            CHECK(PreventCrossSiteTrackingInForce(own, privateWindow) && FingerprintingProtectionInForce(own, privateWindow));
            CHECK(!SavePasswordsInForce(own, privateWindow) && !AutoFillInForce(own, privateWindow));
            CHECK(ContentBlockingInForce(own, privateWindow) == "standard" && WebRTCIPPolicyInForce(own, privateWindow) == 3);
        }
        // One that an extension controls counts, for as long as it does.
        SetExtensionPrivacyValues(R"({"websites.thirdPartyCookiesAllowed":true,"services.passwordSavingEnabled":true,"controllers":{"websites.thirdPartyCookiesAllowed":"One"}})", "{}");
        CHECK(!PreventCrossSiteTrackingInForce(own, false) && PreventCrossSiteTrackingInForce(own, true) && !SavePasswordsInForce(own, false));
        CHECK(ExtensionPrivacyController("websites.thirdPartyCookiesAllowed", false) == "One");
        SetExtensionPrivacyValues("{}", "{}");
        CHECK(PreventCrossSiteTrackingInForce(own, false));
    }
    CHECK(profile.SetWebRTCIPPolicy("default_public_interface_only"));
    CHECK(profile.SetProtocolHandler("mailto", mail));
    CHECK(!profile.SetProtocolHandler("mailto", mail));
    CHECK(profile.SetProtocolHandler("irc", {"app", "/boot/apps/Vision/Vision", ""}));
    CHECK(!profile.SetProtocolHandler("https", mail));
    profile.declinedProtocolHandlers["web+demo"].insert("https://demo.example/?url=%s");
    profile.homeURL = "https://home.example/";
    CHECK(!profile.verticalTabs && !profile.verticalTabsCollapsed && !profile.verticalTabsWidth && !profile.extensionSidebarWidth && !profile.addressInSidebar);
    profile.verticalTabs = true;
    profile.verticalTabsCollapsed = true;
    profile.verticalTabsWidth = 264;
    profile.extensionSidebarWidth = 336;
    profile.addressInSidebar = true;
    profile.showBookmarksBar = false;
    profile.showVpnButton = false;
    profile.translation.offer = false;
    profile.translation.autoBlendIn = true;
    profile.translation.target = "zh-Hant";
    profile.translation.always = {"de"};
    profile.translation.never = {"fr"};
    profile.translation.neverSites = {"news.example"};
    profile.translation.history.push_back({"de", "en", "Guten Morgen", "Good morning", 1764800000});
    CHECK(profile.restoreSession);
    profile.restoreSession = false;
    CHECK(!profile.caretBrowsing && !profile.reduceMotion && !profile.increaseContrast && !profile.minimumFontSize && profile.unloadWhenMemoryIsLow);
    profile.reduceMotion = profile.increaseContrast = true;
    profile.minimumFontSize = 14;
    profile.unloadWhenMemoryIsLow = false;
    CHECK(profile.Save(path, error) && error.empty());
    {
        // Whatever one value of the file is, the rest is read.
        auto full = profile;
        full.RecordClosedSession({{"https://closed.example/", "Closed"}}, false, 1);
        full.RecordClosedSession({{"https://a.example/", "A"}, {"https://b.example/", "B"}}, true, 0);
        full.webApps.push_back({"app1", "App", "https://app.example/", "https://app.example/", "app.desktop"});
        full.commandPicks["ne"]["new-tab"] = {2.0, 100};
        full.siteShields["shield.example"] = {};
        full.siteShields["shield.example"].scriptsOff = true;
        full.externalApplications["mailto"].insert("https://mail.example");
        full.homeURL = "https://home.example/";
        const auto whole = nlohmann::json::parse(full.Serialize());
        const std::vector<nlohmann::json> odd = {nullptr, true, -1, 1e300, UINT64_MAX, "", std::string(70000, 'x'), "\xE6", nlohmann::json::array(),
            nlohmann::json::array({1, "a", nullptr, nlohmann::json::object()}), nlohmann::json::object(), {{"a", 1}, {"b", nullptr}, {"c", {{"d", "e"}}}}};
        std::vector<nlohmann::json::json_pointer> places;
        std::function<void(const nlohmann::json&, const nlohmann::json::json_pointer&)> walk = [&](const auto& value, const auto& at) {
            if (!at.empty()) places.push_back(at);
            if (value.is_object()) for (const auto& [key, item] : value.items()) walk(item, at / key);
            if (value.is_array()) for (size_t i = 0; i < std::min<size_t>(value.size(), 3); ++i) walk(value[i], at / i);
        };
        walk(whole, nlohmann::json::json_pointer());
        CHECK(places.size() > 300);
        for (const auto& place : places) {
            const auto name = place.to_string();
            if (name == "/version" || name == "/bookmarks" || name == "/history") continue; // without these it is no profile
            for (const auto& value : odd) {
                auto changed = whole;
                changed[place] = value;
                std::string wrong;
                const auto read = Profile::FromJSON(changed, wrong);
                if (!wrong.empty()) std::cerr << name << ": " << wrong << "\n";
                CHECK(wrong.empty());
                if (name.rfind("/history", 0) != 0) CHECK(read.history.size() == full.history.size());
                if (name.rfind("/windows", 0) != 0) CHECK(read.windows.size() == full.windows.size());
                CHECK(!read.Serialize().empty());
            }
        }
    }
    auto loaded = Profile::Load(path, error);
    CHECK(error.empty() && loaded.windows.size() == 2 && loaded.windows[0].tabs.size() == 2 && loaded.windows[0].selected == 1);
    CHECK(loaded.windows[0].HasFrame() && loaded.windows[0].frame[2] == 810 && !loaded.windows[1].HasFrame());
    CHECK(loaded.windows[0].maximized && !loaded.windows[1].maximized);
    CHECK(loaded.windows[1].tabs.at(0).url == "https://second.example/" && loaded.interfaceStyle == "safari");
    CHECK(loaded.windows[0].groups.size() == 1 && loaded.windows[0].groups[0].title == "Reading" && loaded.windows[0].groups[0].color == "green"
        && loaded.windows[0].groups[0].collapsed && loaded.windows[0].tabGroups == std::vector<uint32_t>({0, 1}));
    CHECK(loaded.windows[1].groups.empty() && loaded.windows[1].tabGroups.empty());
    CHECK(loaded.bookmarks.Pages().at(1).title == "WebKit — 浏览器");
    CHECK(loaded.history.size() == 2 && loaded.history.front().title == "Updated title");
    CHECK(loaded.history.front().visited == profile.history.front().visited);
    CHECK(loaded.history.front().visits == 2 && loaded.history.back().visits == 0);
    CHECK(loaded.bookmarks.Count() == 2 && loaded.bookmarks.Pages()[0].bar && loaded.bookmarks.Pages()[0].url == "https://bar.example/");
    CHECK(loaded.homeURL == "https://home.example/" && !loaded.showBookmarksBar && loaded.verticalTabs && !loaded.restoreSession);
    CHECK(loaded.verticalTabsCollapsed && loaded.verticalTabsWidth == 264 && loaded.extensionSidebarWidth == 336 && loaded.addressInSidebar);
    CHECK(loaded.recentTabOrder && loaded.windows.front().PinTarget(0) == "https://example.com/inbox");
    CHECK(loaded.windows.front().tabs.front().url == "https://example.com/" && loaded.windows.back().PinTarget(0).empty());
    CHECK(!loaded.showVpnButton);
    CHECK(loaded.translation == profile.translation);
    {
        // #334: a site's rule, then the language's, then the offer switch.
        summit::TranslationPreferences rules;
        rules.always = {"de"};
        rules.never = {"fr"};
        rules.neverSites = {"news.example"};
        using summit::TranslationOffer;
        CHECK(summit::DecideTranslation(rules, "de", "shop.example") == TranslationOffer::Automatic);
        CHECK(summit::DecideTranslation(rules, "fr", "shop.example") == TranslationOffer::None);
        CHECK(summit::DecideTranslation(rules, "es", "shop.example") == TranslationOffer::Offer);
        CHECK(summit::DecideTranslation(rules, "de", "news.example") == TranslationOffer::None);
        CHECK(summit::DecideTranslation(rules, "de", "www.news.example") == TranslationOffer::None);
        CHECK(summit::DecideTranslation(rules, "de", "othernews.example") == TranslationOffer::Automatic);
        CHECK(summit::DecideTranslation(rules, "es", "shop.example", true) == TranslationOffer::Offer);
        rules.autoBlendIn = true;
        CHECK(summit::DecideTranslation(rules, "es", "shop.example", true) == TranslationOffer::AutomaticLocal);
        CHECK(summit::DecideTranslation(rules, "es", "shop.example", false) == TranslationOffer::Offer);
        CHECK(summit::DecideTranslation(rules, "de", "shop.example", true) == TranslationOffer::Automatic);
        CHECK(summit::DecideTranslation(rules, "fr", "shop.example", true) == TranslationOffer::None);
        CHECK(summit::DecideTranslation(rules, "es", "sub.news.example", true) == TranslationOffer::None);
        rules.offer = false;
        CHECK(summit::DecideTranslation(rules, "es", "shop.example") == TranslationOffer::None);
        CHECK(summit::DecideTranslation(rules, "es", "shop.example", true) == TranslationOffer::AutomaticLocal);
        CHECK(summit::DecideTranslation(rules, "de", "shop.example") == TranslationOffer::Automatic);
    }
    CHECK(!loaded.caretBrowsing && loaded.reduceMotion && loaded.increaseContrast && loaded.minimumFontSize == 14 && !loaded.unloadWhenMemoryIsLow);
    CHECK(loaded.contentBlocking == "aggressive" && loaded.contentBlockingOff == std::set<std::string>({"news.example"})
        && loaded.contentBlockingNoticeShown);
    CHECK(!loaded.fingerprintingProtection && loaded.fingerprintingOff == std::set<std::string>({"maps.example"}));
    CHECK(loaded.fingerprintingBlendIn && !loaded.deviceAccess && loaded.WebRTCIPPolicyValue() == 2);
    CHECK(loaded.vpnTimeZoneLookup);
    CHECK(!loaded.preventCrossSiteTracking && loaded.crossSiteCookieSites == std::set<std::string>({"teams.microsoft.com"})
        && loaded.sitePermissions.at("storage-access").at("news.example comments.example"));
    CHECK(loaded.sitePermissions.size() == 5 && loaded.sitePermissions["notifications"].size() == 1
        && loaded.sitePermissions["notifications"]["https://github.com"]
        && !loaded.sitePermissions["geolocation"]["https://maps.example:8443"]
        && loaded.sitePermissions.at("camera").at("https://github.com")
        && !loaded.sitePermissions.at("microphone").at("https://github.com"));
    CHECK(loaded.protocolHandlers == profile.protocolHandlers);
    CHECK(loaded.declinedProtocolHandlers == profile.declinedProtocolHandlers);
    CHECK(loaded.RemoveProtocolHandler("mailto") && !loaded.RemoveProtocolHandler("mailto"));
    CHECK(loaded.RemoveProtocolHandler("web+demo") && loaded.declinedProtocolHandlers.empty());
    CHECK(loaded.searchEngine == "bing" && loaded.siteZoom.size() == 2 && loaded.siteZoom["example.com"] == 1.5);
    CHECK(loaded.userAgent == "firefox-macos");
    for (const auto& preset : UserAgentPresets()) {
        profile.userAgent = preset.id;
        CHECK(profile.Save(path, error));
        CHECK(Profile::Load(path, error).userAgent == preset.id && error.empty());
    }
    CHECK(loaded.ExtensionActionArea("tabs-action") == "tabstrip");
    CHECK(loaded.ExtensionActionArea("menu-action") == "navbar");
    CHECK(loaded.ExtensionActionArea("ext-1") == "menupanel");
    CHECK(loaded.unpinnedExtensions == std::set<std::string>({"ext-1", "ext-2"}));
    CHECK(loaded.trustedCertificates.size() == 2 && loaded.trustedCertificates[0].subject == "/CN=UniFi"
        && loaded.trustedCertificates[0].added == 200 && loaded.trustedCertificates[1].sha256 == std::string(64, 'b'));
    CHECK(loaded.RemoveBookmark("https://bar.example/") && !loaded.RemoveBookmark("https://bar.example/"));
    CHECK(!loaded.bookmarks.Contains("https://bar.example/") && loaded.bookmarks.Contains("https://webkit.org"));
#ifndef _WIN32
    struct stat mode{};
    CHECK(stat(path.c_str(), &mode) == 0 && (mode.st_mode & 0777) == 0600);
#endif
    profile.windows = {{{{"https://different.example/", "Replacement"}}, 999}};
    CHECK(profile.Save(path, error));
    loaded = Profile::Load(path, error);
    CHECK(loaded.windows.size() == 1 && loaded.windows[0].tabs[0].title == "Replacement" && loaded.windows[0].selected == 0);
    // AutoFill (#149): addresses keep their fields; damaged or duplicate entries are dropped.
    CHECK(loaded.autoFill && loaded.autoFillAddresses.empty());
    profile.autoFill = false;
    profile.autoFillAddresses = {{"a1", "Jane", "Doe", "Example Ltd", "1 Main Street\nUnit 4", "Springfield", "IL", "62701",
        "US", "jane@example.com", "+1 555 0100", 1700000000}, {"a2", "", "", "", "", "", "", "", "", "max@example.com", "", 0}};
    CHECK(profile.Save(path, error));
    loaded = Profile::Load(path, error);
    CHECK(error.empty() && !loaded.autoFill && loaded.autoFillAddresses == profile.autoFillAddresses);
    {
        const auto entries = autofill::AddressEntries(loaded.autoFillAddresses, { "name", "email" }, "email");
        CHECK(entries.size() == 2 && entries.front().match == "max@example.com");
        CHECK(autofill::Filtered(entries, "JANE", false) == std::vector<size_t>{ 1 });
        const auto chosen = autofill::ValuesForKeys(entries.back().values, "address", { "name", "email" });
        const auto submitted = autofill::AddressFromJSON(nlohmann::json::parse(chosen));
        CHECK(submitted.givenName == "Jane" && submitted.familyName == "Doe" && submitted.street.empty());
        CHECK(autofill::AddressWorthSaving(submitted) && autofill::AddressCovers(loaded.autoFillAddresses.front(), submitted));
        CHECK(autofill::Filtered(autofill::HistoryEntries({ "Jane", "Janet" }), "Jane", true) == std::vector<size_t>{ 1 });
    }
    { std::ofstream out(path); out << R"({"version":1,"tabs":[],"selected":0,"bookmarks":[],"history":[],"autoFillAddresses":[)"
        R"({"id":"x1","city":"Berlin"},{"id":"x1","city":"Paris"},{"id":"bad id","city":"Rome"},{"city":"Oslo"},7]})"; }
    loaded = Profile::Load(path, error);
    CHECK(error.empty() && loaded.autoFillAddresses.size() == 1 && loaded.autoFillAddresses[0].city == "Berlin");
    profile.autoFill = true;
    profile.autoFillAddresses.clear();
    // A profile written by a build without windows restores as one window.
    { std::ofstream out(path); out << R"({"version":1,"tabs":[{"url":"https://old.example/","title":"Old"}],"selected":0,)"
        R"("bookmarks":[],"history":[],"interfaceStyle":"nonsense"})"; }
    loaded = Profile::Load(path, error);
    CHECK(error.empty() && loaded.windows.size() == 1 && loaded.windows[0].tabs[0].url == "https://old.example/");
    CHECK(loaded.userAgent == "default");
    CHECK(!loaded.verticalTabs && !loaded.verticalTabsCollapsed && !loaded.recentTabOrder && loaded.interfaceStyle == "haiku" && loaded.searchEngine == "duckduckgo" && loaded.siteZoom.empty()
        && loaded.unpinnedExtensions.empty());
    // Unknown engines and unusable zoom entries fall back instead of failing the profile.
    { std::ofstream out(path); out << R"({"version":1,"tabs":[],"selected":0,"bookmarks":[],"history":[],)"
        R"("searchEngine":"altavista","userAgent":"unrecognised","siteZoom":{"a.example":7,"b.example":1.2,"":1.1},)"
        R"("trustedCertificates":[{"host":"","sha256":"00"},{"host":"nas.lan","sha256":"not hex"},)"
        R"({"host":"nas.lan","sha256":")" << std::string(64, 'c') << R"("}]})"; }
    loaded = Profile::Load(path, error);
    CHECK(error.empty() && loaded.searchEngine == "duckduckgo" && loaded.siteZoom.size() == 1 && loaded.siteZoom["b.example"] == 1.2);
    CHECK(loaded.userAgent == "default");
    CHECK(loaded.trustedCertificates.size() == 1 && loaded.trustedCertificates[0].host == "nas.lan"
        && loaded.trustedCertificates[0].subject.empty());
    { std::ofstream out(path); out << "{broken"; }
    loaded = Profile::Load(path, error);
    CHECK(!error.empty() && loaded.windows.empty());
    CHECK(std::filesystem::file_size(path) == 7);
    CHECK(!profile.Save(path / "impossible.json", error) && !error.empty());
    CHECK(std::filesystem::file_size(path) == 7);

    // The shield panel's choices per site (#319): "siteShields" keeps only
    // what a site chose and is read back tolerantly; the blocker's and
    // cross-site cookies' sites stay in their own lists.
    {
        Profile shields;
        SiteShieldChoices choices;
        CHECK(ApplyShieldChange(choices, "shields", 0) && choices.shields.off);
        CHECK(ApplyShieldChange(choices, "content-blocker", 2) && choices.shields.blocking == "aggressive" && !choices.blockerOff);
        CHECK(ApplyShieldChange(choices, "javascript", 0) && ApplyShieldChange(choices, "https-only", 1)
            && ApplyShieldChange(choices, "cookie-notices", 0) && ApplyShieldChange(choices, "cross-site-cookies", 1));
        CHECK(choices.shields.scriptsOff && choices.shields.httpsOnly && choices.shields.cookieNoticesShown && choices.crossSiteCookies);
        CHECK(!ApplyShieldChange(choices, "notifications", 1));
        CHECK(shields.SetShieldChoices("https://www.News.example/article", choices));
        CHECK(!shields.SetShieldChoices("news.example", choices));
        CHECK(!shields.SetShieldChoices("bad host", choices));
        CHECK(shields.crossSiteCookieSites.count("news.example") && shields.siteShields.size() == 1);
        SiteShieldChoices off;
        CHECK(ApplyShieldChange(off, "content-blocker", 0) && off.blockerOff && off.shields.blocking.empty());
        CHECK(shields.SetShieldChoices("tracker-heavy.example", off) && shields.contentBlockingOff.count("tracker-heavy.example")
            && !shields.siteShields.count("tracker-heavy.example"));
        CHECK(shields.ShieldSites() == std::set<std::string>({"news.example", "tracker-heavy.example"}));
        // Shields down turn the protections off whatever else the site
        // chose; scripts and HTTPS-only keep their choice.
        auto policies = ShieldSitePolicies(choices);
        std::map<std::string, int32_t> policy(policies.begin(), policies.end());
        CHECK(policy.size() == 9 && policy["extensions"] == -1 && policy["hardened"] == -1 && policy["content-blocker"] == 0 && policy["cross-site-cookies"] == 1 && policy["fingerprinting"] == 0
            && policy["cookie-notices"] == 0 && policy["annoyances"] == 0 && policy["javascript"] == 0 && policy["https-only"] == 1);
        CHECK(ApplyShieldChange(choices, "shields", -1) && !choices.shields.off);
        policies = ShieldSitePolicies(choices);
        policy = std::map<std::string, int32_t>(policies.begin(), policies.end());
        CHECK(policy["content-blocker"] == 2 && policy["annoyances"] == -1 && policy["fingerprinting"] == -1 && policy["cookie-notices"] == 0);
        for (const auto& item : ShieldSitePolicies(SiteShieldChoices())) CHECK(item.second == -1);
        // Hardened mode (#456): on for the site, off despite everywhere, the default.
        {
            SiteShieldChoices hardened;
            CHECK(ApplyShieldChange(hardened, "hardened", 1) && hardened.shields.hardened && !hardened.empty());
            const auto hardenedPolicy = [](const SiteShieldChoices& item) {
                for (const auto& [name, state] : ShieldSitePolicies(item))
                    if (name == "hardened") return state;
                return -2;
            };
            CHECK(hardenedPolicy(hardened) == 1);
            CHECK(ApplyShieldChange(hardened, "hardened", 0) && hardened.shields.hardenedOff && !hardened.shields.hardened);
            CHECK(hardenedPolicy(hardened) == 0);
            CHECK(ApplyShieldChange(hardened, "hardened", -1) && hardened.empty());
            CHECK(ApplyShieldChange(hardened, "hardened", 1) && shields.SetShieldChoices("hard.example", hardened));
        }
        CHECK(shields.Save(path, error));
        auto read = Profile::Load(path, error);
        CHECK(error.empty() && read.siteShields == shields.siteShields
            && read.ShieldChoices("news.example") == shields.ShieldChoices("news.example"));
        CHECK(read.ShieldChoices("news.example").shields.off && read.ShieldChoices("tracker-heavy.example").blockerOff
            && read.ShieldChoices("other.example").empty() && read.ShieldChoices("hard.example").shields.hardened);
        // Forgetting a site takes every choice of it.
        SiteShieldChoices forgotten = read.ShieldChoices("news.example");
        CHECK(ApplyShieldChange(forgotten, "forget", -1) && forgotten.empty());
        CHECK(read.SetShieldChoices("news.example", forgotten) && read.ShieldSites() == std::set<std::string>({"hard.example", "tracker-heavy.example"})
            && read.crossSiteCookieSites.empty());
        // Unusable sites and values, and fields a newer Summit may add, do
        // not fail the profile.
        { std::ofstream out(path); out << R"({"version":1,"tabs":[],"selected":0,"bookmarks":[],"history":[],"siteShields":{)"
            R"("WWW.Example.com":{"blocking":"aggressive","future":{"x":1},"off":"yes"},"bad host":{"off":true},)"
            R"("empty.example":{},"scripts.example":{"scriptsOff":true,"blocking":"off"},"list.example":[1]}})"; }
        read = Profile::Load(path, error);
        CHECK(error.empty() && read.siteShields.size() == 2 && read.siteShields.count("example.com")
            && read.siteShields["example.com"].blocking == "aggressive" && !read.siteShields["example.com"].off
            && read.siteShields["scripts.example"].scriptsOff && read.siteShields["scripts.example"].blocking.empty());
        // A site without choices is not written.
        read.siteShields["quiet.example"] = SiteShields();
        CHECK(read.Save(path, error));
        std::ifstream written(path);
        const std::string text((std::istreambuf_iterator<char>(written)), std::istreambuf_iterator<char>());
        CHECK(text.find("quiet.example") == std::string::npos && text.find("\"siteShields\"") != std::string::npos);
    }
    // Tracking parameters removed and redirectors skipped (#324, #326) are listed, not counted as stopped.
    {
        PageProtections page;
        CHECK(page.Add("parameters", "https://shop.example/", "2", ""));
        CHECK(page.Add("redirect", "redirectingat.com", "", ""));
        CHECK(page.Add("redirect", "redirectingat.com", "", ""));
        CHECK(page.parameters == 2 && page.redirectsSkipped.size() == 1 && page.Stopped() == 0 && !page.Empty());
    }
    // Unfamiliar-site hardening (#517) is an exact-host exception derived
    // from current records. User choices still include subdomains.
    {
        Profile p;
        const std::string url = "https://example.org/a";
        CHECK(!p.hardenUnfamiliar && !p.HardeningFor(url).enabled);
        p.hardenUnfamiliar = true;
        CHECK(p.HardeningFor(url).enabled && p.HardeningFor(url).unfamiliar);
        CHECK(p.Visit({ url }, 86401) && p.Visit({ url }, 86402));
        CHECK(p.Visit({ "https://example.org/b" }, 86403));
        CHECK(p.HardeningFor(url).enabled);
        CHECK(p.VisitDownload({ url }, 172801000000));
        CHECK(p.HardeningFor(url).enabled);
        CHECK(p.Visit({ "http://EXAMPLE.ORG:8080/c" }, 172802));
        CHECK(!p.HardeningFor(url).enabled && p.HardeningFor("https://child.example.org/").enabled);
        const std::set<std::string> privateHosts;
        CHECK(p.HardeningFor(url, &privateHosts).enabled);
        CHECK(p.Save(path, error));
        auto saved = Profile::Load(path, error);
        CHECK(error.empty() && saved.hardenUnfamiliar && !saved.hardenedEverywhere && !saved.HardeningFor(url).enabled);
        p.history.clear();
        CHECK(p.HardeningFor(url).enabled);
        p.history = { { url, "", 172802 } };
        p.history.front().earlier = { 86401 };
        CHECK(!p.HardeningFor(url).enabled);
        p.history.clear();
        p.bookmarks.AssignPages({ { "https://www.example.org/" }, { "file:///foo" }, { "https://child.example.org/" } });
        CHECK(p.HardeningFor(url).enabled && !p.HardeningFor("https://www.example.org/").enabled);
        CHECK(p.FamiliarHosts().size() == 2 && !p.HardeningFor("https://child.example.org/").enabled);
        p.siteShields["example.org"].hardened = true;
        CHECK(p.HardeningFor("https://child.example.org/").enabled && !p.HardeningFor(url).unfamiliar);
        p.siteShields["child.example.org"].hardenedOff = true;
        auto policy = p.HardeningFor("https://child.example.org/");
        CHECK(!policy.enabled && policy.defaultOn);
        p.siteShields.clear();
        p.bookmarks.AssignPages({});
        CHECK(p.HardeningFor("https://www.example.org/").enabled);
        p.hardenedEverywhere = true;
        CHECK(p.Save(path, error));
        saved = Profile::Load(path, error);
        CHECK(saved.hardenedEverywhere && !saved.hardenUnfamiliar);
    }
    // The access ledger (#471): surfaces per script site, once each; three make the label.
    {
        PageProtections page;
        bool attempt = true;
        CHECK(page.AddRead("https://cdn.fp.example/agent.js", "canvas", &attempt) && !attempt);
        CHECK(page.AddRead("https://api.fp.example/v3.js", "canvas"));
        CHECK(page.AddRead("https://cdn.fp.example/agent.js", "webgl"));
        CHECK(!page.AddRead("https://cdn.fp.example/agent.js", "battery"));
        CHECK(page.Fingerprinters() == 0);
        CHECK(page.AddRead("https://cdn.fp.example/agent.js", "audio", &attempt) && attempt);
        CHECK(page.AddRead("https://api.fp.example/v3.js", "audio", &attempt) && !attempt);
        CHECK(page.AddRead("https://news.example/app.js", "hardware"));
        CHECK(page.readers.size() == 2 && page.readers[0].surfaces.size() == 3 && page.Fingerprinters() == 1);
        CHECK(page.ReadersText() == "fp.example — Possible fingerprinting · canvas, WebGL, audio\nnews.example — processor count");
        CHECK(page.AddRead("https://cdn.fp.example/other.js", "voices", &attempt) && !attempt);
        CHECK(page.AddRead("https://news.example/app.js", "voices", &attempt) && !attempt);
        CHECK(page.AddRead("https://news.example/app.js", "canvas", &attempt) && attempt);
        CHECK(!page.AddRead("https://news.example/app.js", "unknown", &attempt) && !attempt);
        CHECK(page.Fingerprinters() == 2 && page.readers[1].Description().find("speech voices") != std::string::npos);
        CHECK(page.Stopped() == 0 && !page.Empty());
        page.Clear();
        CHECK(page.Fingerprinters() == 0 && page.ReadersText().empty() && page.Empty());
    }
    // Site choices of #324 and #328 survive the profile and the shield change messages.
    {
        SiteShieldChoices choices;
        CHECK(ApplyShieldChange(choices, "link-tracking", 0) && choices.shields.linkTrackingKept);
        CHECK(ApplyShieldChange(choices, "forget-on-close", 1) && choices.shields.forgetOnClose && !choices.shields.keepSignedIn);
        CHECK(ApplyShieldChange(choices, "forget-on-close", 0) && !choices.shields.forgetOnClose && choices.shields.keepSignedIn);
        CHECK(ApplyShieldChange(choices, "forget-on-close", -1) && choices.shields.empty() == false);
        CHECK(ApplyShieldChange(choices, "link-tracking", -1) && choices.shields.empty());
        Profile profile;
        profile.siteShields["kept.example"].keepSignedIn = true;
        profile.siteShields["gone.example"].forgetOnClose = true;
        profile.removeTrackingParameters = false;
        profile.clearOnQuit = { "cookies", "history" };
        profile.clearFormsOnQuit = true;
        profile.network.proxy = { .mode = "manual", .socks = "127.0.0.1:9050", .bypass = "localhost" };
        profile.network.dns.mode = "provider";
        profile.containerProxies[7] = { .mode = "manual", .http = "p.example:3128", .bypass = "" };
        CHECK(!profile.OwnPrivateProxy() && profile.WebRTCIPPolicyValue(true) == 3);
        profile.privateProxy = { .mode = "manual", .socks = "127.0.0.1:9150", .bypass = "" };
        profile.network.proxy.mode = "none";
        CHECK(profile.OwnPrivateProxy() && profile.WebRTCIPPolicyValue(true) == 3 && profile.WebRTCIPPolicyValue() == 1);
        profile.network.proxy.mode = "manual";
        const auto path = std::filesystem::temp_directory_path() / ("summit-link-privacy-" + std::to_string(getpid()) + ".json");
        std::string error;
        CHECK(profile.Save(path, error));
        const Profile copy = Profile::Load(path, error);
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        CHECK(error.empty() && copy.siteShields.at("kept.example").keepSignedIn && copy.siteShields.at("gone.example").forgetOnClose
            && !copy.removeTrackingParameters && copy.clearOnQuit == profile.clearOnQuit && copy.clearFormsOnQuit && copy.network == profile.network
            && copy.containerProxies == profile.containerProxies && copy.privateProxy == profile.privateProxy);
    }
    // What a page's shield panel lists (#319): counts by kind, requests by site.
    {
        PageProtections page;
        CHECK(page.Empty() && page.Stopped() == 0);
        CHECK(page.Add("blocked", "https://ads.tracker.example/a.js", "summit-network-1", ""));
        CHECK(page.Add("blocked", "https://cdn.tracker.example/b.js", "summit-network-1", ""));
        CHECK(page.Add("redirected", "https://www.analytics.example/ga.js", "summit-network-2", ""));
        CHECK(page.Add("cloaked", "https://metrics.news.example/c", "", "news.tracker.example"));
        CHECK(page.Add("cookies", "https://www.social.example/like", "", ""));
        CHECK(page.Add("https", "https://news.example/", "", ""));
        CHECK(page.Add("hidden", "https://news.example/", "summit-cookies-hiding", ""));
        CHECK(page.Add("hidden", "https://news.example/", "summit-hiding", ""));
        CHECK(page.Add("hidden", "https://news.example/", "summit-hiding", ""));
        CHECK(!page.Add("unknown", "https://x.example/", "", ""));
        CHECK(page.Stopped() == 4 && page.blocked == 2 && page.redirected == 1 && page.cloaked == 1 && page.cookies == 1
            && page.https == 1 && page.hidden == 3 && page.cookieNoticeHidden
            && page.hidingLists == std::vector<std::string>({"summit-hiding"}));
        // A tracker's hosts are one site, the busiest first.
        CHECK(page.sites.size() == 4 && page.sites[0].site == "tracker.example" && page.sites[0].count == 2
            && page.sites[0].reasons.size() == 1 && page.sites[0].reasons[0].count == 2
            && page.sites[0].reasons[0].list == "summit-network-1");
        const auto news = std::find_if(page.sites.begin(), page.sites.end(), [](const auto& site) { return site.site == "news.example"; });
        CHECK(news != page.sites.end() && news->count == 2 && news->reasons.size() == 2 && news->reasons[0].kind == "cloaked"
            && news->reasons[0].cname == "news.tracker.example" && news->reasons[1].kind == "https");
        page.Clear();
        CHECK(page.Empty() && page.sites.empty() && !page.cookieNoticeHidden);
        // A consent platform stopped by a cookie notice list: no notice shows.
        CHECK(page.Add("blocked", "https://cdn.cookielaw.org/otSDKStub.js", "summit-cookies-network-1", "") && page.cookieNoticeHidden);
        page.Clear();
        CHECK(page.Add("blocked", "https://ads.example/a.js", "summit-network-1", "") && !page.cookieNoticeHidden);
    }

    {
        Profile profile;
        profile.history = {{"https://old.example/", "", 100}, {"https://new.example/", "", 300},
            {"https://other.example/", "", 200}};
        CHECK(profile.Visit({"https://mid.example/", ""}, 200));
        CHECK(profile.history.size() == 4 && profile.history.front().visited == 300
            && profile.history[1].url == "https://mid.example/" && profile.history[2].url == "https://other.example/");
        const auto file = std::filesystem::path(created) / "queued" / "profile.json";
        {
            ProfileWriter writer;
            writer.Schedule(profile, file);
            profile.history.clear();
            CHECK(writer.Flush().empty());
            CHECK(Profile::Load(file, error).history.size() == 4 && error.empty());
            // A queued older revision must never overwrite the deletion or
            // recreate a backup after the removal has been scrubbed.
            CHECK(profile.Visit({"https://temporary.example/", ""}, 400));
            writer.Schedule(profile, file);
            profile.history.clear();
            writer.Schedule(profile, file);
            CHECK(writer.Flush().empty());
            Profile::ScrubBackups(file, [](Profile& copy) { copy.history.clear(); });
            writer.Schedule(profile, file / "invalid");
            CHECK(!writer.Flush().empty());
            profile.homeURL = "https://final.example/";
            writer.Schedule(profile, file);
        }
        auto latest = Profile::Load(file, error);
        CHECK(error.empty() && latest.history.empty() && latest.homeURL == "https://final.example/");
        CHECK(!Profile::Backups(file).empty());
        for (const auto& copy : Profile::Backups(file))
            CHECK(Profile::Load(copy, error).history.empty() && error.empty());
        // What is in memory only is in no file, and stays in the profile.
        {
            ProfileWriter writer;
            writer.BeforeWriting([](Profile& copy) { copy.homeURL = "https://kept.example/"; });
            writer.Schedule(profile, file);
            CHECK(writer.Flush().empty() && profile.homeURL == "https://final.example/");
            CHECK(Profile::Load(file, error).homeURL == "https://kept.example/" && error.empty());
        }
    }

    // A page that the person removed leaves the copy beside the file with the
    // same save, and one of the two is whole at every step of it.
    {
        static std::filesystem::path file;
        static int steps = 0, whole = 0;
        file = std::filesystem::path(created) / "removal" / "profile.json";
        const auto previous = file.parent_path() / "profile.json.1";
        const auto has = [&](const std::filesystem::path& path) {
            const auto copy = Profile::Load(path, error);
            CHECK(error.empty() && copy.bookmarks.OnBar("https://kept.example/"));
            return std::any_of(copy.history.begin(), copy.history.end(), [](const auto& page) { return page.url == "https://page.example/"; });
        };
        Profile profile;
        profile.AddBookmark({"https://kept.example/", "Kept"}, true);
        CHECK(profile.Visit({"https://page.example/", "Page"}, 100) && profile.Save(file, error) && profile.Save(file, error));
        CHECK(has(file) && has(previous));
        ProfileWriter writer;
        CHECK(profile.RemoveSuggestion("https://page.example/"));
        writer.Schedule(profile, file);
        CHECK(writer.Flush().empty() && !has(file) && has(previous)); // as any other save
        profile.Visit({"https://page.example/", "Page"}, 200);
        writer.Schedule(profile, file);
        CHECK(writer.Flush().empty() && has(file));
        CHECK(profile.RemoveSuggestion("https://page.example/"));
        gWriteStepForTests = [] {
            std::string first, second;
            Profile::Load(file, first);
            Profile::Load(std::filesystem::path(file) += ".1", second);
            ++steps;
            whole += (first.empty() && std::filesystem::exists(file)) || (second.empty() && std::filesystem::exists(std::filesystem::path(file) += ".1"));
        };
        writer.Schedule(profile, file, true);
        writer.Schedule(profile, file); // a later one that takes its place
        CHECK(writer.Flush().empty());
        gWriteStepForTests = nullptr;
#ifndef _WIN32
        CHECK(steps > 6);
#endif
        CHECK(whole == steps && !has(file) && !has(previous));
        // The daily copy stays as it was.
        const auto copies = Profile::Backups(file);
        CHECK(copies.size() == 2 && has(copies.back()));
        // While saving fails nothing is lost, and the removal is not forgotten.
        profile.Visit({"https://page.example/", "Page"}, 300);
        writer.Schedule(profile, file);
        CHECK(writer.Flush().empty() && has(file));
        CHECK(profile.RemoveSuggestion("https://page.example/"));
        const auto aside = std::filesystem::path(created) / "removal-aside";
        std::filesystem::rename(file.parent_path(), aside);
        std::ofstream(file.parent_path()) << "not a folder";
        writer.Schedule(profile, file, true);
        CHECK(!writer.Flush().empty());
        std::filesystem::remove(file.parent_path());
        std::filesystem::rename(aside, file.parent_path());
        writer.Schedule(profile, file);
        CHECK(writer.Flush().empty() && !has(file) && !has(previous));
    }

    // #837: a failed save is tried again by itself, told once, and at once by
    // the next change and by Flush().
    {
        const auto folder = std::filesystem::path(created) / "unwritable";
        const auto file = folder / "profile.json";
        const auto block = [&] { std::filesystem::remove_all(folder); std::ofstream(folder) << "not a folder"; };
        std::mutex mutex;
        std::vector<std::string> told;
        const auto heard = [&] { std::lock_guard lock(mutex); return told; };
        const auto until = [](const std::function<bool()>& done) {
            for (int i = 0; i < 1000 && !done(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
            return done();
        };
        block();
        ProfileWriter writer;
        writer.OnTrouble([&](const std::string& reason) { std::lock_guard lock(mutex); told.push_back(reason); });
        Profile profile;
        profile.homeURL = "https://waits.example/";
        const auto revision = writer.Schedule(profile, file);
        CHECK(!writer.Flush().empty());
        bool success = true;
        CHECK(writer.Completed(revision, success) && !success);
        CHECK(!writer.Flush().empty());
        CHECK(until([&] { return heard().size() == 1; }) && !heard()[0].empty());
        // The folder can be written again: no change, no Flush().
        std::filesystem::remove(folder);
        std::filesystem::create_directory(folder);
        CHECK(until([&] { return heard().size() == 2; }) && heard()[1].empty());
        CHECK(Profile::Load(file, error).homeURL == "https://waits.example/" && error.empty());
        CHECK(writer.Flush().empty());
        // The later snapshot takes the failed one's place.
        block();
        writer.Schedule(profile, file);
        CHECK(!writer.Flush().empty());
        std::filesystem::remove(folder);
        std::filesystem::create_directory(folder);
        profile.homeURL = "https://later.example/";
        writer.Schedule(profile, file);
        CHECK(writer.Flush().empty());
        CHECK(Profile::Load(file, error).homeURL == "https://later.example/" && error.empty());
        CHECK(until([&] { return heard().size() == 4; }) && heard()[3].empty());
        // The profile was deleted meanwhile: it does not come back.
        block();
        writer.Schedule(profile, file);
        CHECK(!writer.Flush().empty());
        std::filesystem::remove(folder);
        CHECK(writer.Flush().empty() && !std::filesystem::exists(folder));
        // A folder that could not be made yet is no deleted one.
        const auto later = folder / "deeper" / "profile.json";
        std::ofstream(folder) << "not a folder";
        writer.Schedule(profile, later);
        CHECK(!writer.Flush().empty());
        std::filesystem::remove(folder);
        CHECK(writer.Flush().empty() && Profile::Load(later, error).homeURL == "https://later.example/");
    }

    // #93: every save keeps the file it replaces, and the day's first save a
    // dated copy; a damaged profile loads from the newest readable copy.
    {
        const auto folder = std::filesystem::path(created) / "backups";
        const auto file = folder / "profile.json";
        std::tm noon { }; // 19 October 2026 at noon, local time
        noon.tm_year = 126; noon.tm_mon = 9; noon.tm_mday = 19; noon.tm_hour = 12; noon.tm_isdst = -1;
        const int64_t monday = static_cast<int64_t>(std::mktime(&noon));
        Profile first;
        first.homeURL = "https://first.example/";
        CHECK(first.Save(file, error, monday) && error.empty());
        CHECK(!std::filesystem::exists(folder / "profile.json.1"));
        CHECK(Profile::Backups(file).size() == 1);
        Profile second = first;
        second.homeURL = "https://second.example/";
        CHECK(second.Save(file, error, monday + 60));
        CHECK(Profile::Load(folder / "profile.json.1", error).homeURL == "https://first.example/" && error.empty());
        auto copies = Profile::Backups(file);
        CHECK(copies.size() == 2 && copies[0].filename() == "profile.json.1");
        CHECK(Profile::Load(copies[1], error).homeURL == "https://first.example/");
        // One dated copy a day, for the last kDailyBackups days.
        for (int day = 1; day <= 4; ++day) {
            Profile later = second;
            later.homeURL = "https://day" + std::to_string(day) + ".example/";
            CHECK(later.Save(file, error, monday + day * 86400));
        }
        copies = Profile::Backups(file);
        CHECK(copies.size() == 1 + Profile::kDailyBackups);
        CHECK(Profile::Load(copies[1], error).homeURL == "https://day4.example/");
        CHECK(Profile::Load(copies.back(), error).homeURL == "https://day2.example/");
        CHECK(Profile::Load(file, error).homeURL == "https://day4.example/");
        // Readable: nothing to restore.
        auto load = Profile::LoadOrRestore(file, monday);
        CHECK(load.error.empty() && load.restoredFrom.empty() && load.writable && load.profile.homeURL == "https://day4.example/");
        // Zero-filled, as BFS leaves a file whose blocks never reached the disk.
        { std::ofstream out(file, std::ios::binary); out << std::string(4096, '\0'); }
        load = Profile::LoadOrRestore(file, monday + 5 * 86400);
        CHECK(!load.error.empty() && load.writable && load.restoredFrom == folder / "profile.json.1");
        CHECK(load.profile.homeURL == "https://day3.example/" && load.restoredTime > 0);
        CHECK(!std::filesystem::exists(file) && std::filesystem::exists(load.damagedCopy)
            && load.damagedCopy.filename().string().rfind("profile.damaged-", 0) == 0
            && std::filesystem::file_size(load.damagedCopy) == 4096);
        // Saving goes on.
        CHECK(load.profile.Save(file, error, monday + 5 * 86400));
        CHECK(Profile::Load(file, error).homeURL == "https://day3.example/" && error.empty());
        // Truncated, with the newest copy damaged too: an older one.
        { std::ofstream out(file, std::ios::binary | std::ios::trunc); out << R"({"version":1,"tabs":[)"; }
        { std::ofstream out(folder / "profile.json.1", std::ios::binary | std::ios::trunc); out << "{"; }
        load = Profile::LoadOrRestore(file, monday + 5 * 86400 + 1);
        CHECK(!load.error.empty() && load.writable && load.restoredFrom.filename().string().rfind("profile-backup-", 0) == 0);
        CHECK(load.profile.homeURL == "https://day3.example/");
        // A save cut short between its renames leaves only the copies.
        std::filesystem::remove(file);
        load = Profile::LoadOrRestore(file, monday + 6 * 86400);
        CHECK(!load.error.empty() && !load.restoredFrom.empty() && load.damagedCopy.empty() && load.writable);
        // Nothing readable at all: a fresh profile, the damaged file kept.
        for (const auto& copy : Profile::Backups(file)) std::filesystem::remove(copy);
        { std::ofstream out(file); out << "garbage"; }
        load = Profile::LoadOrRestore(file, monday + 6 * 86400 + 2);
        CHECK(!load.error.empty() && load.restoredFrom.empty() && load.writable && !load.damagedCopy.empty());
        CHECK(load.profile.homeURL.empty() && !std::filesystem::exists(file));
        // Read, with something left out (#896): the file as it was is kept
        // once, and goes with a cleared history like the other copies.
        for (const auto& copy : Profile::DamagedCopies(file)) std::filesystem::remove(copy);
        { std::ofstream out(file); out << R"({"version":1,"tabs":[],"selected":0,"bookmarks":[],"history":[{"url":"https://kept.example/","title":""},{"url":5}]})"; }
        for (int start = 0; start < 3; ++start) {
            load = Profile::LoadOrRestore(file, monday + 6 * 86400 + 10 + start);
            CHECK(load.error.empty() && load.writable && load.damagedCopy.empty() && load.profile.leftOut == 1 && load.profile.history.size() == 1);
        }
        CHECK(Profile::DamagedCopies(file).size() == 1);
        CHECK(load.profile.Save(file, error) && Profile::LoadOrRestore(file, monday + 6 * 86400 + 20).profile.leftOut == 0);
        CHECK(Profile::DamagedCopies(file).size() == 1
            && std::filesystem::file_size(Profile::DamagedCopies(file).front()) < std::filesystem::file_size(file));
        Profile::ScrubBackups(file, [](Profile& copy) { copy.ClearHistory(); });
        CHECK(Profile::DamagedCopies(file).empty());
        // A copy of another day: its tabs go with the history, for a range
        // only when one was used in it or its time is not known.
        {
            WindowSession then, now;
            then.tabs = { { "https://then.example/" }, { "https://then-too.example/" } };
            then.lastUsed = { 1000, 2000 };
            now.tabs = { { "https://now.example/" } };
            const auto after = [&](int64_t since, std::vector<int64_t> used) {
                Profile copy;
                copy.windows = { then };
                copy.windows[0].lastUsed = std::move(used);
                copy.ReplaceTabsUsedSince(since, { now });
                return copy.windows.size() == 1 ? copy.windows[0].tabs[0].url : std::string();
            };
            CHECK(after(0, { 1000, 2000 }) == "https://now.example/" && after(2000, { 1000, 2000 }) == "https://now.example/");
            CHECK(after(2001, { 1000, 2000 }) == "https://then.example/");
            CHECK(after(2001, { 1000 }) == "https://now.example/" && after(2001, { 1000, 0 }) == "https://now.example/");
        }
        // A newer Summit's profile is left as it is, and not written.
        { std::ofstream out(file); out << R"({"version":2,"tabs":[],"selected":0,"bookmarks":[],"history":[]})"; }
        load = Profile::LoadOrRestore(file, monday + 7 * 86400);
        CHECK(!load.error.empty() && !load.writable && load.damagedCopy.empty() && std::filesystem::exists(file));
        // One that cannot be read (#817) is neither moved nor written over: a
        // copy to look at. Held by another program on Windows; elsewhere a
        // link to a folder, which not even root can read as a file.
        std::filesystem::remove(file);
        CHECK(first.Save(folder / "profile.json.1", error, 0, false));
#ifdef _WIN32
        CHECK(second.Save(file, error, 0, false));
        HANDLE held = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        const auto free = [&] { CloseHandle(held); };
#else
        std::filesystem::create_directory_symlink(folder, file);
        CHECK(second.Save(folder / "ready.json", error, 0, false));
        const auto free = [&] { std::filesystem::rename(folder / "ready.json", file); };
#endif
        load = Profile::LoadOrRestore(file, monday + 7 * 86400, std::chrono::milliseconds(120));
        CHECK(!load.error.empty() && !load.writable && load.unreadable && load.damagedCopy.empty() && std::filesystem::exists(file));
        CHECK(!Profile::CanRead(file));
        CHECK(load.restoredFrom == folder / "profile.json.1" && load.profile.homeURL == "https://first.example/");
        // It can be read after a moment: nothing happened.
        std::thread frees([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            free();
        });
        load = Profile::LoadOrRestore(file, monday + 7 * 86400, std::chrono::seconds(20));
        frees.join();
        CHECK(load.writable && !load.unreadable && load.damagedCopy.empty() && std::filesystem::is_regular_file(file) && Profile::CanRead(file));
        CHECK(load.error.empty() && load.restoredFrom.empty() && load.profile.homeURL == "https://second.example/");
        // A first start.
        load = Profile::LoadOrRestore(folder / "new" / "profile.json", monday);
        CHECK(load.error.empty() && load.writable && load.restoredFrom.empty());
    }
    // #93: one Summit per profile folder.
    {
        const auto folder = std::filesystem::path(created) / "locked";
        std::filesystem::create_directories(folder);
        ProfileLock first, second;
        int64_t holder = -1;
        CHECK(first.Take(folder, 1234, holder, error) == ProfileLock::Result::Taken && first.Holds() && error.empty());
        CHECK(second.Take(folder, 99, holder, error) == ProfileLock::Result::Held && holder == 1234 && !second.Holds());
        first.Release();
        CHECK(second.Take(folder, 99, holder, error) == ProfileLock::Result::Taken && second.Holds());
        CHECK(first.Take(folder, 1234, holder, error) == ProfileLock::Result::Held && holder == 99);
        CHECK(first.Take(folder / "missing", 1, holder, error) == ProfileLock::Result::Unsupported && !error.empty());
    }
    // #157: browser profiles, each a profile folder; the default is the folder itself.
    {
        const auto base = std::filesystem::path(created) / "profiles";
        std::filesystem::create_directories(base);
        auto profiles = BrowserProfiles::Load(base);
        CHECK(profiles.entries.size() == 1 && profiles.entries[0].id == "default" && profiles.entries[0].name == "Personal");
        CHECK(BrowserProfiles::Update(base, [](BrowserProfiles& list) {
            list.Add("  Work Stuff ", list.UnusedColor());
            list.Add("work stuff", "nonsense");
            list.Add("Ünïcode!", "red");
            return true;
        }, error));
        profiles = BrowserProfiles::Load(base);
        CHECK(profiles.entries.size() == 4 && profiles.entries[1].id == "workstuff" && profiles.entries[1].name == "Work Stuff");
        CHECK(profiles.entries[1].color == "red" && profiles.entries[2].id == "workstuff2" && profiles.entries[2].color == "blue");
        CHECK(profiles.entries[3].id == "ncode" && profiles.entries[3].name == "Ünïcode!");
        CHECK(BrowserProfiles::Directory(base, "default") == base && BrowserProfiles::Directory(base, "ncode") == base / "Profiles/ncode");
        CHECK(BrowserProfiles::Locate(base / "Profiles/ncode") == std::make_pair(base, std::string("ncode")));
        CHECK(BrowserProfiles::Locate(base / "Profiles/ncode/").first == base);
        CHECK(BrowserProfiles::Locate(base / "Profiles/Bad Name") == std::make_pair(base / "Profiles/Bad Name", std::string("default")));
        CHECK(BrowserProfiles::Locate(base) == std::make_pair(base, std::string("default")));
        CHECK(BrowserProfiles::CleanName(std::string(39, 'a') + "\xc3\xa9x") == std::string(39, 'a'));
        CHECK(BrowserProfiles::CleanName(" \t ").empty());
        CHECK(!profiles.Remove("default") && profiles.Remove("workstuff2") && !profiles.Find("workstuff2"));
        // A deletion is noted until nothing is left (#826), and its folder is no new profile's.
        CHECK(!profiles.BeginDeleting("default") && !profiles.BeginDeleting("nobody") && profiles.BeginDeleting("workstuff") && !profiles.Find("workstuff"));
        CHECK(profiles.Save(base, error));
        profiles = BrowserProfiles::Load(base);
        CHECK(profiles.deleting == std::vector<std::string> { "workstuff" } && profiles.Add("Work Stuff", "red").id == "workstuff2");
        CHECK(profiles.FinishDeleting("workstuff") && !profiles.FinishDeleting("workstuff") && profiles.Add("Work Stuff", "red").id == "workstuff");
        { std::ofstream out(base / "profiles.json"); out << R"({"profiles":[{"id":"a","name":"A"}],"deleting":["a","default","../b",3,"gone","gone"]})"; }
        profiles = BrowserProfiles::Load(base);
        CHECK(profiles.entries.size() == 2 && profiles.deleting == std::vector<std::string> { "gone" });
        // The default profile is always first, never reopened, and a damaged file gives it alone.
        { std::ofstream out(base / "profiles.json"); out << R"({"profiles":[{"id":"a","name":"A","reopen":true},{"id":"default","name":"Me","reopen":true},{"id":"A!"}]})"; }
        profiles = BrowserProfiles::Load(base);
        CHECK(profiles.entries.size() == 2 && profiles.entries[0].id == "default" && profiles.entries[0].name == "Me"
            && !profiles.entries[0].reopen && profiles.entries[1].reopen && profiles.entries[1].color == "blue");
        { std::ofstream out(base / "profiles.json"); out << "{"; }
        CHECK(BrowserProfiles::Load(base).entries.size() == 1);
    }
    // #89, #95: what the error page says, and what is no error.
    CHECK(ClassifyLoadFailure("CurlErrorDomain", 6) == LoadFailure::HostNotFound);
    CHECK(ClassifyLoadFailure("CurlErrorDomain", 5) == LoadFailure::Proxy);
    CHECK(DescribeLoadFailure(LoadFailure::Proxy, "https://www.example.com/a", "").title == "Can't connect to the proxy");
    CHECK(ClassifyLoadFailure("CurlErrorDomain", 97) == LoadFailure::ByProxy);
    CHECK(ClassifyLoadFailure("SummitProxyRefusal", 502) == LoadFailure::ByProxy);
    CHECK(ClassifyLoadFailure("SummitProxy", 5) == LoadFailure::ByProxy);
    CHECK(IsConnectionFailure("SummitNetworkLock", 1) && IsConnectionFailure("SummitNetwork", 3) && !IsConnectionFailure("SummitNetwork", 2));
    CHECK(IsConnectionFailure("SummitProxy", 5));
    CHECK(IsConnectionFailure("SummitProxyRefusal", 502) && !IsConnectionFailure("SummitProxyRefusal", 407));
    CHECK(DescribeLoadFailure(LoadFailure::ByProxy, "https://www.example.com/a", "").title == "Can't connect to www.example.com");
    // #923: through a proxy, what refused or was not found is the proxy.
    CHECK(LoadFailureThrough("", LoadFailure::Refused) == LoadFailure::Refused);
    CHECK(LoadFailureThrough("http://p:1", LoadFailure::Refused) == LoadFailure::Proxy);
    CHECK(LoadFailureThrough("socks5://p:1", LoadFailure::Refused) == LoadFailure::Proxy);
    CHECK(LoadFailureThrough("socks5h://p:1", LoadFailure::HostNotFound) == LoadFailure::Proxy);
    CHECK(LoadFailureThrough("socks5://p:1", LoadFailure::HostNotFound) == LoadFailure::HostNotFound);
    CHECK(LoadFailureThrough("http://p:1", LoadFailure::Reset) == LoadFailure::Reset);
    CHECK(ClassifyLoadFailure("CurlErrorDomain", 7) == LoadFailure::Refused);
    CHECK(ClassifyLoadFailure("SummitProxyScript", 1) == LoadFailure::ProxyScript);
    CHECK(ClassifyLoadFailure("CurlErrorDomain", 56) == LoadFailure::Reset);
    CHECK(ClassifyLoadFailure("CurlErrorDomain", 28) == LoadFailure::TimedOut);
    CHECK(ClassifyLoadFailure("CurlErrorDomain", 35) == LoadFailure::Secure);
    CHECK(ClassifyLoadFailure("SummitSecureDNS", 6) == LoadFailure::SecureDNS);
    CHECK(ClassifyLoadFailure("SummitOnion", 1) == LoadFailure::Onion);
    CHECK(ClassifyLoadFailure("WebKitNetworkError", 305) == LoadFailure::HttpsOnly);
    CHECK(ClassifyLoadFailure("WebKitErrorDomain", 305) == LoadFailure::HttpsOnly);
    CHECK(ClassifyLoadFailure("SummitNetworkLock", 1) == LoadFailure::NetworkLock);
    CHECK(DescribeLoadFailure(LoadFailure::NetworkLock, "https://a.example/", "The VPN is off").explanation == "The VPN is off");
    CHECK(DescribeLoadFailure(LoadFailure::Onion, "http://duckduckgogg42xjoc72x3sjasowoarfbgcmvfimaftt6twagswzczad.onion/", "").title == "This is an onion site");
    CHECK(DescribeLoadFailure(LoadFailure::SecureDNS, "https://a.example/", "").title == "Secure DNS is unavailable");
    CHECK(ClassifyLoadFailure("CurlErrorDomain", 3) == LoadFailure::Other);
    CHECK(ClassifyLoadFailure("WebKitErrorDomain", 204) == LoadFailure::None && IsMediaTakeover("WebKitErrorDomain", 204));
    CHECK(!IsMediaTakeover("CurlErrorDomain", 204) && !IsMediaTakeover("WebKitErrorDomain", 102));
    CHECK(ClassifyLoadFailure("WebKitErrorDomain", 102) == LoadFailure::None);
    CHECK(ClassifyLoadFailure("WebKitNetworkError", 302) == LoadFailure::None);
    CHECK(ClassifyLoadFailure("WebKitErrorDomain", 101) == LoadFailure::Other);
    CHECK(LoadFailureHost("https://user@Example.com:8443/path?q") == "Example.com");
    CHECK(LoadFailureHost("http://[::1]:8080/") == "::1" && LoadFailureHost("about:blank") == "about:blank");
    CHECK(DescribeLoadFailure(LoadFailure::HostNotFound, "https://nowhere.invalid/x", "").title == "Can't find nowhere.invalid");
    CHECK(DescribeLoadFailure(LoadFailure::Offline, "https://a.example/", "").title == "You're offline");
    CHECK(DescribeLoadFailure(LoadFailure::Other, "file:///x", "File does not exist").explanation == "File does not exist");
    {
        // Reading List (#156).
        std::vector<ReadingListItem> list;
        CHECK(AddToReadingList(list, "javascript:alert(1)", "x", 1).empty() && list.empty());
        const auto first = AddToReadingList(list, "https://a.example/one#top", "One", 10);
        const auto second = AddToReadingList(list, "https://a.example/two", "Two", 20);
        CHECK(IsReadingListID(first) && IsReadingListID(second) && first != second && list.size() == 2 && list[0].id == second);
        CHECK(ReadingListArchiveTarget(list, first, "https://a.example/one#other", false) == &list[1]);
        CHECK(!ReadingListArchiveTarget(list, first, "https://a.example/one", true));
        CHECK(!ReadingListArchiveTarget(list, second, "https://a.example/one", false));
        CHECK(!ReadingListArchiveTarget(list, "../x", "https://a.example/one", false));
        auto replaced = list;
        replaced.erase(replaced.begin() + 1);
        CHECK(!ReadingListArchiveTarget(replaced, first, "https://a.example/one", false));
        replaced.push_back({ "1234", "https://a.example/one", "Replacement" });
        CHECK(!ReadingListArchiveTarget(replaced, first, "https://a.example/one", false));
        list[1].read = 30;
        list[1].archived = 30;
        // Again: to the top, unread, the same id and copy.
        CHECK(AddToReadingList(list, "https://a.example/one", "", 40) == first);
        CHECK(list.size() == 2 && list[0].id == first && list[0].read == 0 && list[0].archived == 30 && list[0].title == "One");
        CHECK(FindReadingListURL(list, "https://a.example/two#x") && !FindReadingListURL(list, "https://a.example/three"));
        CHECK(CountUnread(list) == 2 && ReadingListArchiveName(first) == first + ".mhtml");
        {
            const auto folder = std::filesystem::temp_directory_path() / ("summit-offline-" + std::to_string(getpid()));
            std::filesystem::create_directories(folder);
            for (const auto& name : {first + ".mhtml", first + ".mhtml.tmp", second + ".mhtml", std::string("x.mhtml")}) std::ofstream(folder / name) << "x";
            RemoveReadingListArchive(folder, first);
            RemoveReadingListArchive(folder, "x");
            CHECK(!std::filesystem::exists(folder / (first + ".mhtml")) && !std::filesystem::exists(folder / (first + ".mhtml.tmp"))
                && std::filesystem::exists(folder / (second + ".mhtml")) && std::filesystem::exists(folder / "x.mhtml"));
            std::filesystem::remove_all(folder);
        }
        CHECK(!IsReadingListID("../x") && !IsReadingListID("") && !IsReadingListID("ABC"));
        Profile saved;
        saved.readingList = list;
        const auto file = std::filesystem::path(created) / "reading.json";
        std::string error;
        CHECK(saved.Save(file, error));
        const auto loaded = Profile::Load(file, error);
        CHECK(loaded.readingList == list);
        const auto link = ParseReadingListPageLink("summit-reading-list:remove?token=ab12&id=" + first);
        CHECK(link && link->action == "remove" && link->id == first && link->token == "ab12");
        CHECK(!ParseReadingListPageLink("summit-reading-list:remove?token=ab12&id=../x"));
        CHECK(!ParseReadingListPageLink("summit-reading-list:remove?token=ab12"));
        CHECK(!ParseReadingListPageLink("summit-reading-list:delete-all?token=ab12"));
        CHECK(ParseReadingListPageLink("summit-reading-list:clear-read?token=ab12"));
        const auto page = RenderReadingListPage(list, 50, {}, "ab12");
        CHECK(page.find("summit-reading-list:open?token=ab12&amp;id=" + first) != std::string::npos);
        CHECK(page.find("Saved Copy") != std::string::npos && page.find("2 unread") != std::string::npos);
        CHECK(ResolveAddress("summit:reading-list").url == "summit:reading-list");
        CHECK(ResolveAddress("summit:archive").url == "summit:archive");
        }
        {
        // Form history (#149): what is kept, ranking, limits, removal, the file.
        const auto file = std::filesystem::path(created) / "form-history.json";
        {
            FormHistory forms(file, true);
            forms.Remember("a.example", {{"Q", " cats "}, {"cc", "4242 4242 4242 4242"}, {"long", std::string(201, 'x')},
                {"", "x"}, {"lines", "a\nb"}}, 100);
            CHECK(forms.Count() == 1);
            forms.Remember("b.example", {{"q", "birds"}}, 200);
            CHECK(forms.Values("q", "a.example") == std::vector<std::string>({"cats", "birds"}));
            CHECK(forms.Values("q", "c.example") == std::vector<std::string>({"birds", "cats"}));
            for (int i = 0; i < 60; ++i) forms.Remember("x.example", {{"f", "v" + std::to_string(i)}}, 300 + i);
            const auto values = forms.Values("f", "");
            CHECK(values.size() == FormHistory::kPerField && values.front() == "v59" && values.back() == "v10");
            CHECK(forms.Remove("f", "v59") && !forms.Remove("f", "v59"));
            CHECK(forms.ForgetSites({"other.example"}) == 0 && forms.ForgetSites({"b.example"}) == 1);
            CHECK(forms.Clear(350, 352) == 3 && forms.Clear(350) == 6);
        }
        {
            FormHistory forms(file, true);
            CHECK(forms.Count() == 41);
            CHECK(forms.Clear(0) == 41);
        }
        FormHistory forms(file, true);
        CHECK(forms.Count() == 0);
        for (int i = 0; i < 5100; ++i) forms.Remember("x", {{"f" + std::to_string(i), "v"}}, i);
        CHECK(forms.Count() == FormHistory::kTotal && forms.Values("f0", "").empty() && forms.Values("f5099", "").size() == 1);
    }
    // The MCP server and automation (#488): this computer only by default,
    // also for profiles saved with the old "localOnly": false; private
    // windows and automation of the profile only when chosen.
    {
        const auto file = std::filesystem::temp_directory_path() / ("summit-mcp-" + std::to_string(::getpid()) + ".json");
        std::string error;
        CHECK(Profile().Save(file, error));
        {
            std::ifstream in(file);
            std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            const auto at = text.find("\"mcp\":{");
            const auto end = text.find('}', at);
            CHECK(at != std::string::npos && end != std::string::npos);
            text.replace(at, end + 1 - at, R"("mcp":{"enabled":true,"port":7791,"localOnly":false,"token":"abc"})");
            std::ofstream(file) << text;
        }
        auto old = Profile::Load(file, error);
        CHECK(error.empty() && old.mcpEnabled && old.mcpLocalOnly && !old.mcpPrivateWindows && !old.automationAllowed);
        old.mcpLocalOnly = false;
        old.mcpPrivateWindows = old.automationAllowed = true;
        CHECK(old.Save(file, error));
        auto read = Profile::Load(file, error);
        CHECK(error.empty() && !read.mcpLocalOnly && read.mcpPrivateWindows && read.automationAllowed && read.mcpToken == "abc");
        CHECK(Profile().mcpLocalOnly && !Profile().hardenedEverywhere);
        std::filesystem::remove(file);
    }
    std::filesystem::remove_all(created);
    std::cout << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}
