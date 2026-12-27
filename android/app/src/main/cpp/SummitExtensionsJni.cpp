// The Android app's bridge to Summit's WebExtensions: the engine's
// webkit_summit_extensions_* API (Source/WebKit/UIProcess/Extensions/wpe/
// SummitExtensionsWPE.cpp, the WPE counterpart of BWebKitContext's extension
// methods) and the shared catalog of installed extensions (core/ExtensionCatalog,
// as air/OS's Summit keeps it). Kotlin: works.airos.summit.extensions.ExtensionsNative.
#include "AppNetwork.h"
#include "core/BlockingRules.h"
#include "core/ExtensionCatalog.h"
#include "core/ExtensionIdentity.h"
#include "core/ExtensionManagement.h"
#include "core/ExtensionPackage.h"
#include "core/ExtensionShortcut.h"
#include "core/NetworkSettings.h"
#include "core/RequestRoute.h"
#include "core/ExtensionStore.h"
#include "core/ExtensionStoreDownload.h"
#include "core/ExtensionUpdate.h"
#include "core/ExtensionUpdateCheck.h"
#include "core/LinkPrivacy.h"
#include <ctime>
#include <map>
#include "core/StoreOffer.h"
#include "core/Profile.h"

#include <fstream>
#include <android/log.h>
#include <dlfcn.h>
#include <jni.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

using nlohmann::json;

// The profile (SummitCoreJni.cpp), for the proxy Settings chose.
void RegisterScreenProjection(JNIEnv*);
extern summit::Profile gProfile;
extern std::mutex gLock;

namespace {

using Sink = void (*)(const char*, void*);
using InitializeFunction = void (*)(void* session, const char* storage, Sink, void*);
using RequestFunction = char* (*)(const char*);
using PageIdFunction = uint64_t (*)(void* webView);
using AttachPrivateSessionFunction = void (*)(void* session);
using FreeFunction = void (*)(void*);

struct Engine {
    InitializeFunction initialize = nullptr;
    RequestFunction request = nullptr;
    PageIdFunction pageId = nullptr;
    AttachPrivateSessionFunction attachPrivateSession = nullptr;
    FreeFunction free = nullptr;
};

JavaVM* gVM = nullptr;
jclass gNativeClass = nullptr;
jmethodID gOnEvent = nullptr;
std::unique_ptr<summit::ExtensionCatalog> gCatalog;
std::mutex gCatalogLock;

const Engine& engine()
{
    static Engine engine = [] {
        Engine e;
        // The engine and GLib are loaded (by wpeview) before this is used.
        void* webkit = dlopen("libWPEWebKit-2.0.so", RTLD_NOW | RTLD_NOLOAD);
        void* glib = dlopen("libglib-2.0.so", RTLD_NOW | RTLD_NOLOAD);
        if (webkit) {
            e.initialize = reinterpret_cast<InitializeFunction>(dlsym(webkit, "webkit_summit_extensions_initialize"));
            e.attachPrivateSession = reinterpret_cast<AttachPrivateSessionFunction>(dlsym(webkit, "webkit_summit_extensions_attach_private_session"));
            e.request = reinterpret_cast<RequestFunction>(dlsym(webkit, "webkit_summit_extensions_request"));
            e.pageId = reinterpret_cast<PageIdFunction>(dlsym(webkit, "webkit_summit_extensions_page_identifier"));
        }
        if (glib)
            e.free = reinterpret_cast<FreeFunction>(dlsym(glib, "g_free"));
        if (!e.initialize || !e.request)
            __android_log_print(ANDROID_LOG_WARN, "Summit", "the engine has no Summit WebExtensions");
        return e;
    }();
    return engine;
}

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

// Engine events, on the main thread (where the engine runs its sink).
void onEngineEvent(const char* text, void*)
{
    if (!gVM || !gNativeClass || !gOnEvent || !text)
        return;
    JNIEnv* env = nullptr;
    bool attached = false;
    if (gVM->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) {
        if (gVM->AttachCurrentThread(&env, nullptr) != JNI_OK)
            return;
        attached = true;
    }
    jstring event = ToJava(env, text);
    env->CallStaticVoidMethod(gNativeClass, gOnEvent, event);
    if (env->ExceptionCheck())
        env->ExceptionClear();
    env->DeleteLocalRef(event);
    if (attached)
        gVM->DetachCurrentThread();
}

json EntryJson(const summit::InstalledExtension& e)
{
    return { { "identifier", e.identifier }, { "name", e.name }, { "version", e.version }, { "fingerprint", e.fingerprint },
        { "package", e.package }, { "enabled", e.enabled }, { "allowFileURLs", e.allowFileURLs },
        { "allowPrivateBrowsing", e.allowPrivateBrowsing }, { "restrictPrivateBrowsing", e.restrictPrivateBrowsing.value_or(false) }, { "installationOrder", e.installationOrder }, { "source", e.source },
        { "permissions", e.permissions }, { "origins", e.origins }, { "uninstallURL", e.uninstallURL },
        { "autoUpdate", e.autoUpdate }, { "checked", e.checked }, { "updated", e.updated } };
}

// The catalog's entry of an installed extension (with gCatalogLock held).
std::optional<summit::InstalledExtension> FindEntry(const std::string& identifier)
{
    std::vector<summit::InstalledExtension> entries;
    std::string error;
    if (!gCatalog || !gCatalog->Load(entries, error))
        return std::nullopt;
    for (auto& entry : entries) {
        if (entry.identifier == identifier)
            return entry;
    }
    return std::nullopt;
}

// A function of the engine or of GLib, looked up once (an older engine lacks Summit's).
void* EngineSymbol(const char* name)
{
    void* webkit = dlopen("libWPEWebKit-2.0.so", RTLD_NOW | RTLD_NOLOAD);
    return webkit ? dlsym(webkit, name) : nullptr;
}

} // namespace

