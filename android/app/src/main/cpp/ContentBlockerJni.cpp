// The Android app's bridge to Summit's built-in ad and tracker blocker
// (#346): the shared ContentBlockerService (src/core, as air/OS's Summit runs
// it: lists, updates, conversion, My filters) on the WPE engine's
// webkit_summit_content_blocker_* functions (Platform/summit/
// SummitContentBlockerWPE.cpp), the lists built into the APK's assets
// (resources/content-blocker) and libcurl for updates. Kotlin:
// works.airos.summit.browser.ContentBlockerNative.
#include "core/LoadError.h"
#include "core/ContentBlockerService.h"
#include "core/Profile.h"
#include "core/NetworkSettings.h"
#include "core/PageProtections.h"
#include "ui/PageScripts.h"

#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>
#include <android/log.h>
#include <curl/curl.h>
#include <dlfcn.h>
#include <jni.h>
#include <nlohmann/json.hpp>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

using nlohmann::json;

// PrivacyReportJni.cpp: the privacy statistics' count of an engine event.
void SummitPrivacyStatsEvent(uint64_t page, const std::string& kind, const char* url, const char* list, const char* type,
    const char* cname, const char* pageURL);

namespace {

using ReadyFunction = void (*)(uint64_t request, const char* error, int64_t size, double seconds, void* userData);
using EventFunction = void (*)(uint64_t page, const char* kind, const char* url, const char* list, const char* type, const char* cname,
    const char* pageURL, void* userData);
struct Engine {
    void (*compile)(const char*, const char*, const char*, uint64_t, ReadyFunction, void*) = nullptr;
    void (*lookUp)(const char*, const char*, uint64_t, ReadyFunction, void*) = nullptr;
    void (*remove)(const char*, const char*) = nullptr;
    void (*setLists)(const char* const*, size_t) = nullptr;
    // Each network session's own choices (#558).
    void (*setSessionSitePolicy)(void* session, const char*, const char*, int32_t) = nullptr;
    void (*setEventHandler)(EventFunction, void*) = nullptr;
    // CNAME uncloaking (#484); engines before it have none.
    void (*setCloakedTrackerHosts)(const char* const*, size_t) = nullptr;
    void (*cloakedTrackerHostsFollow)() = nullptr;
    bool complete() const { return compile && lookUp && remove && setLists && setSessionSitePolicy && setEventHandler; }
};

const Engine& engine()
{
    static Engine engine = [] {
        Engine e;
        // The engine is loaded (by wpeview) before this is used.
        if (void* webkit = dlopen("libWPEWebKit-2.0.so", RTLD_NOW | RTLD_NOLOAD)) {
            e.compile = reinterpret_cast<decltype(e.compile)>(dlsym(webkit, "webkit_summit_content_blocker_compile"));
            e.lookUp = reinterpret_cast<decltype(e.lookUp)>(dlsym(webkit, "webkit_summit_content_blocker_look_up"));
            e.remove = reinterpret_cast<decltype(e.remove)>(dlsym(webkit, "webkit_summit_content_blocker_remove"));
            e.setLists = reinterpret_cast<decltype(e.setLists)>(dlsym(webkit, "webkit_summit_content_blocker_set_lists"));
            e.setSessionSitePolicy = reinterpret_cast<decltype(e.setSessionSitePolicy)>(dlsym(webkit, "webkit_summit_content_blocker_set_session_site_policy"));
            e.setEventHandler = reinterpret_cast<decltype(e.setEventHandler)>(dlsym(webkit, "webkit_summit_content_blocker_set_event_handler"));
            e.setCloakedTrackerHosts = reinterpret_cast<decltype(e.setCloakedTrackerHosts)>(dlsym(webkit, "webkit_summit_content_blocker_set_cloaked_tracker_hosts"));
            e.cloakedTrackerHostsFollow = reinterpret_cast<decltype(e.cloakedTrackerHostsFollow)>(dlsym(webkit, "webkit_summit_content_blocker_cloaked_tracker_hosts_follow"));
        }
        if (!e.complete())
            __android_log_print(ANDROID_LOG_WARN, "Summit", "the engine has no Summit content blocker");
        return e;
    }();
    return engine;
}

JavaVM* gVM = nullptr;
jclass gNativeClass = nullptr;
jmethodID gOnEvent = nullptr;
jobject gAssets = nullptr;
AAssetManager* gAssetManager = nullptr;
std::mutex gLanguagesLock;
std::vector<std::string> gLanguages;

// What the protections did on each page (the shield, #319), by the engine's
// page identifier; main thread only (engine events and the UI).
struct PageState {
    summit::PageProtections protections;
    std::string pageURL, left;
};
std::map<uint64_t, PageState> gPages;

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

// The texts air/OS keeps as "blocker-NAME" resources (Summit.rdef), as assets.
std::string AssetName(const std::string& name)
{
    if (name == "scriptlets" || name == "redirects" || name == "Prepared/settings")
        return "content-blocker/" + name + ".json";
    if (name == "procedural" || name == "picker" || name == "generic")
        return "content-blocker/" + name + ".js";
    return "content-blocker/" + name + ".txt";
}

struct Transfer {
    const std::atomic<bool>& stopping;
    summit::ContentBlockerPlatform::Download download;
    bool tooLarge = false;
};

size_t WriteBody(char* data, size_t size, size_t count, void* context)
{
    auto& transfer = *static_cast<Transfer*>(context);
    const size_t bytes = size * count;
    // The largest lists are a few megabytes.
    if (transfer.download.body.size() + bytes > 64u << 20) {
        transfer.tooLarge = true;
        return 0;
    }
    try {
        transfer.download.body.append(data, bytes);
    } catch (...) {
        return 0;
    }
    return bytes;
}

size_t WriteHeader(char* data, size_t size, size_t count, void* context)
{
    auto& download = static_cast<Transfer*>(context)->download;
    const size_t bytes = size * count;
    std::string line(data, bytes);
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
        line.pop_back();
    const size_t colon = line.find(':');
    if (colon != std::string::npos) {
        std::string name = line.substr(0, colon);
        for (auto& c : name)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        std::string value = line.substr(colon + 1);
        while (!value.empty() && value.front() == ' ')
            value.erase(0, 1);
        if (name == "etag")
            download.etag = value;
        else if (name == "last-modified")
            download.lastModified = value;
    } else if (line.rfind("HTTP/", 0) == 0) {
        // A redirect's headers are not the list's.
        download.etag.clear();
        download.lastModified.clear();
    }
    return bytes;
}

int Progress(void* context, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    return static_cast<Transfer*>(context)->stopping.load() ? 1 : 0;
}

class PlatformAndroid final : public summit::ContentBlockerPlatform {
public:
    bool Supported() const override { return engine().complete(); }
    void Compile(const std::string& store, const std::string& identifier, const std::string& sourcePath, uint64_t request) override
    {
        engine().compile(store.c_str(), identifier.c_str(), sourcePath.c_str(), request, Ready, nullptr);
    }
    void LookUp(const std::string& store, const std::string& identifier, uint64_t request) override
    {
        engine().lookUp(store.c_str(), identifier.c_str(), request, Ready, nullptr);
    }
    void Remove(const std::string& store, const std::string& identifier) override { engine().remove(store.c_str(), identifier.c_str()); }
    void SetActive(const std::vector<std::string>& identifiers) override
    {
        std::vector<const char*> names;
        for (const auto& identifier : identifiers)
            names.push_back(identifier.c_str());
        engine().setLists(names.data(), names.size());
    }
    // CNAME uncloaking (#484): the engine's network process checks requests'
    // aliases against the tracker hosts.
    bool UncloaksTrackers() const override { return engine().setCloakedTrackerHosts; }
    // Looked for once the first page's load started (pageStarted), off the start's path.
    bool TrackerHostsAfterFirstLoad() const override { return true; }
    void TrackerHostsFollow() override
    {
        if (engine().cloakedTrackerHostsFollow)
            engine().cloakedTrackerHostsFollow();
    }
    void SetCloakedTrackerHosts(const std::vector<std::string>& hosts) override
    {
        std::vector<const char*> names;
        names.reserve(hosts.size());
        for (const auto& host : hosts)
            names.push_back(host.c_str());
        if (engine().setCloakedTrackerHosts)
            engine().setCloakedTrackerHosts(names.data(), names.size());
    }
    // The APK's (#747), written where they are used: assets are no files.
    bool InstallPrepared(const std::filesystem::path& store, std::string& settings) override
    {
        settings = BuiltInText("Prepared/settings");
        AAssetDir* folder = !settings.empty() && gAssetManager ? AAssetManager_openDir(gAssetManager, "content-blocker/Prepared/Store") : nullptr;
        if (!folder)
            return false;
        bool good = true;
        size_t files = 0;
        while (const char* name = good ? AAssetDir_getNextFileName(folder) : nullptr) {
            AAsset* asset = AAssetManager_open(gAssetManager, (std::string("content-blocker/Prepared/Store/") + name).c_str(), AASSET_MODE_STREAMING);
            std::ofstream file(store / name, std::ios::binary | std::ios::trunc);
            std::vector<char> part(256 * 1024);
            int read = asset ? 1 : -1;
            while (read > 0 && file.good()) {
                read = AAsset_read(asset, part.data(), part.size());
                if (read > 0)
                    file.write(part.data(), read);
            }
            if (asset)
                AAsset_close(asset);
            file.close();
            good = !read && file.good();
            ++files;
        }
        AAssetDir_close(folder);
        return good && files;
    }
    std::string BuiltInText(const std::string& name) override
    {
        std::string text;
        if (!gAssetManager)
            return text;
        AAsset* asset = AAssetManager_open(gAssetManager, AssetName(name).c_str(), AASSET_MODE_BUFFER);
        if (!asset)
            return text;
        const off64_t length = AAsset_getLength64(asset);
        if (const void* data = AAsset_getBuffer(asset); data && length > 0)
            text.assign(static_cast<const char*>(data), static_cast<size_t>(length));
        AAsset_close(asset);
        return text;
    }
    std::vector<std::string> Languages() override
    {
        std::lock_guard lock(gLanguagesLock);
        return gLanguages;
    }
    Download Fetch(const std::string& url, const std::string& etag, const std::string& lastModified, bool plainHTTP,
        const std::atomic<bool>& stopping, std::string& error) override
    {
        static std::once_flag initialized;
        std::call_once(initialized, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
        Transfer transfer { stopping };
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        if (!curl) {
            error = "libcurl did not start";
            return transfer.download;
        }
        auto* handle = curl.get();
        const char* protocols = plainHTTP ? "http,https" : "https";
        curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
        // The generic user agent and TLS 1.2 or later of all Summit's own requests (#417).
        curl_easy_setopt(handle, CURLOPT_USERAGENT, summit::network::kBackgroundUserAgent);
        curl_easy_setopt(handle, CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2));
        curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(handle, CURLOPT_MAXREDIRS, 5L);
        curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, protocols);
        curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS_STR, protocols);
        curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 20L);
        curl_easy_setopt(handle, CURLOPT_LOW_SPEED_LIMIT, 256L);
        curl_easy_setopt(handle, CURLOPT_LOW_SPEED_TIME, 60L);
        curl_easy_setopt(handle, CURLOPT_TIMEOUT, 600L);
        curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
        // Android's trusted roots (libcurl has no default there).
        curl_easy_setopt(handle, CURLOPT_CAPATH, access("/apex/com.android.conscrypt/cacerts", R_OK) == 0
            ? "/apex/com.android.conscrypt/cacerts" : "/system/etc/security/cacerts");
        // The lists compress about tenfold.
        curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
        curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, WriteBody);
        curl_easy_setopt(handle, CURLOPT_WRITEDATA, &transfer);
        curl_easy_setopt(handle, CURLOPT_HEADERFUNCTION, WriteHeader);
        curl_easy_setopt(handle, CURLOPT_HEADERDATA, &transfer);
        curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, Progress);
        curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &transfer);
        curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
        curl_slist* list = nullptr;
        if (!etag.empty())
            list = curl_slist_append(list, ("If-None-Match: " + etag).c_str());
        if (!lastModified.empty())
            list = curl_slist_append(list, ("If-Modified-Since: " + lastModified).c_str());
        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(list, curl_slist_free_all);
        if (list)
            curl_easy_setopt(handle, CURLOPT_HTTPHEADER, list);
        // Last: it may narrow what a redirect can lead to.
        summit::network::ApplyToCurl(handle, url);
        const CURLcode result = curl_easy_perform(handle);
        curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &transfer.download.status);
        if (stopping.load())
            error = "stopped";
        else if (transfer.tooLarge)
            error = "the list was larger than expected";
        else if (result != CURLE_OK)
            error = curl_easy_strerror(result);
        return std::move(transfer.download);
    }

