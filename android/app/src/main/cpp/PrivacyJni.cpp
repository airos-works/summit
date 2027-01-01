// The Android app's bridge to the privacy decisions air/OS and Linux make in
// src/core (#529): clearing and forgetting (history by time range, Forget
// This Site, what to clear on quit, bounce tracking with
// core/SiteForgetting's Bounces), link tracking protection (core/LinkPrivacy's
// rules over Brave's lists, updated weekly, as linux/common/Protections.cpp)
// and HTTPS-Only and Block scripts (the profile's httpsOnly and the shields'
// own choices, as linux/common/Browser.cpp). The website data itself is
// removed by the app through wpeview's WebContext. Kotlin:
// works.airos.summit.browser.PrivacyNative.
#include "SinceLastVisitJni.h"
#include "SyncJni.h"
#include "ContainerHistoryJni.h"
#include "core/OwnConnections.h"
#include "core/ContentBlockerService.h"
#include "core/HttpsOnly.h"
#include "core/LinkPrivacy.h"
#include "core/SafeBrowsingUpdate.h"
#include "core/LoadError.h"
#include "core/PrivacyStats.h"
#include "core/ProfileWriter.h"
#include "core/QuitClearing.h"
#include "core/SiteForgetting.h"

#include <jni.h>
#include <android/log.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using nlohmann::json;

// SummitCoreJni.cpp's profile, and its lock.
extern summit::ProfileWriter gProfileWriter;
extern std::mutex gLock;
extern summit::Profile gProfile;
void RemovePage(summit::Profile&, const std::string& url); // SummitCoreJni.cpp
// ContentBlockerJni.cpp: a list fetched as Summit's own request (no cookies).
summit::ContentBlockerPlatform::Download SummitFetchSafeList(const std::string&, const std::string&,
    const std::string&, bool, const std::atomic<bool>&, std::string&);
summit::ContentBlockerPlatform::Download SummitFetchList(const std::string& url, std::string& error);

namespace {

namespace safe = summit::safebrowsing;
safe::Database gSafeBrowsing;
std::atomic<bool> gStopSafeUpdate { false };
// Only the single list worker reads or changes the feed metadata.
std::vector<safe::Feed> gSafeFeeds = safe::Feeds();

// Brave's lists, as Linux's and air/OS's LinkPrivacyService fetch them.
constexpr const char* kLinkListBase = "https://raw.githubusercontent.com/brave/adblock-lists/master/brave-lists/";
constexpr const char* kLinkLists[] = { "query-filter.json", "clean-urls.json", "debounce.json" };

// The rules, the bounces and the http pages allowed: this file's own state.
std::mutex gPrivacyLock;
std::shared_ptr<const summit::linkprivacy::Rules> gRules;
summit::forgetting::Bounces gBounces;
bool gBouncesDirty = false;
// HTTPS-Only (#343), with the page's "Continue to the http Page": until the app's process ends, or the Tor tabs close.
summit::HttpsOnly gHttpsOnly;
// By tab.
std::map<jlong, summit::HttpsOnlyRounds> gHttpsOnlyRounds;
// By the app's number: files on their way to an answer (SecureFiles.kt).
std::map<jlong, summit::SecureFile> gFiles;

std::string ToString(JNIEnv* env, jstring value)
{
    if (!value)
        return {};
    const char* chars = env->GetStringUTFChars(value, nullptr);
    std::string result(chars ? chars : "");
    if (chars)
        env->ReleaseStringUTFChars(value, chars);
    return result;
}

jstring ToJava(JNIEnv* env, const std::string& value)
{
    // Through a byte array: NewStringUTF wants modified UTF-8.
    jbyteArray bytes = env->NewByteArray(static_cast<jsize>(value.size()));
    env->SetByteArrayRegion(bytes, 0, static_cast<jsize>(value.size()), reinterpret_cast<const jbyte*>(value.data()));
    jclass stringClass = env->FindClass("java/lang/String");
    jmethodID constructor = env->GetMethodID(stringClass, "<init>", "([BLjava/lang/String;)V");
    jstring charset = env->NewStringUTF("UTF-8");
    auto result = static_cast<jstring>(env->NewObject(stringClass, constructor, bytes, charset));
    env->DeleteLocalRef(bytes);
    env->DeleteLocalRef(charset);
    env->DeleteLocalRef(stringClass);
    return result;
}

int64_t Now()
{
    return static_cast<int64_t>(std::time(nullptr));
}

std::string ReadText(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    if (file)
        text << file.rdbuf();
    return text.str();
}

bool AddLinkList(summit::linkprivacy::Rules& rules, const std::string& name, const std::string& text, std::string* error)
{
    if (name == "query-filter.json")
        return rules.AddQueryFilter(text, error);
    if (name == "clean-urls.json")
        return rules.AddCleanURLs(text, error);
    return rules.AddDebounce(text, error);
}

// The host of an http(s) address, lower case ("" for other addresses).
std::string WebHost(const std::string& url)
{
    if (url.rfind("http://", 0) && url.rfind("https://", 0))
        return {};
    return summit::linkprivacy::HostOf(url);
}

// The site of a web address ("" for other addresses), as the shields file
// their choices.
std::string WebSite(const std::string& url)
{
    return WebHost(url).empty() ? std::string() : summit::CrossSiteCookieSite(url);
}

// Tab.kind.
summit::BrowsingKind Kind(jint kind)
{
    return static_cast<summit::BrowsingKind>(kind);
}

json SettingsJson()
{
    return { { "removeTrackingParameters", gProfile.removeTrackingParameters }, { "skipTrackingRedirects", gProfile.skipTrackingRedirects },
        { "skipAMP", gProfile.skipAMP }, { "forgetBounceTrackers", gProfile.forgetBounceTrackers }, { "httpsOnly", gProfile.httpsOnly },
        { "clearOnQuit", gProfile.clearOnQuit }, { "clearFormsOnQuit", gProfile.clearFormsOnQuit } };
}

} // namespace

#define SUMMIT_PRIVACY_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_PrivacyNative_##name

// ---------------------------------------------------------------- settings