#define SUMMIT_EXT_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_extensions_ExtensionsNative_##name

SUMMIT_EXT_JNI(jstring, startupURL)(JNIEnv* env, jclass, jstring manifest)
{
    return ToJava(env, summit::ExtensionStartupURL(json::parse(ToString(env, manifest), nullptr, false)));
}

// core/BlockingRules.h: rules that the engine still compiles (#1072, #1213).
static std::vector<std::string> Strings(JNIEnv* env, jstring list)
{
    std::vector<std::string> result;
    if (const auto items = json::parse(ToString(env, list), nullptr, false); items.is_array())
        for (const auto& item : items)
            if (item.is_string())
                result.push_back(item.get<std::string>());
    return result;
}

SUMMIT_EXT_JNI(jboolean, mayHaveBlockingRules)(JNIEnv* env, jclass, jstring permissions)
{
    return summit::MayHaveBlockingRules(Strings(env, permissions));
}

SUMMIT_EXT_JNI(jstring, blockingSoonText)(JNIEnv* env, jclass, jstring names, jint delay)
{
    return ToJava(env, summit::BlockingSoonText(Strings(env, names), static_cast<summit::BlockingDelay>(delay)));
}

// sinceLoaded: -1 while the extension is still loading. compiling: 1 or 0, and -1 when the engine does not say.
static summit::RulesProgress Progress(jlong sinceStart, jlong sinceLoaded, jint compiling)
{
    summit::RulesProgress progress { sinceStart };
    if (sinceLoaded >= 0)
        progress.sinceLoadedMs = sinceLoaded;
    if (compiling >= 0)
        progress.compiling = compiling > 0;
    return progress;
}

SUMMIT_EXT_JNI(jboolean, pagesWaitForRules)(JNIEnv*, jclass, jlong sinceStart, jlong sinceLoaded, jint compiling)
{
    return summit::PagesWaitForRules(Progress(sinceStart, sinceLoaded, compiling));
}

// Why it does not block yet (summit::BlockingDelay). The notice names the extensions with the smallest number.
SUMMIT_EXT_JNI(jint, blockingDelay)(JNIEnv*, jclass, jlong sinceStart, jlong sinceLoaded, jint compiling)
{
    return static_cast<jint>(summit::BlockingDelayOf(Progress(sinceStart, sinceLoaded, compiling)));
}

// What the time from one look at the rules to the next counts (summit::RulesClock).
SUMMIT_EXT_JNI(jlong, rulesTurn)(JNIEnv*, jclass, jlong last, jlong now)
{
    return summit::RulesClock(last).Look(now);
}

SUMMIT_EXT_JNI(jlong, blockingNoticeAfter)(JNIEnv*, jclass)
{
    return summit::kBlockingNoticeAfterMs;
}

// Rules that are not in force, and will not be (#1276): the engine's words, one of each for every extension.
SUMMIT_EXT_JNI(jstring, blockingFaultText)(JNIEnv* env, jclass, jstring names, jstring faults, jbooleanArray earlier)
{
    const auto extensions = Strings(env, names), reasons = Strings(env, faults);
    std::vector<jboolean> apply(env->GetArrayLength(earlier));
    env->GetBooleanArrayRegion(earlier, 0, static_cast<jsize>(apply.size()), apply.data());
    std::vector<summit::BlockingFault> all;
    for (size_t i = 0; i < extensions.size() && i < reasons.size() && i < apply.size(); ++i)
        all.push_back({ extensions[i], summit::ParseRulesFault(reasons[i]), apply[i] == JNI_TRUE });
    return ToJava(env, summit::BlockingFaultText(all));
}

SUMMIT_EXT_JNI(jstring, blockingFaultReason)(JNIEnv* env, jclass, jstring fault, jboolean earlier)
{
    return ToJava(env, summit::BlockingFaultReason({ { }, summit::ParseRulesFault(ToString(env, fault)), earlier == JNI_TRUE }));
}

// Whether a tab at url shows the page an extension sets for the start: it, or another one of its site.
SUMMIT_EXT_JNI(jboolean, isStartupPage)(JNIEnv* env, jclass, jstring url, jstring startupURL)
{
    const auto shown = ToString(env, url), page = ToString(env, startupURL);
    return shown == page || summit::linkprivacy::SameSite(shown, page);
}

SUMMIT_EXT_JNI(jboolean, mayOverrideStartup)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gCatalogLock);
    return gCatalog && gCatalog->MayOverrideStartup();
}

SUMMIT_EXT_JNI(jstring, updateSearchProvider)(JNIEnv* env, jclass, jstring identifier, jstring manifest, jstring baseURL)
{
    const auto id = ToString(env, identifier);
    auto provider = summit::ParseExtensionOverrides(ToString(env, manifest), ToString(env, baseURL), id).searchProvider;
    const auto request = provider && provider->requestsDefault ? provider->name : std::string();
    summit::UpdateExtensionSearchEngine(id, std::move(provider));
    return ToJava(env, request);
}

