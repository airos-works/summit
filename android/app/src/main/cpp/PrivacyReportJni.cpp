// The Android app's privacy statistics (#342), as air/OS's and Linux's
// (core/PrivacyStats): what the content blocker stopped on normal tabs' pages,
// the cross-site cookies refused, the pages upgraded to HTTPS and the
// tracking parameters removed, per day for 30 days, in the profile folder's
// privacy-stats.json. ContentBlockerJni.cpp's engine events come here; the
// app says which pages count (normal tabs, not private or Tor ones), saves
// now and then, and shows the start page's card and the Privacy Report.
// Kotlin: works.airos.summit.browser.PrivacyReportNative.
#include "core/ContentBlocker.h"
#include "core/ContentBlockerService.h"
#include "core/PrivacyStats.h"
#include "core/Profile.h"

#include <android/log.h>
#include <jni.h>
#include <nlohmann/json.hpp>

#include <ctime>
#include <filesystem>
#include <mutex>
#include <set>
#include <string>

using nlohmann::json;

// SummitCoreJni.cpp's profile, and its lock.
extern std::mutex gLock;
extern summit::Profile gProfile;

namespace {

std::mutex gStatsLock;
summit::PrivacyStats gStats;
std::filesystem::path gStatsPath;
bool gStatsDirty = false;
// The engine's identifiers of the pages of normal tabs: only theirs count.
std::set<uint64_t> gCountedPages;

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
    return env->NewStringUTF(value.c_str());
}

int64_t Now()
{
    return static_cast<int64_t>(std::time(nullptr));
}

json TotalsJson(const summit::PrivacyStats::Totals& totals)
{
    return { { "trackers", totals.trackers }, { "ads", totals.ads }, { "blocked", totals.Blocked() },
        { "bytesSaved", totals.bytesSaved }, { "cookiesRefused", totals.cookiesRefused },
        { "parametersStripped", totals.parametersStripped }, { "httpsUpgrades", totals.httpsUpgrades },
        { "trackersText", summit::FormatCount(totals.trackers) }, { "adsText", summit::FormatCount(totals.ads) },
        { "savedText", summit::FormatBytes(totals.bytesSaved) }, { "cookiesText", summit::FormatCount(totals.cookiesRefused) },
        { "dangerousBlocked", totals.dangerousBlocked }, { "dangerousText", summit::FormatCount(totals.dangerousBlocked) },
        { "parametersText", summit::FormatCount(totals.parametersStripped) },
        { "fingerprinting", totals.fingerprinting }, { "fingerprintingText", summit::FormatCount(totals.fingerprinting) },
        { "httpsText", summit::FormatCount(totals.httpsUpgrades) } };
}

} // namespace

// An engine event of the content blocker (ContentBlockerJni.cpp's
// OnEngineEvent, on the main thread), counted as Linux's
// Protections::protectionEvent counts it: blocked, redirected and cloaked
// requests as trackers or ads (not cookie notices or annoyances), refused
// cross-site cookies, HTTPS upgrades and one possible fingerprinting
// attempt per script site that crosses the threshold on this page.
void SummitPrivacyStatsEvent(uint64_t page, const std::string& kind, const char* url, const char* list, const char* type,
    const char* cname, const char* pageURL)
{
    std::lock_guard lock(gStatsLock);
    if (gStatsPath.empty() || !gCountedPages.contains(page))
        return;
    if (kind == "blocked" || kind == "redirected" || kind == "cloaked") {
        const std::string address = url ? url : "", alias = cname ? cname : "";
        // An alias of a tracker's host (#341) counts as that tracker, under its own name.
        const bool cloaked = kind == "cloaked";
        const auto why = summit::ContentBlockerService::Shared().WhyBlocked(address, list ? list : "");
        if (!cloaked && (why.category == summit::contentblocker::Category::CookieNotices
            || why.category == summit::contentblocker::Category::Annoyances))
            return;
        gStats.RecordBlocked(Now(), cloaked && !alias.empty() ? alias : address, pageURL ? pageURL : "", cloaked || why.tracker,
            type ? type : "");
    } else if (kind == "cookies")
        gStats.RecordCookiesRefused(Now());
    else if (kind == "https")
        gStats.RecordHttpsUpgrade(Now());
    else if (kind == "read")
        gStats.RecordFingerprinting(Now());
    else
        return;
    gStatsDirty = true;
}

#define SUMMIT_REPORT_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_PrivacyReportNative_##name

// Reads the statistics (a missing or damaged file starts them afresh).
SUMMIT_REPORT_JNI(void, load)(JNIEnv* env, jclass, jstring path)
{
    std::lock_guard lock(gStatsLock);
    gStatsPath = ToString(env, path);
    if (std::string error; !gStats.Load(gStatsPath, error))
        __android_log_print(ANDROID_LOG_WARN, "Summit", "privacy statistics not read (%s): starting afresh", error.c_str());
    gStatsDirty = gStats.Prune(Now());
}