// Settings › Privacy's choices kept here: {"removeTrackingParameters",
// "skipTrackingRedirects", "skipAMP", "forgetBounceTrackers", "httpsOnly",
// "clearOnQuit": ["history", "cache", "cookies", "downloads"], "clearFormsOnQuit"}.
SUMMIT_PRIVACY_JNI(jstring, settings)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    return ToJava(env, SettingsJson().dump());
}

// One of them: a boolean as "true"/"false", clearOnQuit as a JSON array.
SUMMIT_PRIVACY_JNI(jboolean, setSetting)(JNIEnv* env, jclass, jstring keyString, jstring valueString)
{
    std::lock_guard lock(gLock);
    const std::string key = ToString(env, keyString), value = ToString(env, valueString);
    const bool on = value == "true";
    if (key == "removeTrackingParameters") gProfile.removeTrackingParameters = on;
    else if (key == "skipTrackingRedirects") gProfile.skipTrackingRedirects = on;
    else if (key == "skipAMP") gProfile.skipAMP = on;
    else if (key == "forgetBounceTrackers") gProfile.forgetBounceTrackers = on;
    else if (key == "httpsOnly") gProfile.httpsOnly = on;
    else if (key == "clearFormsOnQuit") gProfile.clearFormsOnQuit = on;
    else if (key == "clearOnQuit") {
        auto list = json::parse(value, nullptr, false);
        if (!list.is_array())
            return false;
        std::set<std::string> choices;
        for (const auto& item : list) {
            if (item.is_string() && (item == "history" || item == "cache" || item == "cookies" || item == "downloads"))
                choices.insert(item.get<std::string>());
        }
        gProfile.clearOnQuit = std::move(choices);
    } else
        return false;
    return true;
}

// ---------------------------------------------------------------- clearing and forgetting

// Clear History for a time range (#529, as air/OS's and Linux's ranges): the
// visits from since on (seconds since 1970; 0 all of them) and the recently
// closed tabs of that time. Returns how many pages went.
SUMMIT_PRIVACY_JNI(jint, forgetHistorySince)(JNIEnv*, jclass, jlong since, jlong until, jboolean includeContainers)
{
    // The tracked and the watched pages are a history too.
    summit::android::ForgetSinceLastVisitBetween(since, until);
    std::lock_guard lock(gLock);
    // A clearing resumed on the next start still has its original end time.
    if (includeContainers)
        gOwnHistories->Clear([&](auto& records) { records.ForgetVisitsSince(since > 0 ? since : 0, until); });
    const size_t before = gProfile.history.size();
    gProfile.ForgetVisitsSince(since > 0 ? since : 0, until);
    // The tabs saved keep no way back to the pages (#915). Those open are saved anew by the app.
    for (auto& window : gProfile.windows) {
        for (auto& tab : window.tabs)
            tab.sessionState.clear();
    }
    return static_cast<jint>(before - gProfile.history.size());
}

// What was typed into forms and last used in that time (#1321).
SUMMIT_PRIVACY_JNI(jint, forgetForms)(JNIEnv*, jclass, jlong since, jlong until)
{
    std::lock_guard lock(gLock);
    return static_cast<jint>(summit::android::ClearForms(since, until));
}

// Beside a choice that clears it: that sync deletes it on the other devices too, or "".
SUMMIT_PRIVACY_JNI(jstring, formsSyncedText)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    return ToJava(env, summit::android::FormsSyncedText());
}

static summit::forgetting::SiteUses HistorySiteUses()
{
    auto uses = summit::forgetting::UsesOf(gProfile.history);
    for (auto container : gOwnHistories->Containers())
        summit::forgetting::AddUsesOf(uses, HistoryFor(container).history);
    return uses;
}

// Clearing the cookies and data of a time range goes by site (#1007,
// core/SiteForgetting). When the sites were used, as the history says it: taken
// before that is cleared. visited: what it said before it was, for a clearing
// that another run began. JSON, for sitesToClear alone.
SUMMIT_PRIVACY_JNI(jstring, siteUses)(JNIEnv* env, jclass, jstring visitedJson, jlong until)
{
    const auto visited = json::parse(ToString(env, visitedJson), nullptr, false);
    json uses = json::object();
    std::lock_guard lock(gLock);
    auto known = HistorySiteUses();
    if (visited.is_array())
        for (const auto& site : visited)
            known[site.get<std::string>()].At(until);
    for (const auto& [site, use] : known)
        uses[site] = { use.first, use.last, use.unknown };
    return ToJava(env, uses.dump());
}

// found: what the engine's data adds, [[host or site, seconds since 1970, 0 for
// a cookie without a date, -1 for other data]]. Returns the sites to clear. What
// a site first used within the range was allowed goes here.
SUMMIT_PRIVACY_JNI(jstring, sitesToClear)(JNIEnv* env, jclass, jstring usesJson, jstring foundJson, jlong since, jlong until, jboolean usedBefore)
{
    summit::forgetting::SiteUses uses;
    const auto known = json::parse(ToString(env, usesJson), nullptr, false);
    if (known.is_object()) {
        for (const auto& [site, use] : known.items())
            uses[site] = { use.at(0).get<int64_t>(), use.at(1).get<int64_t>(), use.at(2).get<bool>() };
    }
    const auto found = json::parse(ToString(env, foundJson), nullptr, false);
    if (found.is_array()) {
        for (const auto& item : found) {
            auto& use = uses[summit::RegistrableDomain(item.at(0).get<std::string>())];
            if (const auto time = item.at(1).get<int64_t>(); time >= 0)
                use.At(time);
        }
    }
    // First used after the range.
    std::erase_if(uses, [&](const auto& entry) { return !entry.second.unknown && entry.second.first > until; });
    std::lock_guard lock(gLock);
    std::set<std::string> kept;
    for (const auto& [site, shields] : gProfile.siteShields) {
        if (shields.keepSignedIn)
            kept.insert(site);
    }
    const auto sites = summit::forgetting::SitesToClearSince(uses, since, usedBefore, kept);
    for (auto& [permission, origins] : gProfile.sitePermissions) {
        std::erase_if(origins, [&](const auto& entry) {
            return summit::forgetting::ClearsPermission(sites, entry.first);
        });
    }
    std::erase_if(gProfile.sitePermissions, [](const auto& entry) { return entry.second.empty(); });
    return ToJava(env, json(sites).dump());
}