// Starts the engine's extensions for a network session (WebContext's handle).
// catalogDirectory holds the installed packages and their record.
SUMMIT_EXT_JNI(jboolean, initialize)(JNIEnv* env, jclass type, jlong session, jstring storage, jstring catalogDirectory)
{
    env->GetJavaVM(&gVM);
    if (!gNativeClass) {
        gNativeClass = static_cast<jclass>(env->NewGlobalRef(type));
        gOnEvent = env->GetStaticMethodID(gNativeClass, "onEvent", "(Ljava/lang/String;)V");
    }
    {
        std::lock_guard lock(gCatalogLock);
        gCatalog = std::make_unique<summit::ExtensionCatalog>(ToString(env, catalogDirectory));
    }
    auto& e = engine();
    if (!e.initialize || !session)
        return false;
    auto storageDirectory = ToString(env, storage);
    e.initialize(reinterpret_cast<void*>(session), storageDirectory.c_str(), onEngineEvent, nullptr);
    RegisterScreenProjection(env);
    return true;
}

SUMMIT_EXT_JNI(jstring, request)(JNIEnv* env, jclass, jstring requestJson)
{
    auto& e = engine();
    if (!e.request)
        return ToJava(env, "{\"error\":\"unavailable\"}");
    auto text = ToString(env, requestJson);
    char* answer = e.request(text.c_str());
    std::string result = answer ? answer : "{}";
    if (answer && e.free)
        e.free(answer);
    return ToJava(env, result);
}

SUMMIT_EXT_JNI(void, attachPrivateSession)(JNIEnv*, jclass, jlong session)
{
    if (auto attach = engine().attachPrivateSession)
        attach(reinterpret_cast<void*>(session));
}

// The engine's identifier of a page (WebPage's handle): its WebPageProxyIdentifier,
// which browser commands and tab lists name tabs by.
SUMMIT_EXT_JNI(jlong, pageId)(JNIEnv*, jclass, jlong webView)
{
    auto& e = engine();
    return e.pageId && webView ? static_cast<jlong>(e.pageId(reinterpret_cast<void*>(webView))) : 0;
}

// The installed extensions: [{identifier, name, version, package, path, ...}].
SUMMIT_EXT_JNI(jstring, catalog)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gCatalogLock);
    json list = json::array();
    std::vector<summit::InstalledExtension> entries;
    std::string error;
    if (gCatalog && gCatalog->Load(entries, error)) {
        for (auto& entry : entries) {
            auto item = EntryJson(entry);
            item["path"] = gCatalog->PackagePath(entry).string();
            list.push_back(item);
        }
    }
    return ToJava(env, list.dump());
}

// Copies a package into the catalog's staging area; returns {"staged": path} or {"error"}.
// The staged copy is kept until installStaged or discardStaged.
namespace {
std::unique_ptr<summit::StagedExtensionPackage> gStaged;
}

SUMMIT_EXT_JNI(jstring, stage)(JNIEnv* env, jclass, jstring source)
{
    std::lock_guard lock(gCatalogLock);
    std::string error;
    gStaged = gCatalog ? gCatalog->Stage(ToString(env, source), error) : nullptr;
    json result = { { "error", error.empty() ? "no catalog" : error } };
    if (gStaged) {
        // As air/OS's installer (src/ui/ExtensionInstaller.cpp): the package is
        // named by its staging directory, and installs after the others.
        std::vector<summit::InstalledExtension> entries;
        std::string ignored;
        gCatalog->Load(entries, ignored);
        result = { { "staged", gStaged->Path().string() }, { "package", gStaged->Path().parent_path().filename().string() },
            { "order", summit::ExtensionCatalog::NextInstallationOrder(entries) } };
    }
    return ToJava(env, result.dump());
}

// Records the staged package as installed (entry: the fields of EntryJson). Returns an error or "".
SUMMIT_EXT_JNI(jstring, installStaged)(JNIEnv* env, jclass, jstring entryJson)
{
    std::lock_guard lock(gCatalogLock);
    if (!gCatalog || !gStaged)
        return ToJava(env, "nothing staged");
    json in = json::parse(ToString(env, entryJson), nullptr, false);
    if (in.is_discarded())
        return ToJava(env, "bad entry");
    summit::InstalledExtension entry;
    entry.identifier = in.value("identifier", "");
    entry.name = in.value("name", "");
    entry.version = in.value("version", "");
    entry.fingerprint = in.value("fingerprint", "");
    entry.source = in.value("source", "");
    entry.allowPrivateBrowsing = in.value("allowPrivateBrowsing", false);
    entry.permissions = in.value("permissions", std::vector<std::string> {});
    entry.origins = in.value("origins", std::vector<std::string> {});
    std::vector<summit::InstalledExtension> existing;
    std::string error;
    gCatalog->Load(existing, error);
    entry.package = in.value("package", "");
    entry.installationOrder = in.value("installationOrder", summit::ExtensionCatalog::NextInstallationOrder(existing));
    error.clear();
    bool installed = gCatalog->Install(*gStaged, entry, error);
    gStaged.reset();
    return ToJava(env, installed ? "" : error);
}

SUMMIT_EXT_JNI(void, discardStaged)(JNIEnv*, jclass)
{
    std::lock_guard lock(gCatalogLock);
    gStaged.reset();
}

SUMMIT_EXT_JNI(jstring, forget)(JNIEnv* env, jclass, jstring identifier)
{
    std::lock_guard lock(gCatalogLock);
    std::string error;
    if (!gCatalog || !gCatalog->Forget(ToString(env, identifier), error))
        return ToJava(env, error.empty() ? "no catalog" : error);
    return ToJava(env, "");
}