private:
    static void Ready(uint64_t request, const char* error, int64_t size, double seconds, void*)
    {
        summit::ContentBlockerService::Shared().EngineAnswered(request, error ? error : "", size, seconds);
    }
};

// What the lists did on a page, on the main thread (where the engine runs).
void OnEngineEvent(uint64_t page, const char* kind, const char* url, const char* list, const char* type, const char* cname,
    const char* pageURL, void*)
{
    const std::string kindText = kind ? kind : "", pageText = pageURL ? pageURL : "";
    if (kindText == "read" && !gPages.contains(page))
        return;
    auto& state = gPages[page];
    // Late events of the page being left (its frames' last requests) are not
    // the new page's; an HTTPS upgrade is the new page's own.
    if (!state.left.empty() && state.left != state.pageURL && pageText == state.left && kindText != "https")
        return;
    if (state.pageURL.empty())
        state.pageURL = pageText;
    if (kindText == "read") {
        bool newAttempt;
        if (!state.protections.AddRead(url ? url : "", type ? type : "", &newAttempt))
            return;
        if (newAttempt)
            SummitPrivacyStatsEvent(page, kindText, url, list, type, cname, pageURL);
    } else {
        SummitPrivacyStatsEvent(page, kindText, url, list, type, cname, pageURL);
        if (!state.protections.Add(kindText, url ? url : "", list ? list : "", cname ? cname : ""))
            return;
    }
    if (!gVM || !gNativeClass || !gOnEvent)
        return;
    JNIEnv* env = nullptr;
    bool attached = false;
    if (gVM->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) {
        if (gVM->AttachCurrentThread(&env, nullptr) != JNI_OK)
            return;
        attached = true;
    }
    env->CallStaticVoidMethod(gNativeClass, gOnEvent, static_cast<jlong>(page), static_cast<jint>(state.protections.Stopped()));
    if (env->ExceptionCheck())
        env->ExceptionClear();
    if (attached)
        gVM->DetachCurrentThread();
}