// The certificates that were accepted for the site's hosts (#938).
static void ForgetCertificates(summit::Profile& profile, const std::string& site)
{
    std::erase_if(profile.trustedCertificates, [&](const auto& one) { return summit::RegistrableDomain(one.host) == site; });
}

// "HOST SHA256" is refused again; the copies of the profile follow with scrubBackups("certificate", …).
static void RemoveCertificate(summit::Profile& profile, const std::string& name)
{
    std::erase_if(profile.trustedCertificates, [&](const auto& one) { return one.host + " " + one.sha256 == name; });
}

SUMMIT_PRIVACY_JNI(void, removeCertificate)(JNIEnv* env, jclass, jstring name)
{
    std::lock_guard lock(gLock);
    RemoveCertificate(gProfile, ToString(env, name));
}

// Forget This Site (#529, #328 on air/OS): the site of url's history and
// every other record the profile keeps about it (choices, permissions, zoom,
// ...), its bounce record and its http pages allowed. Returns the site (""
// for an address that has none). The app clears its website data and
// downloads, saves the profile, then calls scrubBackups.
SUMMIT_PRIVACY_JNI(jstring, forgetSite)(JNIEnv* env, jclass, jstring url)
{
    // As the profile forgets it (ForgetSiteHistory, ForgetSite) and Linux's
    // Forget This Site: the registrable domain, every host under it.
    const std::string site = WebHost(ToString(env, url)).empty() ? std::string() : summit::RegistrableDomain(ToString(env, url));
    if (site.empty())
        return ToJava(env, "");
    {
        std::lock_guard lock(gLock);
        gProfile.ForgetSiteHistory(site);
        gOwnHistories->ForgetSite(site);
        gProfile.ForgetSite(site);
        ForgetCertificates(gProfile, site);
        summit::android::ForgetFormsOfSite(site);
    }
    summit::android::ForgetSinceLastVisitSite(site);
    // "Always for this site" of its embeds, and a visit despite the blocked page warning (#636).
    summit::ContentBlockerService::Shared().ForgetSite(site);
    std::lock_guard lock(gPrivacyLock);
    gBounces.Remove(site);
    gBouncesDirty = true;
    gHttpsOnly.Forget(ToString(env, url));
    return ToJava(env, site);
}

// After a clearing was saved: the same removal in the copies the profile
// keeps beside profileJson (#425), so that they cannot give it back. kind
// With gLock held, and nothing left to write: no save may rotate a backup meanwhile.
static void Scrub(const std::filesystem::path& path, const std::string& kind, const std::string& argument)
{
    // The copies also list tabs that were open when they were made and are closed since: they get the tabs open now.
    if (kind == "history") {
        const int64_t since = std::max<int64_t>(0, std::atoll(argument.c_str()));
        const auto space = argument.find(' ');
        const int64_t until = space == std::string::npos ? INT64_MAX : std::atoll(argument.c_str() + space + 1);
        summit::Profile::ScrubBackups(path, [since, until](summit::Profile& profile) {
            profile.ForgetVisitsSince(since, until);
            profile.windows = gProfile.windows;
        });
    } else if (kind == "site" && !argument.empty()) {
        summit::Profile::ScrubBackups(path, [argument](summit::Profile& profile) {
            profile.ForgetSiteHistory(argument);
            profile.ForgetSite(argument);
            ForgetCertificates(profile, argument);
            profile.windows = gProfile.windows;
        });
    } else if (kind == "page" && !argument.empty()) {
        summit::Profile::ScrubBackups(path, [argument](summit::Profile& profile) {
            RemovePage(profile, argument);
            profile.windows = gProfile.windows;
        });
    } else if (kind == "certificate" && !argument.empty()) {
        summit::Profile::ScrubBackups(path, [argument](summit::Profile& profile) { RemoveCertificate(profile, argument); });
    }
}

// What was forgotten while saving failed: the save that works at last keeps the file it replaces as a copy (#837).
static std::vector<std::pair<std::string, std::string>> gScrubWhenSaved;

// "history" (argument: since, and until if there is an end, as seconds), "site" (argument: the site) or "page" (argument: its address).
SUMMIT_PRIVACY_JNI(void, scrubBackups)(JNIEnv* env, jclass, jstring profileJson, jstring kindString, jstring argumentString)
{
    std::lock_guard lock(gLock);
    const std::string kind = ToString(env, kindString), argument = ToString(env, argumentString);
    if (!gProfileWriter.Flush().empty())
        gScrubWhenSaved.emplace_back(kind, argument);
    Scrub(ToString(env, profileJson), kind, argument);
}

// Saving works again.
SUMMIT_PRIVACY_JNI(void, scrubWhenSaved)(JNIEnv* env, jclass, jstring profileJson)
{
    std::lock_guard lock(gLock);
    if (gScrubWhenSaved.empty() || !gProfileWriter.Flush().empty())
        return;
    for (const auto& [kind, argument] : std::exchange(gScrubWhenSaved, {}))
        Scrub(ToString(env, profileJson), kind, argument);
}

// "When Summit quits, clear" (#819, core/QuitClearing.h): what is to be cleared is noted while Summit runs.
static std::unique_ptr<summit::quitclearing::Note> gQuitNote;

static json QuitWorkJSON(const summit::quitclearing::Work& work) { return { { "choices", work.choices }, { "kept", work.kept } }; }

// With gLock held, with every save of the profile.
void KeepQuitNote()
{
    if (gQuitNote)
        gQuitNote->Keep(gProfile);
}

// {"choices": ["history", "forms", "cookies", "cache", "downloads"], "kept": [sites]} of the settings now.
SUMMIT_PRIVACY_JNI(jstring, quitWork)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    KeepQuitNote();
    return ToJava(env, QuitWorkJSON(summit::quitclearing::WorkOf(gProfile)).dump());
}