// An installed extension's package: {"package": its name in the catalog, "path": the file the engine unpacked}, or
// {"error"}. What the engine needs to remove the extension's data (removeData) once it is forgotten.
SUMMIT_EXT_JNI(jstring, packageOf)(JNIEnv* env, jclass, jstring identifier)
{
    std::lock_guard lock(gCatalogLock);
    std::vector<summit::InstalledExtension> entries;
    std::string error;
    if (!gCatalog || !gCatalog->Load(entries, error))
        return ToJava(env, json { { "error", error.empty() ? "no catalog" : error } }.dump());
    auto wanted = ToString(env, identifier);
    for (auto& entry : entries) {
        if (entry.identifier == wanted)
            return ToJava(env, json { { "package", entry.package }, { "path", gCatalog->PackagePath(entry).string() } }.dump());
    }
    return ToJava(env, json { { "error", "Extension is not installed" } }.dump());
}

// Deletes a package no installed extension uses (ExtensionCatalog::RemovePackage); "" or the error.
SUMMIT_EXT_JNI(jstring, removePackage)(JNIEnv* env, jclass, jstring package)
{
    std::lock_guard lock(gCatalogLock);
    std::string error;
    if (!gCatalog || !gCatalog->RemovePackage(ToString(env, package), error))
        return ToJava(env, error.empty() ? "no catalog" : error);
    return ToJava(env, "");
}

// The identity the engine loads an extension under (core/ExtensionIdentity):
// Firefox's add-on ID, the verified Chrome ID, else the local one.
SUMMIT_EXT_JNI(jstring, identity)(JNIEnv* env, jclass, jstring manifestJson, jstring localIdentity, jstring verifiedCRX)
{
    json manifest = json::parse(ToString(env, manifestJson), nullptr, false);
    if (manifest.is_discarded())
        manifest = json::object();
    return ToJava(env, summit::ExtensionIdentity(manifest, ToString(env, localIdentity), ToString(env, verifiedCRX)));
}

// Why a prepared package must be refused, or "" (core/ExtensionIdentity,
// #443): the store's signature for this identity, a Mozilla signature that
// verifies and names this add-on, and outside developer mode one of the two
// stores' signatures. store: "chrome", "firefox" or "".
SUMMIT_EXT_JNI(jstring, packageProblem)(JNIEnv* env, jclass, jstring store, jstring identity, jstring verifiedCRX, jstring packagePath,
    jstring xpiSignature, jstring xpiSigner, jstring xpiError, jboolean storeSignatureRequired)
{
    summit::ExtensionPackageFacts facts;
    facts.store = ToString(env, store);
    facts.identity = ToString(env, identity);
    facts.verifiedCRX = ToString(env, verifiedCRX);
    std::string header;
    if (!facts.verifiedCRX.empty()) {
        std::ifstream crx(ToString(env, packagePath), std::ios::binary);
        header.assign(12 + 1024 * 1024, '\0');
        crx.read(header.data(), static_cast<std::streamsize>(header.size()));
        header.resize(static_cast<size_t>(crx.gcount()));
    }
    facts.crxHeader = header;
    facts.xpiSignature = ToString(env, xpiSignature);
    facts.xpiSigner = ToString(env, xpiSigner);
    facts.xpiError = ToString(env, xpiError);
    // Outside extension developer mode, a new installation must be the Chrome
    // Web Store's or Mozilla's.
    facts.storeSignatureRequired = storeSignatureRequired;
    return ToJava(env, summit::ExtensionPackageProblem(facts));
}

// ---------------------------------------------------------------- the stores
// The Chrome Web Store's and Firefox Add-ons' extension pages, with the card
// air/OS's Summit puts on them (core/StoreOffer, core/ExtensionStoreDownload).

namespace {

std::optional<summit::ExtensionStoreItem> StoreItem(JNIEnv* env, jstring url)
{
    return summit::ParseExtensionStoreURL(ToString(env, url));
}

std::atomic<bool> gStoreCancelled { false };

} // namespace

// {"store": "chrome"|"firefox", "identifier"} for an extension's store page, or "".
SUMMIT_EXT_JNI(jstring, storeItem)(JNIEnv* env, jclass, jstring url)
{
    auto item = StoreItem(env, url);
    if (!item)
        return ToJava(env, "");
    json result = { { "store", item->store == summit::ExtensionStoreItem::Store::Chrome ? "chrome" : "firefox" },
        { "identifier", item->identifier } };
    return ToJava(env, result.dump());
}

// The extension's name from the store page's title.
SUMMIT_EXT_JNI(jstring, storeItemName)(JNIEnv* env, jclass, jstring title)
{
    return ToJava(env, summit::StoreItemNameFromTitle(ToString(env, title)));
}

// Whether a Firefox Add-ons page's title says it shows an extension (core/StoreOffer.h).
SUMMIT_EXT_JNI(jboolean, storeTitleShowsExtension)(JNIEnv* env, jclass, jstring title)
{
    return summit::StoreTitleShowsExtension(ToString(env, title)) ? JNI_TRUE : JNI_FALSE;
}

// The script that shows the dialog or card ({"name", "installed", "disabled", "token", "item", "store"}) or, given "", removes it.
SUMMIT_EXT_JNI(jstring, storeOfferScript)(JNIEnv* env, jclass, jstring offerJson)
{
    json in = json::parse(ToString(env, offerJson), nullptr, false);
    if (!in.is_object())
        return ToJava(env, summit::StoreOfferScript(nullptr));
    summit::StoreOffer offer { in.value("name", ""), in.value("installed", false), in.value("disabled", false), in.value("token", ""),
        in.value("item", ""), in.value("store", "") };
    return ToJava(env, summit::StoreOfferScript(&offer));
}