json ListJson(const summit::ContentBlockerService::ListState& state)
{
    return { { "name", state.list.name }, { "title", state.list.title }, { "category", summit::contentblocker::CategoryName(state.list.category) },
        { "enabled", state.enabled }, { "source", state.source }, { "updated", state.updated }, { "version", state.version },
        { "homepage", state.homepage }, { "licence", state.list.licence }, { "rules", state.rules }, { "error", state.error },
        { "custom", state.list.category == summit::contentblocker::Category::Custom },
        { "url", state.list.urls.empty() ? std::string() : state.list.urls.front() } };
}

} // namespace

// Safe Browsing shares the blocker's transport and cancellation support.
// Android only uses built-in HTTPS publishers.
summit::ContentBlockerPlatform::Download SummitFetchSafeList(const std::string& url, const std::string& etag,
    const std::string& lastModified, bool, const std::atomic<bool>& stopping, std::string& error)
{
    PlatformAndroid platform;
    return platform.Fetch(url, etag, lastModified, false, stopping, error);
}

// Also PrivacyJni.cpp's: link privacy's lists (#529), fetched as the
// blocker's are (Summit's own request, no cookies). Blocking.
summit::ContentBlockerPlatform::Download SummitFetchList(const std::string& url, std::string& error)
{
    static const std::atomic<bool> never { false };
    PlatformAndroid platform;
    return platform.Fetch(url, { }, { }, false, never, error);
}