// The start: what the last run was to clear and did not, as quitWork; "" for nothing.
SUMMIT_PRIVACY_JNI(jstring, quitNoteBegin)(JNIEnv* env, jclass, jstring path)
{
    std::lock_guard lock(gLock);
    const std::filesystem::path file = ToString(env, path);
    // A version before #819 noted only the engine's types, with the kept sites' addresses.
    if (std::ifstream stream(file, std::ios::binary); stream) {
        const auto old = json::parse(stream, nullptr, false);
        stream.close();
        if (old.is_object() && old.contains("types") && old["types"].is_array()) {
            summit::quitclearing::Work work;
            for (const auto& type : old["types"])
                if (type.is_string())
                    work.choices.insert(type == "Cache" ? "cache" : "cookies");
            if (old.contains("kept") && old["kept"].is_array())
                for (const auto& site : old["kept"])
                    if (site.is_string())
                        if (auto host = summit::linkprivacy::HostOf(site.get<std::string>()); !host.empty())
                            work.kept.insert(std::string(host));
            std::ofstream(file, std::ios::binary | std::ios::trunc) << QuitWorkJSON(work).dump();
        }
    }
    gQuitNote = std::make_unique<summit::quitclearing::Note>(file);
    const auto left = gQuitNote->Begin(gProfile);
    return ToJava(env, left ? QuitWorkJSON(*left).dump() : std::string());
}

// What the last run left is gone (or that run goes on).
SUMMIT_PRIVACY_JNI(void, quitNoteCleared)(JNIEnv*, jclass)
{
    std::lock_guard lock(gLock);
    if (gQuitNote)
        gQuitNote->Cleared(gProfile);
}

// Summit quits and has cleared all of it.
SUMMIT_PRIVACY_JNI(void, quitNoteEnd)(JNIEnv*, jclass)
{
    std::lock_guard lock(gLock);
    if (gQuitNote)
        gQuitNote->End();
}

// What was asked to be cleared and is not done yet (core/QuitClearing.h).
static std::unique_ptr<summit::quitclearing::Pending> gPendingClearings;

// After quitNoteBegin: {"left": [{"number", "forget", "kinds", "sites", "visited", "since", "until"}],
// "givenUp": whether three starts could not clear something}.
SUMMIT_PRIVACY_JNI(jstring, clearingsBegin)(JNIEnv* env, jclass, jstring path)
{
    std::lock_guard lock(gLock);
    gPendingClearings = std::make_unique<summit::quitclearing::Pending>(ToString(env, path));
    json left = json::array();
    for (const auto& [number, clearing] : gPendingClearings->Left())
        left.push_back({ { "number", number }, { "forget", clearing.forget }, { "kinds", clearing.kinds }, { "sites", clearing.sites },
            { "visited", clearing.visited }, { "since", clearing.since }, { "until", clearing.until } });
    return ToJava(env, json { { "left", std::move(left) },
        { "givenUp", !gPendingClearings->GivenUp().empty() || (gQuitNote && gQuitNote->GivenUp()) } }.dump());
}

// Before anything goes: forget is a site, or "" for these kinds of the time from since to until. Returns its number.
SUMMIT_PRIVACY_JNI(jlong, clearingStarted)(JNIEnv* env, jclass, jstring forget, jstring kindsJson, jlong since, jlong until)
{
    summit::quitclearing::Pending::Clearing clearing;
    if (const auto site = ToString(env, forget); !site.empty()) {
        clearing.forget = true;
        clearing.sites = { site };
    }
    if (const auto kinds = json::parse(ToString(env, kindsJson), nullptr, false); kinds.is_array())
        for (const auto& kind : kinds)
            clearing.kinds.insert(kind.get<std::string>());
    clearing.since = since;
    clearing.until = until;
    std::lock_guard lock(gLock);
    // The history's word for these sites goes at once.
    if (since > 0 && clearing.kinds.contains("cookies"))
        for (const auto& [site, use] : HistorySiteUses())
            if (use.last >= since)
                clearing.visited.insert(site);
    return gPendingClearings ? static_cast<jlong>(gPendingClearings->Started(std::move(clearing))) : 0;
}

SUMMIT_PRIVACY_JNI(void, clearingFinished)(JNIEnv*, jclass, jlong number)
{
    std::lock_guard lock(gLock);
    if (gPendingClearings)
        gPendingClearings->Finished(number);
}

// The site of url as the shields and Forget This Site name it ("" for none).
SUMMIT_PRIVACY_JNI(jstring, siteOf)(JNIEnv* env, jclass, jstring url)
{
    return ToJava(env, WebSite(ToString(env, url)));
}

// The registrable domain of url ("" for addresses that have none): what
// Forget This Site and the bounce records go by.
SUMMIT_PRIVACY_JNI(jstring, domainOf)(JNIEnv* env, jclass, jstring url)
{
    const std::string text = ToString(env, url);
    return ToJava(env, WebHost(text).empty() ? std::string() : summit::RegistrableDomain(text));
}

// The hosts under domain with shield choices of their own (the shields file
// them by host), as a JSON array: Forget This Site forgets them through the
// content blocker, which tells the engine.
SUMMIT_PRIVACY_JNI(jstring, shieldSitesOf)(JNIEnv* env, jclass, jstring domainString)
{
    const std::string domain = ToString(env, domainString);
    nlohmann::json sites = nlohmann::json::array();
    std::lock_guard lock(gLock);
    for (const auto& [site, shields] : gProfile.siteShields) {
        if (!domain.empty() && summit::RegistrableDomain(site) == domain)
            sites.push_back(site);
    }
    return ToJava(env, sites.dump());
}

// ---------------------------------------------------------------- bounce tracking

// Bounce tracking (#326, Settings' "Forget sites that pages only bounce
// through"), as Linux's Protections: read from the file the app keeps it in.
SUMMIT_PRIVACY_JNI(void, loadBounces)(JNIEnv* env, jclass, jstring pathString)
{
    const std::string text = ReadText(ToString(env, pathString));
    auto saved = json::parse(text, nullptr, false);
    std::lock_guard lock(gPrivacyLock);
    gBounces = saved.is_object() ? summit::forgetting::Bounces::FromJSON(saved) : summit::forgetting::Bounces();
    gBounces.Expire(Now());
    gBouncesDirty = false;
}