// {"action", "token"} for one of the card's links, or "".
SUMMIT_EXT_JNI(jstring, parseStoreOfferLink)(JNIEnv* env, jclass, jstring url)
{
    auto choice = summit::ParseStoreOfferLink(ToString(env, url));
    return ToJava(env, choice ? json({ { "action", choice->action }, { "token", choice->token } }).dump() : std::string());
}

// A Firefox Add-ons page's add-on: {"identifier", "name", "extension"} or {"error"}. Blocks for the network.
SUMMIT_EXT_JNI(jstring, resolveFirefoxItem)(JNIEnv* env, jclass, jstring url)
{
    auto item = StoreItem(env, url);
    if (!item || item->store != summit::ExtensionStoreItem::Store::Firefox)
        return ToJava(env, json({ { "error", "not a Firefox Add-ons extension page" } }).dump());
    std::string identifier, name, error;
    bool extension = true;
    if (!summit::ResolveFirefoxStoreItem(*item, identifier, name, extension, error))
        return ToJava(env, json({ { "error", error } }).dump());
    return ToJava(env, json({ { "identifier", identifier }, { "name", name }, { "extension", extension } }).dump());
}

// Downloads the store page's extension and stages it, as stage() a file:
// {"staged", "package", "order", "expectedIdentity", "store"} or {"error"}.
// Blocks for the network; cancelStoreDownload() stops it.
SUMMIT_EXT_JNI(jstring, downloadStoreItem)(JNIEnv* env, jclass, jstring url, jstring temporaryDirectory)
{
    auto item = StoreItem(env, url);
    if (!item)
        return ToJava(env, json({ { "error", "not an extension's store page" } }).dump());
    summit::ExtensionCatalog* catalog = nullptr;
    {
        std::lock_guard lock(gCatalogLock);
        catalog = gCatalog.get();
    }
    if (!catalog)
        return ToJava(env, json({ { "error", "no catalog" } }).dump());
    gStoreCancelled = false;
    std::string expectedIdentity, error;
    std::filesystem::path temporary = ToString(env, temporaryDirectory);
    std::error_code ignored;
    std::filesystem::create_directories(temporary, ignored);
    auto staged = summit::DownloadStoreExtension(*item, temporary, *catalog, gStoreCancelled, expectedIdentity, error);
    if (!staged)
        return ToJava(env, json({ { "error", error.empty() ? "The extension could not be downloaded." : error } }).dump());
    std::lock_guard lock(gCatalogLock);
    std::vector<summit::InstalledExtension> entries;
    std::string ignoredError;
    gCatalog->Load(entries, ignoredError);
    gStaged = std::move(staged);
    json result = { { "staged", gStaged->Path().string() }, { "package", gStaged->Path().parent_path().filename().string() },
        { "order", summit::ExtensionCatalog::NextInstallationOrder(entries) }, { "expectedIdentity", expectedIdentity },
        { "store", item->store == summit::ExtensionStoreItem::Store::Chrome ? "Chrome Web Store" : "Firefox Add-ons" } };
    return ToJava(env, result.dump());
}

// ---------------------------------------------------------------- updates (#481)
// As air/OS's ExtensionUpdater, with core/ExtensionUpdateCheck: the store's
// newer version is downloaded and staged here until it is installed in place
// of the running one (replaceInstalled) or dropped (discardUpdate).

namespace {
std::map<std::string, std::unique_ptr<summit::StagedExtensionPackage>> gUpdates;
std::atomic<bool> gUpdatesCancelled { false };
}

// Where an extension's updates come from ("chrome", "firefox" or ""), from its
// package (core ExtensionUpdateSource).
SUMMIT_EXT_JNI(jstring, updateSource)(JNIEnv* env, jclass, jstring manifestJson, jstring identity, jstring verifiedCRX)
{
    json manifest = json::parse(ToString(env, manifestJson), nullptr, false);
    if (!manifest.is_object())
        return ToJava(env, "");
    return ToJava(env, summit::ExtensionUpdateSource(manifest, ToString(env, identity), ToString(env, verifiedCRX)));
}

// Looks for a newer version of an installed extension in its store and
// downloads it. Blocks for the network: call it off the main thread.
// {"newVersion", "error", "verdict", "unlisted", "path"} (path: the staged new version).
SUMMIT_EXT_JNI(jstring, checkUpdate)(JNIEnv* env, jclass, jstring identifierString, jstring temporaryDirectory)
{
    const std::string identifier = ToString(env, identifierString);
    summit::ExtensionUpdateCheck check;
    summit::ExtensionCatalog* catalog = nullptr;
    {
        std::lock_guard lock(gCatalogLock);
        auto entry = FindEntry(identifier);
        if (!entry || !gCatalog)
            return ToJava(env, json({ { "error", "the extension is not installed" } }).dump());
        check.identifier = entry->identifier;
        check.source = entry->source;
        check.version = entry->version;
        catalog = gCatalog.get();
    }
    gUpdatesCancelled = false;
    std::filesystem::path temporary = ToString(env, temporaryDirectory);
    std::error_code ignored;
    std::filesystem::create_directories(temporary, ignored);
    summit::CheckExtensionStoreUpdate(check, *catalog, temporary, gUpdatesCancelled);
    json result = { { "newVersion", check.newVersion }, { "error", check.error }, { "verdict", check.verdict },
        { "unlisted", check.unlisted } };
    if (check.package) {
        std::lock_guard lock(gCatalogLock);
        result["path"] = check.package->Path().string();
        result["package"] = check.package->Path().parent_path().filename().string();
        gUpdates[identifier] = std::move(check.package);
    }
    return ToJava(env, result.dump());
}