// Of SummitCoreJni.cpp.
extern std::mutex gLock;
extern summit::Profile gProfile;

#define SUMMIT_BLOCKER_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_ContentBlockerNative_##name

// Once the engine is loaded: reads what was compiled before, applies it and
// starts the updater thread. languages: the system's, comma-separated.
SUMMIT_BLOCKER_JNI(jboolean, start)(JNIEnv* env, jclass type, jobject assets, jstring directory, jstring level, jstring languages)
{
    env->GetJavaVM(&gVM);
    if (!gNativeClass) {
        gNativeClass = static_cast<jclass>(env->NewGlobalRef(type));
        gOnEvent = env->GetStaticMethodID(gNativeClass, "onEvent", "(JI)V");
    }
    if (!gAssets && assets) {
        gAssets = env->NewGlobalRef(assets);
        gAssetManager = AAssetManager_fromJava(env, gAssets);
    }
    {
        std::lock_guard lock(gLanguagesLock);
        gLanguages.clear();
        std::string text = ToString(env, languages);
        for (size_t at = 0; at < text.size();) {
            const size_t end = std::min(text.find(',', at), text.size());
            if (end > at)
                gLanguages.push_back(text.substr(at, end - at));
            at = end + 1;
        }
    }
    auto& service = summit::ContentBlockerService::Shared();
    service.SetPlatform(std::make_unique<PlatformAndroid>());
    if (!engine().complete())
        return false;
    engine().setEventHandler(OnEngineEvent, nullptr);
    // SUMMIT_CONTENT_BLOCKER=0 (files/summit.env in debug builds): none at all, for comparisons.
    if (const char* setting = std::getenv("SUMMIT_CONTENT_BLOCKER"); setting && !std::strcmp(setting, "0"))
        return false;
    service.Start(ToString(env, directory),
        summit::contentblocker::ParseLevel(ToString(env, level)).value_or(summit::contentblocker::Level::Standard));
    return true;
}