// A normal tab's main-frame navigation from source to target (as air/OS's
// navigation filter reports them): what the user acted on, and the sites a
// navigation only went through (a server redirect, or a page that moved on by
// itself to another site).
SUMMIT_PRIVACY_JNI(void, navigationDecided)(JNIEnv* env, jclass, jstring sourceString, jstring targetString, jboolean redirect,
    jboolean userGesture, jboolean formSubmission, jboolean browserInitiated)
{
    {
        std::lock_guard lock(gLock);
        if (!gProfile.forgetBounceTrackers)
            return;
    }
    const std::string sourceSite = WebSite(ToString(env, sourceString)), targetSite = WebSite(ToString(env, targetString));
    const int64_t now = Now();
    std::lock_guard lock(gPrivacyLock);
    if (!sourceSite.empty() && (formSubmission || (userGesture && !redirect))) {
        gBounces.Interacted(sourceSite, now);
        gBouncesDirty = true;
    }
    if (browserInitiated && !targetSite.empty()) {
        gBounces.Interacted(targetSite, now);
        gBouncesDirty = true;
    }
    const bool crossSite = !sourceSite.empty() && !targetSite.empty() && sourceSite != targetSite;
    if (crossSite && (redirect || (!userGesture && !browserInitiated && !formSubmission)) && gBounces.Record(sourceSite, now))
        gBouncesDirty = true;
}

// The user touched or typed in a normal tab's page of url.
SUMMIT_PRIVACY_JNI(void, interacted)(JNIEnv* env, jclass, jstring url)
{
    const std::string site = WebSite(ToString(env, url));
    if (site.empty())
        return;
    {
        std::lock_guard lock(gLock);
        if (!gProfile.forgetBounceTrackers)
            return;
    }
    std::lock_guard lock(gPrivacyLock);
    gBounces.Interacted(site, Now());
    gBouncesDirty = true;
}

// The sweep (every ten minutes): the sites to forget now, a JSON array.
// openUrls: the addresses of the open tabs, whose sites are kept, as are
// those kept signed in or allowed cross-site cookies. The app removes their
// data; they are no longer waited for.
SUMMIT_PRIVACY_JNI(jstring, dueBounces)(JNIEnv* env, jclass, jstring openUrlsJson)
{
    const int64_t now = Now();
    std::set<std::string> used;
    bool on;
    {
        std::lock_guard lock(gLock);
        on = gProfile.forgetBounceTrackers;
        used.insert(gProfile.crossSiteCookieSites.begin(), gProfile.crossSiteCookieSites.end());
        for (const auto& [site, shields] : gProfile.siteShields) {
            if (shields.keepSignedIn)
                used.insert(site);
        }
    }
    auto open = json::parse(ToString(env, openUrlsJson), nullptr, false);
    if (open.is_array()) {
        for (const auto& url : open) {
            if (url.is_string())
                used.insert(WebSite(url.get<std::string>()));
        }
    }
    json result = json::array();
    std::lock_guard lock(gPrivacyLock);
    gBounces.Expire(now);
    gBouncesDirty = true;
    if (!on)
        return ToJava(env, result.dump());
    for (const auto& site : gBounces.DueUnused(now, used)) {
        gBounces.Forgotten(site);
        result.push_back(site);
    }
    return ToJava(env, result.dump());
}

// Clear Browsing Data: what was recorded from since on (seconds; 0: all of it).
// withData: the hosts or sites that still have cookies or stored data (JSON),
// which stay known as used.
SUMMIT_PRIVACY_JNI(void, clearBounces)(JNIEnv* env, jclass, jlong since, jstring withData)
{
    std::set<std::string> sites;
    if (const auto list = json::parse(ToString(env, withData), nullptr, false); list.is_array()) {
        for (const auto& item : list) {
            auto site = item.get<std::string>();
            site.erase(0, site.find_first_not_of('.'));
            if (!site.empty())
                sites.insert(std::move(site));
        }
    }
    std::lock_guard lock(gPrivacyLock);
    gBounces.ClearSince(since, sites, since > 0 ? since - 1 : Now());
    gBouncesDirty = true;
}

// How many sites wait to be forgotten (for tests and the log).
SUMMIT_PRIVACY_JNI(jint, waitingBounces)(JNIEnv*, jclass)
{
    std::lock_guard lock(gPrivacyLock);
    return static_cast<jint>(gBounces.WaitingCount());
}

// Writes the bounce records when they changed (a new file renamed over the
// old one). Returns false when it could not.
SUMMIT_PRIVACY_JNI(jboolean, saveBounces)(JNIEnv* env, jclass, jstring pathString)
{
    const std::string path = ToString(env, pathString);
    std::string text;
    {
        std::lock_guard lock(gPrivacyLock);
        if (!gBouncesDirty)
            return true;
        text = gBounces.ToJSON().dump();
        gBouncesDirty = false;
    }
    {
        std::ofstream file(path + ".new", std::ios::binary | std::ios::trunc);
        file << text;
        if (!file.good())
            return false;
    }
    std::error_code error;
    std::filesystem::rename(path + ".new", path, error);
    return !error;
}

// ---------------------------------------------------------------- link tracking protection