// Below zero when version a is older than b (core CompareExtensionVersions).
SUMMIT_EXT_JNI(jint, compareVersions)(JNIEnv* env, jclass, jstring a, jstring b)
{
    return summit::CompareExtensionVersions(ToString(env, a), ToString(env, b));
}

SUMMIT_EXT_JNI(void, discardUpdate)(JNIEnv* env, jclass, jstring identifier)
{
    std::lock_guard lock(gCatalogLock);
    gUpdates.erase(ToString(env, identifier));
}

// What a new version asks for beyond what was approved for the installed one
// (core ExtensionAccessBeyond): a JSON array, empty when it may install.
SUMMIT_EXT_JNI(jstring, accessBeyond)(JNIEnv* env, jclass, jstring identifier, jstring permissionsJson, jstring originsJson,
    jstring previousStartupURL, jstring nextStartupURL)
{
    std::lock_guard lock(gCatalogLock);
    auto entry = FindEntry(ToString(env, identifier));
    auto list = [&](jstring text) {
        json value = json::parse(ToString(env, text), nullptr, false);
        std::vector<std::string> items;
        if (value.is_array())
            for (auto& item : value)
                if (item.is_string())
                    items.push_back(item.get<std::string>());
        return items;
    };
    if (!entry)
        return ToJava(env, json(list(permissionsJson)).dump());
    return ToJava(env, json(summit::ExtensionAccessBeyond(*entry, list(permissionsJson), list(originsJson),
        ToString(env, previousStartupURL), ToString(env, nextStartupURL))).dump());
}

// Site access (#446), core's rules as air/OS and Linux use them. A JSON
// array of strings, as a list.
static std::vector<std::string> StringList(JNIEnv* env, jstring text)
{
    json value = json::parse(ToString(env, text), nullptr, false);
    std::vector<std::string> items;
    if (value.is_array()) {
        for (auto& item : value) {
            if (item.is_string())
                items.push_back(item.get<std::string>());
        }
    }
    return items;
}

// What an update is loaded with (core ExtensionGrantsForUpdate): its required
// permissions and origins, and setHostAccess's answer for the version it
// replaces ("" when there is none). {"permissions": [], "origins": []}.
SUMMIT_EXT_JNI(jstring, updateGrants)(JNIEnv* env, jclass, jstring identifier, jstring permissionsJson, jstring originsJson, jstring accessJson)
{
    std::lock_guard lock(gCatalogLock);
    summit::ExtensionUpdateGrants grants;
    if (auto entry = FindEntry(ToString(env, identifier)))
        grants = summit::ExtensionGrantsForUpdate(*entry, StringList(env, permissionsJson), StringList(env, originsJson),
            summit::ExtensionGrantedSites(ToString(env, accessJson)));
    return ToJava(env, json({ { "permissions", grants.permissions }, { "origins", grants.origins } }).dump());
}

// "click", "sites" or "all" (core ExtensionSiteAccessMode).
SUMMIT_EXT_JNI(jstring, siteAccessMode)(JNIEnv* env, jclass, jstring requestedJson, jstring grantedJson)
{
    return ToJava(env, summit::ExtensionSiteAccessMode(StringList(env, requestedJson), StringList(env, grantedJson)));
}

// What a permission lets an extension do, in words; its name when there are none.
SUMMIT_EXT_JNI(jstring, permissionText)(JNIEnv* env, jclass, jstring permission)
{
    const auto name = ToString(env, permission);
    const char* words = summit::ExtensionPermissionDescription(name.c_str());
    return ToJava(env, words ? std::string(words) : summit::ExtensionDisplayText(name));
}

// Text of an extension in Summit's own words: nothing in it turns their direction or breaks the line.
SUMMIT_EXT_JNI(jstring, displayText)(JNIEnv* env, jclass, jstring text)
{
    return ToJava(env, summit::ExtensionDisplayText(ToString(env, text)));
}

// The patterns to grant for a host the person typed (JSON array, empty when
// the extension does not ask for it; core ExtensionSiteGrantPatterns).
SUMMIT_EXT_JNI(jstring, siteGrantPatterns)(JNIEnv* env, jclass, jstring requestedJson, jstring host)
{
    return ToJava(env, json(summit::ExtensionSiteGrantPatterns(StringList(env, requestedJson), ToString(env, host))).dump());
}

// The new version runs: its staged package becomes the installed one (entry:
// name, version, fingerprint, source, permissions, origins), and the old
// package is removed. "" or the error.
SUMMIT_EXT_JNI(jstring, replaceInstalled)(JNIEnv* env, jclass, jstring identifierString, jstring entryJson)
{
    std::lock_guard lock(gCatalogLock);
    const std::string identifier = ToString(env, identifierString);
    auto staged = gUpdates.find(identifier);
    auto entry = FindEntry(identifier);
    json in = json::parse(ToString(env, entryJson), nullptr, false);
    if (staged == gUpdates.end() || !entry || !gCatalog || !in.is_object())
        return ToJava(env, "nothing to install");
    auto record = *entry;
    const auto oldPackage = record.package;
    record.name = in.value("name", record.name);
    record.version = in.value("version", record.version);
    record.fingerprint = in.value("fingerprint", record.fingerprint);
    record.source = in.value("source", record.source);
    record.updateURL = in.value("updateURL", std::string());
    record.permissions = in.value("permissions", std::vector<std::string> {});
    record.origins = in.value("origins", std::vector<std::string> {});
    record.updated = record.checked = std::time(nullptr);
    std::string error;
    const bool saved = gCatalog->Replace(*staged->second, record, error);
    gUpdates.erase(staged);
    if (!saved)
        return ToJava(env, error.empty() ? "the update could not be saved" : error);
    std::string ignored;
    gCatalog->RemovePackage(oldPackage, ignored);
    return ToJava(env, "");
}