// Web fonts (#639): the profile's choice for every site and the sites' own.
SUMMIT_BLOCKER_JNI(void, applyWebFonts)(JNIEnv*, jclass)
{
    std::string everywhere;
    std::map<std::string, std::string> sites;
    {
        std::lock_guard lock(gLock);
        everywhere = gProfile.webFonts;
        sites = gProfile.WebFontSites();
    }
    summit::ContentBlockerService::Shared().SetWebFonts(everywhere, sites);
}

SUMMIT_BLOCKER_JNI(void, setLevel)(JNIEnv* env, jclass, jstring level)
{
    if (auto parsed = summit::contentblocker::ParseLevel(ToString(env, level)))
        summit::ContentBlockerService::Shared().SetLevel(*parsed);
}

// Whether private or Tor sessions exist: at Off their pages still block at
// Standard (#463), so the lists are in use while one does (#559).
SUMMIT_BLOCKER_JNI(void, setPrivateSessions)(JNIEnv*, jclass, jboolean open)
{
    summit::ContentBlockerService::Shared().SetPrivateSessions(open);
}

// A site's choice ("content-blocker", "cookie-notices", "annoyances"...; site
// "*" the default; -1 forgets it) in one engine context's network session
// (#558: private and Tor sessions have their own), for the pages that load
// from now on.
SUMMIT_BLOCKER_JNI(void, setSessionSitePolicy)(JNIEnv* env, jclass, jlong session, jstring policy, jstring site, jint value)
{
    if (session && engine().complete())
        engine().setSessionSitePolicy(reinterpret_cast<void*>(session), ToString(env, policy).c_str(), ToString(env, site).c_str(), value);
}

SUMMIT_BLOCKER_JNI(jstring, status)(JNIEnv* env, jclass)
{
    return ToJava(env, summit::ContentBlockerService::Shared().StatusJSON());
}

SUMMIT_BLOCKER_JNI(jstring, lists)(JNIEnv* env, jclass)
{
    json result = json::array();
    for (const auto& state : summit::ContentBlockerService::Shared().Lists())
        result.push_back(ListJson(state));
    return ToJava(env, result.dump());
}

SUMMIT_BLOCKER_JNI(void, setListEnabled)(JNIEnv* env, jclass, jstring name, jboolean enabled)
{
    summit::ContentBlockerService::Shared().SetListEnabled(ToString(env, name), enabled);
}

// {"name"} or {"error"}.
SUMMIT_BLOCKER_JNI(jstring, addList)(JNIEnv* env, jclass, jstring url)
{
    std::string error;
    const std::string name = summit::ContentBlockerService::Shared().AddList(ToString(env, url), error);
    return ToJava(env, (name.empty() ? json { { "error", error } } : json { { "name", name } }).dump());
}

SUMMIT_BLOCKER_JNI(jstring, addListFile)(JNIEnv* env, jclass, jstring path)
{
    std::string error;
    const std::string name = summit::ContentBlockerService::Shared().AddListFile(ToString(env, path), error);
    return ToJava(env, (name.empty() ? json { { "error", error } } : json { { "name", name } }).dump());
}

SUMMIT_BLOCKER_JNI(void, removeList)(JNIEnv* env, jclass, jstring name)
{
    summit::ContentBlockerService::Shared().RemoveList(ToString(env, name));
}

SUMMIT_BLOCKER_JNI(jboolean, switchOn)(JNIEnv* env, jclass, jstring name)
{
    return summit::ContentBlockerService::Shared().SwitchOn(ToString(env, name));
}

SUMMIT_BLOCKER_JNI(void, setSwitch)(JNIEnv* env, jclass, jstring name, jboolean on)
{
    summit::ContentBlockerService::Shared().SetSwitch(ToString(env, name), on);
}