// The rules from the lists fetched into directory when they parse, else the
// built-in ones the app passes (its assets, resources/link-privacy), plus
// Summit's own query filter. Returns how many rules apply.
SUMMIT_PRIVACY_JNI(jint, loadLinkRules)(JNIEnv* env, jclass, jstring directoryString, jstring builtInQuery, jstring builtInClean,
    jstring builtInDebounce, jstring summitQuery)
{
    const std::filesystem::path directory = ToString(env, directoryString);
    const std::string builtIn[] = { ToString(env, builtInQuery), ToString(env, builtInClean), ToString(env, builtInDebounce) };
    auto rules = std::make_shared<summit::linkprivacy::Rules>();
    for (size_t i = 0; i < std::size(kLinkLists); ++i) {
        const std::string name = kLinkLists[i];
        if (!directory.empty()) {
            const std::string text = ReadText(directory / name);
            summit::linkprivacy::Rules probe;
            if (!text.empty() && AddLinkList(probe, name, text, nullptr)) {
                AddLinkList(*rules, name, text, nullptr);
                continue;
            }
        }
        AddLinkList(*rules, name, builtIn[i], nullptr);
    }
    rules->AddQueryFilter(ToString(env, summitQuery));
    const auto count = rules->QueryRuleCount() + rules->CleanRuleCount() + rules->DebounceRuleCount();
    std::lock_guard lock(gPrivacyLock);
    gRules = std::move(rules);
    return static_cast<jint>(count);
}

// Read the cached hash prefixes before the first navigation. The caller
// schedules the network refresh separately. Zero means a list is missing.
SUMMIT_PRIVACY_JNI(jlong, loadSafeBrowsing)(JNIEnv* env, jclass, jstring directoryString)
{
    const std::filesystem::path directory = ToString(env, directoryString);
    const auto settings = json::parse(ReadText(directory / "settings.json"), nullptr, false);
    safe::RestoreFeeds(gSafeFeeds, settings);
    bool complete = true;
    for (const auto& feed : gSafeFeeds) {
        std::string error;
        auto list = safe::HashList::Load(safe::ListPath(directory, feed), error);
        if (list && !list->Empty()) gSafeBrowsing.SetList(feed.list, std::move(*list));
        else complete = false;
    }
    auto last = settings.find("lastUpdate");
    return complete && last != settings.end() && last->is_number_integer() ? last->get<int64_t>() : 0;
}

// Runs on the same serial worker as the site lists. Their preference and
// cancellation flag do not affect certificate checks.
SUMMIT_PRIVACY_JNI(jlong, revocationCheckDelay)(JNIEnv* env, jclass, jstring directoryString, jboolean refresh)
{
    const std::filesystem::path directory = ToString(env, directoryString);
    const int64_t now = std::time(nullptr);
    if (!refresh) return summit::revocations::NextCheck(directory, now) - now;
    if (summit::ScheduledConnectionsWait()) return summit::kScheduledConnectionWait; // only Tor tabs (#831)
    std::error_code code;
    std::filesystem::create_directories(directory, code);
    if (code) return 30 * 60;
    static const std::atomic<bool> never { false };
    summit::ListMirror mirror(directory);
    std::string error;
    auto next = safe::UpdateRevocations(directory, mirror, SummitFetchSafeList, never, error);
    if (!error.empty()) __android_log_print(ANDROID_LOG_WARN, "Summit", "Certificate revocations: %s", error.c_str());
    return next - now;
}

SUMMIT_PRIVACY_JNI(void, stopSafeBrowsingUpdate)(JNIEnv*, jclass, jboolean stop)
{
    gStopSafeUpdate.store(stop);
}

SUMMIT_PRIVACY_JNI(jboolean, updateSafeBrowsing)(JNIEnv* env, jclass, jstring directoryString)
{
    const std::filesystem::path directory = ToString(env, directoryString);
    std::error_code code;
    std::filesystem::create_directories(directory, code);
    if (code) return false;
    summit::ListMirror mirror(directory);
    bool complete = true;
    for (auto& feed : gSafeFeeds) {
        std::string error;
        if (!safe::UpdateFeed(feed, directory, gSafeBrowsing, mirror, SummitFetchSafeList, gStopSafeUpdate, error))
            complete = false;
        if (gStopSafeUpdate) break;
    }
    const json settings = { { "feeds", safe::SaveFeeds(gSafeFeeds) }, { "lastUpdate", complete ? std::time(nullptr) : 0 } };
    const auto path = directory / "settings.json";
    {
        std::ofstream out(path.string() + ".new", std::ios::trunc);
        out << settings.dump() << '\n';
        out.close();
        if (!out) return false;
    }
    std::filesystem::rename(path.string() + ".new", path, code);
    return complete && !code;
}

SUMMIT_PRIVACY_JNI(jstring, safeBrowsingThreat)(JNIEnv* env, jclass, jstring url)
{
    const auto* name = safe::ThreatName(gSafeBrowsing.Listed(ToString(env, url)));
    return name ? ToJava(env, name) : nullptr;
}

// When the lists in directory were fetched (seconds since 1970; 0 never).
SUMMIT_PRIVACY_JNI(jlong, linkListsUpdated)(JNIEnv* env, jclass, jstring directoryString)
{
    std::error_code error;
    const auto time = std::filesystem::last_write_time(std::filesystem::path(ToString(env, directoryString)) / kLinkLists[0], error);
    if (error)
        return 0;
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::file_clock::to_sys(time).time_since_epoch()).count();
}

// Fetches the three lists into directory, all of them or none (blocking: a
// background thread). Returns "" or why it failed; the app then reloads the
// rules.
SUMMIT_PRIVACY_JNI(jstring, updateLinkLists)(JNIEnv* env, jclass, jstring directoryString)
{
    // Summit's own connections (#625): the rules Summit has stay in use.
    if (!summit::OwnConnectionAllowed("link-privacy"))
        return ToJava(env, summit::OwnConnectionOffText("link-privacy"));
    const std::filesystem::path directory = ToString(env, directoryString);
    std::string error;
    std::vector<std::pair<std::string, std::string>> lists;
    summit::ListMirror mirror(directory);
    for (const char* name : kLinkLists) {
        summit::ContentBlockerPlatform::Download download;
        if (!mirror.Try(name, download, SummitFetchList, error))
            download = SummitFetchList(std::string(kLinkListBase) + name, error);
        if (error.empty() && download.status != 200)
            error = "HTTP " + std::to_string(download.status);
        summit::linkprivacy::Rules probe;
        if (error.empty() && !AddLinkList(probe, name, download.body, &error))
            error = std::string(name) + ": " + error;
        if (!error.empty())
            return ToJava(env, error);
        lists.emplace_back(name, std::move(download.body));
    }
    std::error_code ignored;
    std::filesystem::create_directories(directory, ignored);
    for (const auto& [name, text] : lists) {
        const auto path = directory / name;
        {
            std::ofstream file(path.string() + ".new", std::ios::binary | std::ios::trunc);
            file << text;
            if (!file.good())
                return ToJava(env, "could not save the lists");
        }
        std::error_code renamed;
        std::filesystem::rename(path.string() + ".new", path, renamed);
        if (renamed)
            return ToJava(env, "could not save the lists");
    }
    return ToJava(env, "");
}