// Changes an installation's record: "source", "checked" (seconds since the
// epoch), "autoUpdate". "" or the error.
SUMMIT_EXT_JNI(jstring, modifyInstalled)(JNIEnv* env, jclass, jstring identifier, jstring changesJson)
{
    std::lock_guard lock(gCatalogLock);
    json changes = json::parse(ToString(env, changesJson), nullptr, false);
    if (!gCatalog || !changes.is_object())
        return ToJava(env, "no catalog");
    std::string error;
    gCatalog->Modify(ToString(env, identifier), [&](summit::InstalledExtension& record) {
        if (auto value = changes.find("source"); value != changes.end() && value->is_string())
            record.source = value->get<std::string>();
        if (auto value = changes.find("checked"); value != changes.end() && value->is_number())
            record.checked = value->get<int64_t>();
        if (auto value = changes.find("autoUpdate"); value != changes.end() && value->is_boolean())
            record.autoUpdate = value->get<bool>();
    }, error);
    return ToJava(env, error);
}

SUMMIT_EXT_JNI(void, cancelStoreDownload)(JNIEnv*, jclass)
{
    gStoreCancelled = true;
}

// ---------------------------------------------------------------- browser commands

// tabs.setZoom: the page's zoom (0 or less: the default), apart from the text zoom wpeview gives the view's zoom
// level (zoom-text-only, from Android's font size). False with an engine that lacks
// webkit_summit_web_view_set_page_zoom (WebKitWebView.cpp).
SUMMIT_EXT_JNI(jboolean, setPageZoom)(JNIEnv*, jclass, jlong webView, jdouble zoom)
{
    using SetPageZoom = void (*)(void*, double);
    static auto setPageZoom = reinterpret_cast<SetPageZoom>(EngineSymbol("webkit_summit_web_view_set_page_zoom"));
    if (!setPageZoom || !webView)
        return false;
    setPageZoom(reinterpret_cast<void*>(webView), zoom > 0 ? zoom : 1);
    return true;
}

// proxy.settings (#329, #399): the controlling extension's value (Chrome's or Firefox's, core/NetworkSettings'
// ProxyFromExtension) applied to a network session (WebContext's handle); "" gives the session back its default (the
// system's). unknown: the real one comes later; the session gets a proxy that nobody answers at until then, as it does
// with a proxy script in the profile, which the engine does not run here. Returns "" or why the value cannot be
// followed (the session keeps its proxy then).
SUMMIT_EXT_JNI(jstring, applyProxy)(JNIEnv* env, jclass, jlong session, jstring valueJson, jboolean unknown, jboolean privateTab)
{
    using SettingsNew = void* (*)(const char*, const char* const*);
    using AddForScheme = void (*)(void*, const char*, const char*);
    using SettingsFree = void (*)(void*);
    using SetProxy = void (*)(void*, int, void*);
    static auto settingsNew = reinterpret_cast<SettingsNew>(EngineSymbol("webkit_network_proxy_settings_new"));
    static auto addForScheme = reinterpret_cast<AddForScheme>(EngineSymbol("webkit_network_proxy_settings_add_proxy_for_scheme"));
    static auto settingsFree = reinterpret_cast<SettingsFree>(EngineSymbol("webkit_network_proxy_settings_free"));
    static auto setProxy = reinterpret_cast<SetProxy>(EngineSymbol("webkit_network_session_set_proxy_settings"));
    if (!settingsNew || !addForScheme || !settingsFree || !setProxy || !session)
        return ToJava(env, "the engine cannot set proxies");
    // WebKitNetworkProxyMode.
    constexpr int modeDefault = 0, modeNoProxy = 1, modeCustom = 2;
    // Without an extension's: Settings › Proxy (#484), the system's unless the person chose one.
    const auto proxy = summit::android::SessionProxy(ToString(env, valueJson), privateTab);
    if (!proxy)
        return ToJava(env, "it names no proxy, or a script or a detection, which are not followed");
    if (unknown || proxy->mode == "pac") {
        const char* local[] = { "localhost", "127.0.0.1", "::1", nullptr };
        void* held = settingsNew(summit::network::kNoRoute, local);
        setProxy(reinterpret_cast<void*>(session), modeCustom, held);
        settingsFree(held);
        return ToJava(env, "");
    }
    if (proxy->mode == "none" || proxy->mode == "system" || !proxy->Manual()) {
        setProxy(reinterpret_cast<void*>(session), proxy->mode == "none" ? modeNoProxy : modeDefault, nullptr);
        return ToJava(env, "");
    }
    // GLib's ignore list (GSimpleProxyResolver): "*.example.com" for a domain and what is under it.
    std::vector<std::string> ignore;
    std::string item;
    auto flush = [&] {
        while (!item.empty() && item.back() == ' ')
            item.pop_back();
        if (!item.empty())
            ignore.push_back(item[0] == '.' ? "*" + item : item);
        item.clear();
    };
    for (char c : proxy->bypass + ",") {
        if (c == ',' || c == ';')
            flush();
        else if (c != ' ' || !item.empty())
            item += c;
    }
    std::vector<const char*> ignoreList;
    for (auto& host : ignore)
        ignoreList.push_back(host.c_str());
    ignoreList.push_back(nullptr);
    // A SOCKS proxy alone carries everything; with HTTP proxies, what they do not.
    std::string fallback = proxy->socks.empty() ? std::string() : (proxy->socksResolves ? "socks5://" : "socks4a://") + proxy->socks;
    void* settings = settingsNew(fallback.empty() ? nullptr : fallback.c_str(), ignoreList.data());
    const std::string scheme = proxy->tls ? "https://" : "http://";
    if (!proxy->http.empty())
        addForScheme(settings, "http", (scheme + proxy->http).c_str());
    if (!proxy->https.empty())
        addForScheme(settings, "https", (scheme + proxy->https).c_str());
    setProxy(reinterpret_cast<void*>(session), modeCustom, settings);
    settingsFree(settings);
    return ToJava(env, "");
}