// Whether page's events count (a normal tab's page); a closed page goes.
SUMMIT_REPORT_JNI(void, countPage)(JNIEnv*, jclass, jlong page, jboolean counted)
{
    std::lock_guard lock(gStatsLock);
    if (counted)
        gCountedPages.insert(static_cast<uint64_t>(page));
    else
        gCountedPages.erase(static_cast<uint64_t>(page));
}

// Link tracking protection removed parameters from a normal tab's address (#324).
SUMMIT_REPORT_JNI(void, parametersStripped)(JNIEnv*, jclass)
{
    std::lock_guard lock(gStatsLock);
    if (gStatsPath.empty())
        return;
    gStats.RecordParametersStripped(Now());
    gStatsDirty = true;
}

SUMMIT_REPORT_JNI(void, dangerousBlocked)(JNIEnv*, jclass)
{
    std::lock_guard lock(gStatsLock);
    if (gStatsPath.empty()) return;
    gStats.RecordDangerousBlocked(Now());
    gStatsDirty = true;
}

// Writes the file when something changed; false when that failed.
SUMMIT_REPORT_JNI(jboolean, saveIfChanged)(JNIEnv*, jclass)
{
    std::lock_guard lock(gStatsLock);
    if (!gStatsDirty || gStatsPath.empty())
        return JNI_TRUE;
    gStats.Prune(Now());
    std::string error;
    if (!gStats.Save(gStatsPath, error)) {
        __android_log_print(ANDROID_LOG_WARN, "Summit", "privacy statistics not saved: %s", error.c_str());
        return JNI_FALSE;
    }
    gStatsDirty = false;
    return JNI_TRUE;
}

// Clear Browsing Data (#529): the days from since on (seconds; 0 all).
SUMMIT_REPORT_JNI(void, forgetSince)(JNIEnv*, jclass, jlong since)
{
    std::lock_guard lock(gStatsLock);
    if (since > 0 ? gStats.ForgetSince(since) : gStats.ForgetAll())
        gStatsDirty = true;
}

// Forget This Site: the site's rows (a registrable domain).
SUMMIT_REPORT_JNI(void, forgetSite)(JNIEnv* env, jclass, jstring site)
{
    std::lock_guard lock(gStatsLock);
    if (gStats.ForgetSite(ToString(env, site)))
        gStatsDirty = true;
}

// The start page's card: the last 30 days' totals, and whether it is shown
// (the profile's showPrivacyStats, as air/OS's Preferences › Privacy).
SUMMIT_REPORT_JNI(jstring, card)(JNIEnv* env, jclass)
{
    json result;
    {
        std::lock_guard lock(gStatsLock);
        result = TotalsJson(gStats.TotalsFor(Now()));
    }
    std::lock_guard lock(gLock);
    result["shown"] = gProfile.showPrivacyStats;
    result["days"] = summit::PrivacyStats::kDays;
    return ToJava(env, result.dump());
}

SUMMIT_REPORT_JNI(void, setCardShown)(JNIEnv*, jclass, jboolean shown)
{
    std::lock_guard lock(gLock);
    gProfile.showPrivacyStats = shown;
}

// The Privacy Report (core MakeReport): {"totals", "trackers": [{"domain",
// "trackers", "ads", "blocked", "sites"}], "sites": [{"site", "trackers",
// "blocked"}], "moreTrackers", "moreSites", "firstDay", "days"}.
SUMMIT_REPORT_JNI(jstring, report)(JNIEnv* env, jclass, jint limit)
{
    std::lock_guard lock(gStatsLock);
    const int64_t now = Now();
    gStats.Prune(now);
    const auto report = gStats.MakeReport(now, limit > 0 ? static_cast<size_t>(limit) : 20);
    json trackers = json::array(), sites = json::array();
    for (const auto& tracker : report.trackers)
        trackers.push_back({ { "domain", tracker.domain }, { "trackers", tracker.trackers }, { "ads", tracker.ads },
            { "blocked", tracker.Blocked() }, { "blockedText", summit::FormatCount(tracker.Blocked()) }, { "sites", tracker.sites } });
    for (const auto& site : report.sites)
        sites.push_back({ { "site", site.site }, { "trackers", site.trackers }, { "blocked", site.blocked },
            { "blockedText", summit::FormatCount(site.blocked) } });
    return ToJava(env, json({ { "totals", TotalsJson(report.totals) }, { "trackers", trackers }, { "sites", sites },
        { "moreTrackers", report.moreTrackers }, { "moreSites", report.moreSites }, { "firstDay", report.firstDay },
        { "days", summit::PrivacyStats::kDays } }).dump());
}