// A tab's navigation to url from the page at source ("" for one the browser
// started): where it should go instead (a known tracking redirector skipped,
// tracking parameters removed), or "" to let it go. Private tabs always,
// and there the sites' choices to keep the parameters (which lower
// protection, #463) do not count.
SUMMIT_PRIVACY_JNI(jstring, filterNavigation)(JNIEnv* env, jclass, jstring urlString, jstring sourceString, jboolean isPrivate)
{
    const std::string url = ToString(env, urlString), source = ToString(env, sourceString);
    std::shared_ptr<const summit::linkprivacy::Rules> rules;
    {
        std::lock_guard lock(gPrivacyLock);
        rules = gRules;
    }
    if (!rules || WebHost(url).empty())
        return ToJava(env, "");
    bool skipRedirects, removeParameters, skipAMP;
    std::set<std::string> keptSites;
    {
        std::lock_guard lock(gLock);
        skipRedirects = isPrivate || gProfile.skipTrackingRedirects;
        removeParameters = isPrivate || gProfile.removeTrackingParameters;
        skipAMP = isPrivate || gProfile.skipAMP;
        if (!isPrivate) {
            // Sites that keep their parameters (the shield's choice, #324), and those whose shields are down.
            for (const auto& [site, shields] : gProfile.siteShields) {
                if (shields.linkTrackingKept || shields.off || shields.compatibility)
                    keptSites.insert(site);
            }
        }
    }
    if (!skipRedirects && !removeParameters)
        return ToJava(env, "");
    // The shields file their choices by host (www. aside): its own, or its registrable domain's.
    auto kept = [&](const std::string& address) {
        const std::string host = WebSite(address), site = summit::RegistrableDomain(address);
        return (!host.empty() && keptSites.contains(host)) || (!site.empty() && keptSites.contains(site));
    };
    if (kept(url) || (!source.empty() && kept(source)))
        return ToJava(env, "");
    std::string current = url;
    bool changed = false;
    if (skipRedirects) {
        if (auto next = rules->Debounce(current, skipAMP); next && !kept(*next)) {
            current = std::move(*next);
            changed = true;
        }
    }
    if (removeParameters) {
        if (auto cleaned = rules->CleanNavigation(current, source)) {
            current = std::move(*cleaned);
            changed = true;
        }
    }
    return ToJava(env, changed ? current : std::string());
}

// Copy Clean Link and Share: url without any tracking parameter the lists
// name, on any site.
// What every command that copies or sends an address gives (#822).
SUMMIT_PRIVACY_JNI(jstring, copiedAddress)(JNIEnv* env, jclass, jstring urlString, jboolean remove, jboolean privateOrTor)
{
    const std::string url = ToString(env, urlString);
    std::shared_ptr<const summit::linkprivacy::Rules> rules;
    {
        std::lock_guard lock(gPrivacyLock);
        rules = gRules;
    }
    return ToJava(env, summit::linkprivacy::CopiedAddress(rules.get(), url, remove, privateOrTor));
}

SUMMIT_PRIVACY_JNI(jstring, cleanForSharing)(JNIEnv* env, jclass, jstring urlString)
{
    const std::string url = ToString(env, urlString);
    std::shared_ptr<const summit::linkprivacy::Rules> rules;
    {
        std::lock_guard lock(gPrivacyLock);
        rules = gRules;
    }
    return ToJava(env, summit::linkprivacy::ForSharing(rules.get(), url));
}

// ---------------------------------------------------------------- HTTPS-Only and Block scripts

// Whether Settings or the site's shield ask for https only.
static bool HttpsOnlyChosen(const std::string& url, bool isPrivate)
{
    const std::string site = WebSite(url);
    if (site.empty())
        return false;
    std::lock_guard lock(gLock);
    const auto shields = gProfile.ShieldChoices(site).shields;
    return shields.httpsOnly || (gProfile.httpsOnly && (isPrivate || !shields.httpsOnlyOff));
}

// HTTPS-Only (#343, Settings or the site's shield, always in Tor tabs): the
// https address a main-frame navigation to url goes to instead, or "" to let
// it go (core/HttpsOnly.h). In private tabs a site's choice to turn it off
// does not count (#463).
SUMMIT_PRIVACY_JNI(jstring, httpsOnlyAddress)(JNIEnv* env, jclass, jstring urlString, jboolean isPrivate, jint kind)
{
    const std::string url = ToString(env, urlString);
    const bool chosen = Kind(kind) != summit::BrowsingKind::Tor && HttpsOnlyChosen(url, isPrivate);
    std::lock_guard lock(gPrivacyLock);
    return ToJava(env, gHttpsOnly.AddressInstead(url, Kind(kind), chosen).value_or(""));
}

// Whether tab loads that https address: not when the site keeps redirecting it back to http.
SUMMIT_PRIVACY_JNI(jboolean, httpsOnlyAnother)(JNIEnv* env, jclass, jlong tab, jstring https)
{
    std::lock_guard lock(gPrivacyLock);
    return gHttpsOnlyRounds[tab].Another(ToString(env, https));
}

// A page arrived in the tab, the person started a load there, or the tab closed.
SUMMIT_PRIVACY_JNI(void, httpsOnlyReset)(JNIEnv*, jclass, jlong tab)
{
    std::lock_guard lock(gPrivacyLock);
    gHttpsOnlyRounds.erase(tab);
}

// The HTTPS-Only page's "Continue to the http Page".
SUMMIT_PRIVACY_JNI(void, allowHttp)(JNIEnv* env, jclass, jstring url, jint kind)
{
    std::lock_guard lock(gPrivacyLock);
    gHttpsOnly.Allow(ToString(env, url), Kind(kind));
}