// Click to load (#469): air/OS's placeholder script (src/ui/PageScripts.cpp),
// which the app runs in a world of its own with the "summitEmbeds" handler.
SUMMIT_BLOCKER_JNI(jstring, embedsScript)(JNIEnv* env, jclass)
{
    return ToJava(env, summit::kEmbedsScript);
}

// Whether a site's embeds are stopped (placeholders), when the blocker runs and
// the site's shields are up: the switch is on and the site is not allowed.
// Private and Tor tabs block also at Off (#559).
SUMMIT_BLOCKER_JNI(jboolean, embedsStopped)(JNIEnv* env, jclass, jstring site, jboolean privateTab)
{
    auto& blocker = summit::ContentBlockerService::Shared();
    return (blocker.CurrentLevel() != summit::contentblocker::Level::Off || privateTab) && blocker.SwitchOn("embeds")
        && !blocker.EmbedsAllowed(ToString(env, site));
}

// A placeholder's Load (frames: the addresses it lets through on site) or
// "Always for this site" (always, not for private windows). Waits up to 15 s
// for the engine to have the new exceptions: call it off the main thread.
// True when the page may go ahead.
SUMMIT_BLOCKER_JNI(jboolean, allowEmbeds)(JNIEnv* env, jclass, jstring siteString, jboolean always, jobjectArray frames)
{
    auto& blocker = summit::ContentBlockerService::Shared();
    const std::string site = ToString(env, siteString);
    bool changed = false;
    if (always) {
        blocker.SetEmbedsAllowed(site, true);
        changed = true;
    }
    const jsize count = frames ? std::min<jsize>(env->GetArrayLength(frames), 50) : 0;
    for (jsize i = 0; i < count; ++i) {
        auto* frame = static_cast<jstring>(env->GetObjectArrayElement(frames, i));
        if (frame)
            changed = blocker.AllowEmbedFrame(site, ToString(env, frame)) || changed;
        env->DeleteLocalRef(frame);
    }
    return changed && blocker.WaitForEmbedRules(std::chrono::seconds(15));
}

// Forgets "Always for this site" (the shield panel's Forget This Site).
SUMMIT_BLOCKER_JNI(void, forgetEmbeds)(JNIEnv* env, jclass, jstring site)
{
    summit::ContentBlockerService::Shared().SetEmbedsAllowed(ToString(env, site), false);
}

// The list that blocks a page whole (#636: mostly Badware risks), or null: {"list", "text": why the page was stopped,
// "dangerous"}. kind: BrowsingKind of the page's tab (0 ordinary, 1 private, 2 Tor).
SUMMIT_BLOCKER_JNI(jstring, pageBlocked)(JNIEnv* env, jclass, jstring urlString, jint kind)
{
    const std::string url = ToString(env, urlString);
    const auto block = summit::ContentBlockerService::Shared().PageBlockedBy(url, static_cast<summit::BrowsingKind>(kind));
    if (block.empty())
        return nullptr;
    return ToJava(env, json({ { "list", block.list }, { "dangerous", block.dangerous },
        { "text", summit::ContentBlockerService::PageBlockExplanation(block, summit::LoadFailureHost(url)) } }).dump());
}

// Visit This Site Anyway, kept for the site (until the last tab of the kind closes for a private or a Tor one); or forget it.
SUMMIT_BLOCKER_JNI(void, setPageAllowed)(JNIEnv* env, jclass, jstring url, jint kind, jboolean allowed)
{
    summit::ContentBlockerService::Shared().SetPageAllowed(ToString(env, url), static_cast<summit::BrowsingKind>(kind), allowed);
}

// A frame a list blocks whole was stopped: the shield counts it. The page's count now, or -1 when it had it already.
SUMMIT_BLOCKER_JNI(jint, frameStopped)(JNIEnv* env, jclass, jlong page, jstring url, jstring list)
{
    auto found = gPages.find(static_cast<uint64_t>(page));
    if (found == gPages.end() || !found->second.protections.Add("page", ToString(env, url), ToString(env, list), ""))
        return -1;
    return static_cast<jint>(found->second.protections.Stopped());
}

SUMMIT_BLOCKER_JNI(jstring, myFilters)(JNIEnv* env, jclass)
{
    return ToJava(env, summit::ContentBlockerService::Shared().MyFilters());
}