// ---------------------------------------------------------------- chrome.management

// An installed extension's ExtensionInfo (core/ExtensionManagement, as air/OS answers), or "" when it is not installed.
SUMMIT_EXT_JNI(jstring, managementInfo)(JNIEnv* env, jclass, jstring identifier, jboolean running, jstring baseURL)
{
    std::lock_guard lock(gCatalogLock);
    auto entry = FindEntry(ToString(env, identifier));
    if (!entry)
        return ToJava(env, "");
    return ToJava(env, summit::ExtensionManagementInfo(*entry, gCatalog->PackagePath(*entry), running, ToString(env, baseURL)).dump());
}

// management.getPermissionWarningsById (identifier) or ByManifest (manifestJson): a JSON array of the warnings, or
// {"error"}.
SUMMIT_EXT_JNI(jstring, permissionWarnings)(JNIEnv* env, jclass, jstring identifier, jstring manifestJson)
{
    json manifest;
    auto id = ToString(env, identifier);
    if (!id.empty()) {
        std::lock_guard lock(gCatalogLock);
        auto entry = FindEntry(id);
        if (!entry)
            return ToJava(env, json { { "error", "Failed to find extension with id " + id + "." } }.dump());
        if (auto data = summit::ReadExtensionPackageFile(gCatalog->PackagePath(*entry), "manifest.json"))
            manifest = json::parse(*data, nullptr, false);
    } else
        manifest = json::parse(ToString(env, manifestJson), nullptr, false);
    if (!manifest.is_object())
        return ToJava(env, json { { "error", "Manifest is not valid JSON." } }.dump());
    return ToJava(env, json(summit::ExtensionPermissionWarnings(manifest)).dump());
}

// Records whether an installed extension is turned on (management.setEnabled); "" or the error.
SUMMIT_EXT_JNI(jstring, setEnabled)(JNIEnv* env, jclass, jstring identifier, jboolean enabled)
{
    std::lock_guard lock(gCatalogLock);
    std::string error;
    if (!gCatalog || !gCatalog->SetEnabled(ToString(env, identifier), enabled, error))
        return ToJava(env, error.empty() ? "no catalog" : error);
    return ToJava(env, "");
}

SUMMIT_EXT_JNI(jstring, setPrivateAccess)(JNIEnv* env, jclass, jstring identifier, jboolean allowed)
{
    std::lock_guard lock(gCatalogLock);
    std::string error;
    if (!gCatalog || !gCatalog->SetAllowPrivateBrowsing(ToString(env, identifier), allowed, error))
        return ToJava(env, error.empty() ? "no catalog" : error);
    return ToJava(env, "");
}

// runtime.setUninstallURL: the page opened once the extension is removed ("" for none); "" or the error.
SUMMIT_EXT_JNI(jstring, setUninstallURL)(JNIEnv* env, jclass, jstring identifier, jstring url)
{
    std::lock_guard lock(gCatalogLock);
    std::string error;
    auto address = ToString(env, url);
    if (!gCatalog || !gCatalog->Modify(ToString(env, identifier), [&](summit::InstalledExtension& entry) { entry.uninstallURL = address; }, error))
        return ToJava(env, error.empty() ? "no catalog" : error);
    return ToJava(env, "");
}

SUMMIT_EXT_JNI(jstring, themeFramePath)(JNIEnv* env, jclass, jstring arguments)
{
    auto parsed = nlohmann::json::parse(ToString(env, arguments), nullptr, false);
    return ToJava(env, summit::ExtensionThemeFramePath(parsed));
}

// A file of an installed extension's package (a notification's icon, "images/icon.png"), or null.
SUMMIT_EXT_JNI(jbyteArray, packageFile)(JNIEnv* env, jclass, jstring identifier, jstring name)
{
    std::optional<std::string> data;
    {
        std::lock_guard lock(gCatalogLock);
        auto entry = FindEntry(ToString(env, identifier));
        if (!entry)
            return nullptr;
        data = summit::ReadExtensionPackageFile(gCatalog->PackagePath(*entry), ToString(env, name), 2 * 1024 * 1024);
    }
    if (!data)
        return nullptr;
    jbyteArray bytes = env->NewByteArray(static_cast<jsize>(data->size()));
    env->SetByteArrayRegion(bytes, 0, static_cast<jsize>(data->size()), reinterpret_cast<const jbyte*>(data->data()));
    return bytes;
}