// The last private or Tor tab closed: what was answered in them is forgotten.
SUMMIT_PRIVACY_JNI(void, tabsClosed)(JNIEnv*, jclass, jint kind)
{
    summit::ContentBlockerService::Shared().WindowsClosed(Kind(kind));
    std::lock_guard lock(gPrivacyLock);
    gHttpsOnly.WindowsClosed(Kind(kind));
}

// A file that the interface asks for, by the rule of pages (summit::SecureFile):
// file is the app's number for it, until fileDone. The address to ask for now.
SUMMIT_PRIVACY_JNI(jstring, fileStart)(JNIEnv* env, jclass, jlong file, jstring urlString, jboolean isPrivate, jint kind)
{
    const std::string url = ToString(env, urlString);
    const bool chosen = HttpsOnlyChosen(url, isPrivate);
    std::lock_guard lock(gPrivacyLock);
    auto& wanted = gFiles[file] = summit::SecureFile(url, Kind(kind), chosen);
    return ToJava(env, wanted.Start(gHttpsOnly));
}

// The same again after "http" or the person's yes.
SUMMIT_PRIVACY_JNI(jstring, fileAgain)(JNIEnv* env, jclass, jlong file)
{
    std::lock_guard lock(gPrivacyLock);
    auto wanted = gFiles.find(file);
    return ToJava(env, wanted != gFiles.end() ? wanted->second.Start(gHttpsOnly) : std::string());
}

// Whether http may be tried without a question when https gives no answer.
SUMMIT_PRIVACY_JNI(jboolean, fileMayFallBack)(JNIEnv*, jclass, jlong file)
{
    std::lock_guard lock(gPrivacyLock);
    auto wanted = gFiles.find(file);
    return wanted != gFiles.end() && wanted->second.Upgraded() && !wanted->second.Strict();
}

// It failed before the server answered (stopped: at a redirect, below):
// {"next": "" nothing more, "http" fileAgain, "ask", "host", "title", "text"}.
SUMMIT_PRIVACY_JNI(jstring, fileFailed)(JNIEnv* env, jclass, jlong file, jboolean stopped)
{
    using Next = summit::SecureFile::Next;
    std::lock_guard lock(gPrivacyLock);
    auto wanted = gFiles.find(file);
    const Next next = wanted == gFiles.end() ? Next::Nothing : stopped ? Next::Ask : wanted->second.Failed(false);
    if (next != Next::Ask)
        return ToJava(env, json({ { "next", next == Next::LoadHttp ? "http" : "" } }).dump());
    const auto& asked = wanted->second;
    return ToJava(env, json({ { "next", "ask" }, { "host", asked.AskedHost() }, { "title", asked.Title() }, { "text", asked.Text() } }).dump());
}

SUMMIT_PRIVACY_JNI(jboolean, fileRedirect)(JNIEnv* env, jclass, jlong file, jstring url)
{
    std::lock_guard lock(gPrivacyLock);
    auto wanted = gFiles.find(file);
    return wanted == gFiles.end() || wanted->second.Redirect(gHttpsOnly, ToString(env, url));
}

// The person's yes to the question of fileFailed.
SUMMIT_PRIVACY_JNI(void, fileAllow)(JNIEnv*, jclass, jlong file)
{
    std::lock_guard lock(gPrivacyLock);
    if (auto wanted = gFiles.find(file); wanted != gFiles.end())
        wanted->second.Allow();
}

SUMMIT_PRIVACY_JNI(void, fileDone)(JNIEnv*, jclass, jlong file)
{
    std::lock_guard lock(gPrivacyLock);
    gFiles.erase(file);
}

// Block scripts (the site's shield, SiteShields::scriptsOff): no JavaScript in
// the site's pages. Raises protection, so private tabs keep it too.
SUMMIT_PRIVACY_JNI(jboolean, scriptsOff)(JNIEnv* env, jclass, jstring url)
{
    const std::string site = WebSite(ToString(env, url));
    if (site.empty())
        return false;
    std::lock_guard lock(gLock);
    return gProfile.ShieldChoices(site).shields.scriptsOff;
}

// The HTTPS-Only page's words (core/LoadError, as air/OS's and Linux's):
// {"title", "explanation"}.
SUMMIT_PRIVACY_JNI(jstring, describeHttpsOnly)(JNIEnv* env, jclass, jstring url)
{
    const auto text = summit::DescribeLoadFailure(summit::LoadFailure::HttpsOnly, ToString(env, url), "");
    return ToJava(env, json({ { "title", text.title }, { "explanation", text.explanation } }).dump());
}

// The shield's rows this file adds (#529) for url's site: {"site",
// "scriptsOff", "httpsOnly" (on for the site, its own choice or Settings'),
// "httpsOnlyEverywhere" (Settings'), "httpAllowed" (until the app closes),
// "linkTrackingKept", "keepSignedIn"}; {} for an address without a site.
SUMMIT_PRIVACY_JNI(jstring, siteChoices)(JNIEnv* env, jclass, jstring url, jint kind)
{
    const bool isTor = Kind(kind) == summit::BrowsingKind::Tor;
    const std::string site = WebSite(ToString(env, url));
    if (site.empty())
        return ToJava(env, "{}");
    bool httpAllowed;
    {
        std::lock_guard lock(gPrivacyLock);
        httpAllowed = gHttpsOnly.Allowed(ToString(env, url), Kind(kind));
    }
    std::lock_guard lock(gLock);
    const auto shields = gProfile.ShieldChoices(site).shields;
    return ToJava(env, json({ { "site", site }, { "scriptsOff", shields.scriptsOff },
        { "httpsOnly", isTor || shields.httpsOnly || (gProfile.httpsOnly && !shields.httpsOnlyOff) }, { "httpsOnlyEverywhere", gProfile.httpsOnly },
        { "httpAllowed", httpAllowed }, { "linkTrackingKept", shields.linkTrackingKept }, { "keepSignedIn", shields.keepSignedIn } }).dump());
}