SUMMIT_BLOCKER_JNI(void, setMyFilters)(JNIEnv* env, jclass, jstring text)
{
    summit::ContentBlockerService::Shared().SetMyFilters(ToString(env, text));
}

SUMMIT_BLOCKER_JNI(jboolean, addMyFilter)(JNIEnv* env, jclass, jstring rule)
{
    return summit::ContentBlockerService::Shared().AddMyFilter(ToString(env, rule));
}

// [{"line", "reason"}]: the lines of My filters Summit does not apply.
SUMMIT_BLOCKER_JNI(jstring, problems)(JNIEnv* env, jclass, jstring text)
{
    json result = json::array();
    for (const auto& [line, reason] : summit::ContentBlockerService::Problems(ToString(env, text)))
        result.push_back({ { "line", line }, { "reason", reason } });
    return ToJava(env, result.dump());
}

SUMMIT_BLOCKER_JNI(void, updateNow)(JNIEnv*, jclass)
{
    summit::ContentBlockerService::Shared().UpdateNow();
}

// {"list", "title", "category", "tracker"}: why a request was stopped.
SUMMIT_BLOCKER_JNI(jstring, whyBlocked)(JNIEnv* env, jclass, jstring url, jstring identifier)
{
    const auto why = summit::ContentBlockerService::Shared().WhyBlocked(ToString(env, url), ToString(env, identifier));
    return ToJava(env, json({ { "list", why.list }, { "title", why.title }, { "category", summit::contentblocker::CategoryName(why.category) },
        { "tracker", why.tracker } }).dump());
}

// The regional lists offered for the system's language, once.
SUMMIT_BLOCKER_JNI(jstring, regionalOffer)(JNIEnv* env, jclass)
{
    json result = json::array();
    for (const auto& list : summit::ContentBlockerService::Shared().RegionalOffer())
        result.push_back({ { "name", list.name }, { "title", list.title } });
    return ToJava(env, result.dump());
}

SUMMIT_BLOCKER_JNI(void, answerRegionalOffer)(JNIEnv*, jclass, jboolean accept)
{
    summit::ContentBlockerService::Shared().AnswerRegionalOffer(accept);
}

// A main-frame load of a page starts its protections again (pageURL: the
// address it loads); a page that went is forgotten (pageURL empty).
SUMMIT_BLOCKER_JNI(void, pageStarted)(JNIEnv* env, jclass, jlong page, jstring pageURL)
{
    const std::string url = ToString(env, pageURL);
    if (url.empty()) {
        gPages.erase(static_cast<uint64_t>(page));
        return;
    }
    summit::ContentBlockerService::Shared().PageLoadStarted();
    auto& state = gPages[static_cast<uint64_t>(page)];
    if (state.pageURL == url && state.protections.Empty())
        return;
    state.left = state.pageURL;
    state.pageURL = url;
    state.protections.Clear();
}

// The shield panel's contents for a page: the counts and, by site, why.
SUMMIT_BLOCKER_JNI(jstring, pageProtections)(JNIEnv* env, jclass, jlong page)
{
    auto found = gPages.find(static_cast<uint64_t>(page));
    if (found == gPages.end())
        return ToJava(env, json({ { "stopped", 0 } }).dump());
    const auto& protections = found->second.protections;
    auto& service = summit::ContentBlockerService::Shared();
    json readers = json::array();
    for (const auto& reader : protections.readers)
        readers.push_back({ { "site", reader.site }, { "description", reader.Description() } });
    json sites = json::array();
    for (const auto& site : protections.sites) {
        json reasons = json::array();
        for (const auto& reason : site.reasons) {
            std::string title;
            if (reason.kind == "blocked" || reason.kind == "redirected")
                title = service.WhyBlocked(reason.sampleURL, reason.list).title;
            else if (reason.kind == "page")
                title = service.PageBlockOf(reason.list).title;
            reasons.push_back({ { "kind", reason.kind }, { "count", reason.count }, { "title", title }, { "cname", reason.cname } });
        }
        sites.push_back({ { "site", site.site }, { "count", site.count }, { "reasons", reasons } });
    }
    return ToJava(env, json({ { "stopped", protections.Stopped() }, { "blocked", protections.blocked }, { "redirected", protections.redirected },
        { "cloaked", protections.cloaked }, { "https", protections.https }, { "hidden", protections.hidden },
        { "cookieNoticeHidden", protections.cookieNoticeHidden }, { "sites", sites }, { "readers", readers } }).dump());
}
