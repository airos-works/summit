// The Android app's bridge to Summit's shared core (src/core), the same code
// air/OS's Summit is built from: the profile (session, bookmarks, history,
// reading list, settings, saved in the same profile.json format), address
// resolution, search engines, type-ahead and user agents. Kotlin calls the
// static natives of works.airos.summit.core.SummitCore; structured results are
// JSON strings.
#include "AppNetwork.h"
#include "SinceLastVisitJni.h"
#include "SyncJni.h"
#include "ContainerHistoryJni.h"
#include "core/OwnConnections.h"
#include "core/PageLinks.h"
#include "core/Address.h"
#include "core/HttpsOnly.h"
#include "core/Bangs.h"
#include "core/BrowserProfiles.h"
#include "core/CertificateRevocations.h"
#include "core/TabOrganizer.h"
#include "core/TabSelection.h"
#include "core/LinkPreview.h"
#include "core/ContentBlocker.h"
#include "core/DownloadText.h"
#include "core/EnergySaver.h"
#include "core/ExtensionBrowserData.h"
#include "core/Favicon.h"
#include "core/ExtensionStoreDownload.h"
#include "core/Fingerprinting.h"
#include "core/HistoryVisits.h"
#include "core/LoadError.h"
#include "core/MediaControls.h"
#include "core/NetworkSettings.h"
#include "core/PageLanguage.h"
#include "core/TranslationModels.h"
#include "core/AddressField.h"
#include "core/Commands.h"
#include "core/MemorySaver.h"
#include "core/SidebarImport.h"
#include "core/ReaderLook.h"
#include "core/SpaceLock.h"
#include "core/ReaderScripts.h"
#include "core/LinkPrivacy.h"
#include "core/ExtensionPrivacy.h"
#include "core/ProfileWriter.h"
#include "core/PageAddress.h"
#include "core/Protocol.h"
#include "core/ReadingList.h"
#include "core/ReleaseSignature.h"
#include "core/ScriptTask.h"
#include "core/Suggest.h"
#include "core/UpdateCheck.h"
#include "core/UserAgent.h"
#include "core/Zoom.h"

#include <android/asset_manager_jni.h>
#include <android/log.h>
#include <dlfcn.h>
#include <glib.h>
#include <jni.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <set>
#include <string>

using nlohmann::json;

// Also SummitExtensionsJni.cpp's: the proxy Settings chose (#484).
std::mutex gLock;
summit::Profile gProfile;
summit::ProfileWriter gProfileWriter;
std::unique_ptr<summit::ContainerHistories> gOwnHistories;

const summit::Profile& HistoryFor(uint32_t container)
{
    if (auto* own = gOwnHistories->Find(container)) return *own;
    return gProfile;
}

bool ChangeHistory(uint32_t container, const std::function<bool(summit::Profile&)>& change)
{
    return gOwnHistories->Has(container) ? gOwnHistories->Change(container, change) : change(gProfile);
}

namespace {
std::filesystem::path gProfilePath;
bool gOpen = false;
bool gWritable = true;
summit::importing::StoredSidebar gImported;
std::optional<summit::importing::Sidebar> gPreview;
jlong gPreviewId = 0;
std::string ContainerName(uint32_t number)
{
    constexpr const char* names[] = {"", "Personal", "Work", "Banking", "Shopping"};
    return number < std::size(names) ? names[number] : "";
}

uint32_t ContainerNumber(const std::string& name)
{
    for (unsigned i = 1; i <= 4; ++i)
        if (ContainerName(i) == name) return i;
    return 0;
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
    // NewStringUTF wants modified UTF-8; json::dump(-1, ' ', true) keeps
    // non-ASCII text escaped, and other strings here come from the profile
    // (valid UTF-8). Characters outside the BMP would need surrogate pairs,
    // so go through a Java byte array to be safe.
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

json PageJson(const summit::PageRecord& page)
{
    return {{"url", page.url}, {"title", page.title}, {"visited", page.visited}};
}

int64_t Now()
{
    return static_cast<int64_t>(std::time(nullptr));
}

} // namespace

#define SUMMIT_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_core_SummitCore_##name

SUMMIT_JNI(jstring, mediaControls)(JNIEnv* env, jclass)
{
    return ToJava(env, summit::kMediaControls);
}

// A function of a command, a value and whether the picture is wanted again (#828).
SUMMIT_JNI(jstring, systemMediaControls)(JNIEnv* env, jclass)
{
    return ToJava(env, std::string("((command,value,fresh)=>") + summit::kSystemMediaControls + "(" + summit::kMediaControls + ",command,value,fresh))");
}

// Profile names come as ordinary UTF-8 so a non-BMP character survives
// the shared 40-byte name limit and the trip through profiles.json.
SUMMIT_JNI(jstring, browserProfiles)(JNIEnv* env, jclass, jstring directory, jbyteArray add)
{
    using summit::BrowserProfiles;
    const auto base = std::filesystem::path(ToString(env, directory));
    const auto length = env->GetArrayLength(add);
    std::string error;
    if (length) {
        std::string text(length, '\0');
        env->GetByteArrayRegion(add, 0, length, reinterpret_cast<jbyte*>(text.data()));
        const auto name = BrowserProfiles::CleanName(text);
        BrowserProfiles::Update(base, [&](auto& profiles) {
            if (name.empty()) {
                error = "Enter a profile name.";
                return false;
            }
            for (const auto& entry : profiles.entries) {
                if (entry.name == name) {
                    error = "A profile already has this name.";
                    return false;
                }
            }
            profiles.Add(name, profiles.UnusedColor());
            return true;
        }, error);
    }
    json entries = json::object();
    const auto list = BrowserProfiles::Load(base);
    for (const auto& profile : list.entries)
        entries[profile.id] = profile.name;
    return ToJava(env, json({{"profiles", entries}, {"deleting", list.deleting}, {"error", error}}).dump());
}

// A profile's deletion (#826): noted first, and "" or what went wrong.
SUMMIT_JNI(jstring, beginDeletingProfile)(JNIEnv* env, jclass, jstring directory, jstring id)
{
    using summit::BrowserProfiles;
    std::string error;
    bool begun = false;
    BrowserProfiles::Update(ToString(env, directory), [&](auto& profiles) { return begun = profiles.BeginDeleting(ToString(env, id)); }, error);
    return ToJava(env, begun || !error.empty() ? error : "This profile cannot be deleted.");
}

// The folders of a profile being deleted. The note goes once nothing of it is left.
SUMMIT_JNI(jboolean, eraseProfile)(JNIEnv* env, jclass, jstring directory, jstring id, jobjectArray folders, jboolean keysGone)
{
    using summit::BrowserProfiles;
    bool gone = keysGone;
    for (jsize i = 0; i < env->GetArrayLength(folders); ++i) {
        const auto name = static_cast<jstring>(env->GetObjectArrayElement(folders, i));
        const std::filesystem::path folder = ToString(env, name);
        env->DeleteLocalRef(name);
        std::error_code failure;
        std::filesystem::remove_all(folder, failure);
        gone = gone && !failure && !std::filesystem::exists(std::filesystem::symlink_status(folder, failure));
    }
    std::string error;
    if (gone)
        BrowserProfiles::Update(ToString(env, directory), [&](auto& profiles) { return profiles.FinishDeleting(ToString(env, id)); }, error);
    return gone && error.empty();
}

// Saving fails, or works again (#837): SummitCore.savingTrouble, from the writer's thread.
// Closed tabs whose site never answered (their ids): they come back while Summit runs, and are in no file.
static std::set<uint64_t> gUnanswered;

static void LeaveOutUnanswered(summit::Profile& snapshot)
{
    if (gUnanswered.empty()) return;
    std::erase_if(snapshot.closedSessions, [](summit::ClosedSession& session) {
        if (!session.window) return gUnanswered.contains(session.id);
        std::erase_if(session.tabs, [](const summit::PageRecord& tab) { return gUnanswered.contains(tab.closedWindowTabID); });
        return session.tabs.empty();
    });
}

static void TellSavingTrouble(JNIEnv* env)
{
    static JavaVM* vm = nullptr;
    static jclass core = nullptr;
    static jmethodID told = nullptr;
    if (!vm) {
        jclass found = env->FindClass("works/airos/summit/core/SummitCore");
        told = found ? env->GetStaticMethodID(found, "savingTrouble", "(Ljava/lang/String;)V") : nullptr;
        if (!told) {
            env->ExceptionClear();
            return;
        }
        core = static_cast<jclass>(env->NewGlobalRef(found));
        env->GetJavaVM(&vm);
    }
    auto notify = [](const std::string& reason) {
        JNIEnv* env = nullptr;
        const bool attach = vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_EDETACHED;
        if (attach && vm->AttachCurrentThread(&env, nullptr) != JNI_OK)
            return;
        if (jstring text = ToJava(env, reason)) {
            env->CallStaticVoidMethod(core, told, text);
            env->DeleteLocalRef(text);
        }
        if (env->ExceptionCheck())
            env->ExceptionClear();
        if (attach)
            vm->DetachCurrentThread();
    };
    gProfileWriter.OnTrouble(notify);
    gProfileWriter.BeforeWriting(LeaveOutUnanswered);
    gOwnHistories->OnTrouble(notify);
}

// The encodings of bookmark keywords (#760): SummitCore.inCharset. Only the app's own calls ask, on threads Java knows.
static void ConvertCharsetsWithJava(JNIEnv* env)
{
    static JavaVM* vm = nullptr;
    static jclass core = nullptr;
    static jmethodID convert = nullptr;
    if (vm)
        return;
    jclass found = env->FindClass("works/airos/summit/core/SummitCore");
    convert = found ? env->GetStaticMethodID(found, "inCharset", "([B[B)[B") : nullptr;
    if (!convert) {
        env->ExceptionClear();
        return;
    }
    core = static_cast<jclass>(env->NewGlobalRef(found));
    env->GetJavaVM(&vm);
    summit::gCharsetConverter = [](const std::string& text, const std::string& charset) -> std::optional<std::string> {
        JNIEnv* env = nullptr;
        if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK)
            return std::nullopt;
        const auto bytes = [env](const std::string& value) {
            jbyteArray array = env->NewByteArray(static_cast<jsize>(value.size()));
            if (array)
                env->SetByteArrayRegion(array, 0, static_cast<jsize>(value.size()), reinterpret_cast<const jbyte*>(value.data()));
            return array;
        };
        std::optional<std::string> result;
        jbyteArray input = bytes(text), name = input ? bytes(charset) : nullptr;
        jbyteArray output = name ? static_cast<jbyteArray>(env->CallStaticObjectMethod(core, convert, input, name)) : nullptr;
        if (env->ExceptionCheck())
            env->ExceptionClear();
        else if (output) {
            result.emplace(static_cast<size_t>(env->GetArrayLength(output)), '\0');
            env->GetByteArrayRegion(output, 0, static_cast<jsize>(result->size()), reinterpret_cast<jbyte*>(result->data()));
        }
        for (jobject local : { input, name, output })
            if (local)
                env->DeleteLocalRef(local);
        return result;
    };
}

// Opens (or restores from its backups) <dir>/profile.json. Returns JSON
// {"error": "...", "restoredFrom": "...", "writable": bool}.
SUMMIT_JNI(jstring, open)(JNIEnv* env, jclass, jstring directory, jstring helper, jstring containers)
{
    std::lock_guard lock(gLock);
    std::filesystem::path dir = ToString(env, directory);
    std::error_code ignored;
    std::filesystem::create_directories(dir, ignored);
    gProfileWriter.Flush();
    ConvertCharsetsWithJava(env);
    gProfilePath = dir / "profile.json";
    summit::ProfileLoad load = summit::Profile::LoadOrRestore(gProfilePath);
    gProfile = std::move(load.profile);
    gWritable = load.writable;
    gOwnHistories = std::make_unique<summit::ContainerHistories>(ToString(env, containers),
        std::vector<uint32_t> { 1, 2, 3, 4 }, gWritable);
    TellSavingTrouble(env);
    gPreview.reset();
    gImported = {};
    summit::LoadPins(gProfile, ContainerName);
    summit::android::OpenAppNetwork();
    summit::android::OpenSync(env, gProfilePath, ToString(env, helper), gWritable && load.error.empty());
    gOpen = true;
    gProfile.ApplySearchSettings();
    // Summit's own connections (#625): the user's switches, before any of them can be made.
    summit::SetOwnConnectionChoices(gProfile.services);
    summit::android::OpenSinceLastVisit(dir, gProfile.sinceLastVisit.enabled, gProfile.sinceLastVisit.keepDays);
    json result = {{"error", load.error}, {"restoredFrom", load.restoredFrom.string()}, {"writable", load.writable}};
    return ToJava(env, result.dump());
}

// Only lifecycle and deletion barriers wait for durable storage.
// PrivacyJni.cpp (#819).
void KeepQuitNote();

SUMMIT_JNI(jstring, save)(JNIEnv* env, jclass, jboolean wait)
{
    std::lock_guard lock(gLock);
    if (!gOpen)
        return ToJava(env, "profile not open");
    if (!gWritable)
        return ToJava(env, "profile is read-only");
    gProfileWriter.Schedule(gProfile, gProfilePath);
    KeepQuitNote();
    if (!wait) return ToJava(env, "");
    auto error = gProfileWriter.Flush();
    auto ownError = gOwnHistories->Flush();
    return ToJava(env, error.empty() ? ownError : error);
}

SUMMIT_JNI(jboolean, hasOwnHistory)(JNIEnv*, jclass, jint container)
{
    std::lock_guard lock(gLock);
    return gOwnHistories->Has(container);
}

SUMMIT_JNI(jstring, setOwnHistory)(JNIEnv* env, jclass, jint container, jboolean on, jboolean merge)
{
    std::lock_guard lock(gLock);
    if (!gWritable || ContainerName(container).empty()) return ToJava(env, "Cannot change this container.");
    if (on) return ToJava(env, gOwnHistories->TurnOn(container));
    if (merge && gOwnHistories->Has(container)) {
        // Keep the original until the shared profile is safely on disk.
        auto merged = gProfile;
        gOwnHistories->Merge(container, merged, nullptr);
        gProfileWriter.Schedule(merged, gProfilePath);
        if (auto error = gProfileWriter.Flush(); !error.empty()) {
            gProfileWriter.Schedule(gProfile, gProfilePath);
            return ToJava(env, error);
        }
        gProfile.history = std::move(merged.history);
        gProfile.typedRedirects = std::move(merged.typedRedirects);
    }
    return ToJava(env, gOwnHistories->TurnOff(container));
}

// A tab's back/forward list (#627, PageRecord::sessionState): its "state", WPE's serialized session state as base64.
// Empty for none and for one larger than a tab may keep.
static std::string SessionState(const json& tab)
{
    auto state = summit::linkprivacy::Base64Decode(tab.value("state", ""));
    return state && state->size() <= summit::kMaxTabSessionState ? std::move(*state) : std::string();
}

// Closed tabs: [{"url", "title", "name", "icon", "state": the back/forward list as base64 (#627), and the place it had
// (#818): "pinned" with "pinTarget", "group": {"title", "color"}, "container"}].
static std::vector<summit::PageRecord> ClosedTabs(const std::string& text)
{
    std::vector<summit::PageRecord> pages;
    const auto tabs = json::parse(text, nullptr, false);
    if (!tabs.is_array())
        return pages;
    for (const auto& tab : tabs) {
        if (!tab.is_object())
            continue;
        summit::PageRecord page;
        page.url = tab.value("url", "");
        page.title = tab.value("title", "");
        page.tabName = summit::CleanTabName(tab.value("name", ""));
        page.tabIcon = summit::CleanTabIcon(tab.value("icon", ""));
        page.sessionState = SessionState(tab);
        summit::ClosedPlace place;
        place.pinned = tab.value("pinned", false);
        place.pinTarget = tab.value("pinTarget", "");
        place.space = tab.value("space", "");
        place.pinTitle = tab.value("pinTitle", "");
        if (const auto group = tab.find("group"); group != tab.end() && group->is_object())
            place.groups.push_back({ group->value("title", ""), group->value("color", "") });
        place.container = tab.value("container", 0u);
        page.closedPlace = std::make_shared<const summit::ClosedPlace>(std::move(place));
        pages.push_back(std::move(page));
    }
    return pages;
}

static void RecordClosed(const std::string& text, bool window, size_t index)
{
    std::lock_guard lock(gLock);
    const auto before = gProfile.lastClosedSessionID;
    gProfile.RecordClosedSession(ClosedTabs(text), window, index);
    if (gProfile.lastClosedSessionID == before || gProfile.closedSessions.empty()) return;
    std::set<std::string> unanswered;
    if (const auto tabs = json::parse(text, nullptr, false); tabs.is_array())
        for (const auto& tab : tabs)
            if (tab.is_object() && tab.value("unanswered", false)) unanswered.insert(tab.value("url", ""));
    const auto& session = gProfile.closedSessions.back();
    for (const auto& tab : session.tabs)
        if (unanswered.contains(tab.url)) gUnanswered.insert(window ? tab.closedWindowTabID : session.id);
}

SUMMIT_JNI(void, recordClosedTab)(JNIEnv* env, jclass, jstring tab, jint index)
{
    RecordClosed(ToString(env, tab), false, static_cast<size_t>(std::max(0, index)));
}

// Tabs closed together (Close All, Close Others) are one closed session, as a closed window on the desktop, so they
// come back together and do not push the other 24 out.
SUMMIT_JNI(void, recordClosedWindow)(JNIEnv* env, jclass, jstring tabs)
{
    RecordClosed(ToString(env, tabs), true, 0);
}

// For extensions, which do not see the tabs of containers.
SUMMIT_JNI(jstring, recentlyClosed)(JNIEnv* env, jclass, jint limit)
{
    std::lock_guard lock(gLock);
    json result = json::array();
    const auto count = static_cast<size_t>(std::clamp(limit, 0, 25));
    const auto contained = [](const summit::PageRecord& tab) { return tab.closedPlace && tab.closedPlace->container; };
    for (auto it = gProfile.closedSessions.rbegin(); it != gProfile.closedSessions.rend() && result.size() < count; ++it)
        if (std::none_of(it->tabs.begin(), it->tabs.end(), contained))
            result.push_back(summit::ClosedSessionJSON(*it));
    return ToJava(env, result.dump());
}

// Recently Closed (#818), the latest first: [{"id", "time", "tabs": [{"id", "url", "title", "name", "container"}]}]. The
// id of a tab brings back only that one.
SUMMIT_JNI(jstring, closedSessions)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    json result = json::array();
    for (auto it = gProfile.closedSessions.rbegin(); it != gProfile.closedSessions.rend(); ++it) {
        json tabs = json::array();
        for (const auto& tab : it->tabs) {
            if (!summit::spacelock::MayShow(gProfile, tab)) continue;
            tabs.push_back({{"id", std::to_string(it->window ? tab.closedWindowTabID : it->id)}, {"url", tab.url}, {"title", tab.title},
                {"name", tab.tabName}, {"container", tab.closedPlace ? tab.closedPlace->container : 0}});
        }
        if (tabs.empty()) continue;
        result.push_back({{"id", std::to_string(it->id)}, {"time", it->time}, {"tabs", std::move(tabs)}});
    }
    return ToJava(env, result.dump());
}

// The session, its tabs with their back/forward lists as "state" (base64): for Summit itself, never for an extension.
SUMMIT_JNI(jstring, takeClosedSession)(JNIEnv* env, jclass, jstring id)
{
    std::lock_guard lock(gLock);
    // Not what belongs to a locked space (#1377): the last one that may show, or a tab or an entry that may.
    auto wanted = ToString(env, id);
    bool may = false;
    for (auto it = gProfile.closedSessions.rbegin(); it != gProfile.closedSessions.rend() && !may; ++it) {
        const auto entry = std::to_string(it->id);
        if (wanted.empty() || wanted == entry) {
            may = summit::spacelock::MayShow(gProfile, *it);
            if (may) wanted = entry;
            else if (!wanted.empty()) break;
        } else if (it->window)
            for (const auto& tab : it->tabs)
                if (wanted == std::to_string(tab.closedWindowTabID)) may = summit::spacelock::MayShow(gProfile, tab);
    }
    if (!may) return ToJava(env, "");
    auto session = gProfile.TakeClosedSession(wanted);
    if (!session)
        return ToJava(env, "");
    auto result = summit::ClosedSessionJSON(*session);
    // Each tab's own name and icon (#712) and the place it had (#818), beside what extensions may see.
    auto& names = result["names"] = json::array();
    for (const auto& tab : session->tabs) {
        auto& item = names.emplace_back(json {{"name", tab.tabName}, {"icon", tab.tabIcon}});
        item["unanswered"] = gUnanswered.erase(session->window ? tab.closedWindowTabID : session->id) > 0;
        if (!tab.closedPlace)
            continue;
        const auto& place = *tab.closedPlace;
        item["pinned"] = place.pinned;
        item["pinTarget"] = place.pinTarget;
        item["space"] = place.space;
        item["pinTitle"] = place.pinTitle;
        item["container"] = place.container;
        // A desktop's groups can be within each other; here a tab is in its own.
        if (!place.groups.empty())
            item["group"] = {{"title", place.groups.back().title}, {"color", place.groups.back().color}};
    }
    for (size_t i = 0; i < session->tabs.size(); ++i)
        if (const auto& state = session->tabs[i].sessionState; !state.empty())
            (session->window ? result["window"]["tabs"][i] : result["tab"])["state"] = summit::Base64(state);
    return ToJava(env, result.dump());
}

SUMMIT_JNI(jlongArray, updateTabHighlight)(JNIEnv* env, jclass, jlongArray highlighted, jlong active, jlong target,
    jboolean highlight, jboolean activateHighlight, jboolean keepLast)
{
    std::vector<jlong> members(env->GetArrayLength(highlighted));
    if (!members.empty())
        env->GetLongArrayRegion(highlighted, 0, members.size(), members.data());
    members = summit::UpdateTabHighlight(std::move(members), active, target, highlight, activateHighlight, keepLast);
    jlongArray result = env->NewLongArray(members.size());
    if (result && !members.empty())
        env->SetLongArrayRegion(result, 0, members.size(), members.data());
    return result;
}

// Copy as Markdown and Copy Link with Highlight (#644, core PageLinks.h).
SUMMIT_JNI(jstring, markdownLink)(JNIEnv* env, jclass, jstring title, jstring url, jstring originalURL)
{
    return ToJava(env, summit::MarkdownLink(ToString(env, title), ToString(env, url), ToString(env, originalURL)));
}

SUMMIT_JNI(jstring, linkWithTextDirective)(JNIEnv* env, jclass, jstring url, jstring directive)
{
    const auto link = summit::WithTextDirective(ToString(env, url), ToString(env, directive));
    return link ? ToJava(env, *link) : nullptr;
}

// Reader view (#639, core ReaderScripts.h): whether a page is an article, and the article's own document.
SUMMIT_JNI(jstring, readerProbe)(JNIEnv* env, jclass, jstring library)
{
    return ToJava(env, summit::MakeReaderProbeScript(ToString(env, library)));
}

SUMMIT_JNI(jstring, readerExtraction)(JNIEnv* env, jclass, jstring readability, jstring purify, jstring extract)
{
    return ToJava(env, summit::MakeReaderExtractScript(ToString(env, readability), ToString(env, purify), ToString(env, extract)));
}

// !bangs (#624): Kagi's list from the APK's assets (bangs/bangs.tsv), read
// the first time a bang is typed.
SUMMIT_JNI(void, useAssets)(JNIEnv* env, jclass, jobject assets)
{
    static jobject global = env->NewGlobalRef(assets);
    AAssetManager* manager = AAssetManager_fromJava(env, global);
    summit::bangs::SetListLoader([manager] {
        std::string text;
        if (AAsset* asset = manager ? AAssetManager_open(manager, "bangs/bangs.tsv", AASSET_MODE_BUFFER) : nullptr) {
            const off64_t length = AAsset_getLength64(asset);
            if (const void* data = AAsset_getBuffer(asset); data && length > 0)
                text.assign(static_cast<const char*>(data), static_cast<size_t>(length));
            AAsset_close(asset);
        }
        return text;
    });
}

namespace {
// What was typed in the address field (not a bookmark keyword). A "!word" that is a bookmark's keyword is no bang
// (#624), and private tabs search with their own engine. Under gLock.
summit::Address ResolveTyped(const std::string& text, bool privateMode)
{
    auto address = summit::ResolveAddress(text, [](std::string_view word) {
        return gProfile.bookmarks.ResolveKeyword(word).has_value();
    });
    if (address.search && privateMode)
        address.url = summit::SearchURL(address.terms.empty() ? summit::Trim(text) : address.terms, true);
    return address;
}
}

// A name typed without a scheme goes the way of an http link (#1016): https
// first, http when https fails there. "http" is that address, or "" for one that
// is loaded as it is; "secure" is set when the history knows the host with https.
static void AddHttpAddress(json& result, const summit::Address& address, uint32_t container = 0)
{
    const std::string http = summit::AddressToLoad(address, true);
    if (http == address.url)
        return;
    result["http"] = http;
    std::string known = address.url;
    if (g_autofree gchar* ascii = g_hostname_to_ascii(summit::AddressHost(http).c_str()))
        known = std::string("https://") + ascii;
    result["secure"] = HistoryFor(container).OpenedOverHttps(known);
}

// What "Try Again" loads after failed did not open, when asked was asked for.
SUMMIT_JNI(jstring, addressToTryAgain)(JNIEnv* env, jclass, jstring asked, jstring failed)
{
    return ToJava(env, summit::AddressToTryAgain(ToString(env, asked), ToString(env, failed)));
}

// Why a host is not tried over http by itself, or (demands) not at all.
SUMMIT_JNI(jstring, secureHostText)(JNIEnv* env, jclass, jstring url, jboolean demands)
{
    const std::string host = summit::AddressHost(ToString(env, url));
    return ToJava(env, demands ? summit::DemandsSecureText(host) : summit::KnownSecureText(host));
}

// {"url": ..., "search": bool, "terms": ..., "error": ..., and AddHttpAddress's} for what was typed in the address field.
SUMMIT_JNI(jstring, resolveAddress)(JNIEnv* env, jclass, jstring input, jboolean privateMode, jint container)
{
    std::lock_guard lock(gLock);
    std::string text = ToString(env, input);
    if (auto keyword = gProfile.bookmarks.ResolveKeyword(text)) {
        json result = {{"url", keyword->url}, {"search", false}, {"terms", ""}, {"error", ""}};
        return ToJava(env, result.dump());
    }
    summit::Address address = ResolveTyped(text, privateMode);
    json result = {{"url", address.url}, {"search", address.search}, {"terms", address.terms}, {"error", address.error}};
    AddHttpAddress(result, address, container);
    return ToJava(env, result.dump());
}

SUMMIT_JNI(jboolean, isExtensionPageURL)(JNIEnv* env, jclass, jstring url)
{
    return summit::IsExtensionPageURL(ToString(env, url));
}

// An address from another app (#478): http(s) or a search, never a local
// file, an extension's page or a summit: page; bookmark keywords do not apply.
SUMMIT_JNI(jstring, resolveExternalAddress)(JNIEnv* env, jclass, jstring input)
{
    std::lock_guard lock(gLock);
    summit::Address address = summit::ResolveExternalAddress(ToString(env, input));
    json result = {{"url", address.url}, {"search", address.search}, {"error", address.error}};
    AddHttpAddress(result, address);
    return ToJava(env, result.dump());
}

SUMMIT_JNI(jstring, webActionURL)(JNIEnv* env, jclass, jstring text)
{
    return ToJava(env, summit::WebActionURL(ToString(env, text)));
}

SUMMIT_JNI(jstring, previewTarget)(JNIEnv* env, jclass, jstring link, jlong from, jlong selected, jlong current, jboolean canShare)
{
    return ToJava(env, summit::LinkPreview { selected, current }.Target(ToString(env, link), from, selected, canShare));
}

SUMMIT_JNI(jlong, finishPreview)(JNIEnv*, jclass, jlong source, jlong current, jlong requested, jboolean keep)
{
    return summit::LinkPreview { source, current }.Finish(requested, keep);
}

SUMMIT_JNI(jstring, searchOnce)(JNIEnv* env, jclass, jstring id, jstring text, jboolean privateMode)
{
    std::lock_guard lock(gLock);
    const auto query = ToString(env, text);
    if (gProfile.bookmarks.ResolveKeyword(query)) return ToJava(env, "");
    return ToJava(env, summit::SearchOnce(ToString(env, id), query, privateMode));
}

SUMMIT_JNI(jlong, stepRecentTab)(JNIEnv* env, jclass, jlongArray order, jlongArray eligible, jlong current, jboolean reverse)
{
    auto ids = [env](jlongArray array) {
        std::vector<jlong> result(env->GetArrayLength(array));
        if (!result.empty()) env->GetLongArrayRegion(array, 0, result.size(), result.data());
        return result;
    };
    return summit::StepRecentTab(ids(order), ids(eligible), current, reverse);
}

// How Reader shows an article (#1366, core ReaderLook.h): the look with its choices; "larger" and "smaller" are the steps
// of the size from there.
SUMMIT_JNI(jstring, readerLook)(JNIEnv* env, jclass)
{
    const auto list = [](const auto& choices) {
        json result = json::array();
        for (const auto& choice : choices) result.push_back({ { "id", choice.id }, { "label", choice.label } });
        return result;
    };
    std::lock_guard lock(gLock);
    auto look = summit::ReaderLookJson(gProfile.readerLook);
    look["themes"] = list(summit::kReaderThemes);
    look["fonts"] = list(summit::kReaderFonts);
    look["widths"] = list(summit::kReaderWidths);
    look["larger"] = summit::ReaderSizeStep(gProfile.readerLook.size, true);
    look["smaller"] = summit::ReaderSizeStep(gProfile.readerLook.size, false);
    return ToJava(env, look.dump());
}

// The script that changes the articles that are open.
SUMMIT_JNI(jstring, setReaderLook)(JNIEnv* env, jclass, jstring look)
{
    std::lock_guard lock(gLock);
    gProfile.readerLook = summit::ReaderLookFromJson(json::parse(ToString(env, look), nullptr, false));
    return ToJava(env, summit::ReaderLookScript(gProfile.readerLook));
}

SUMMIT_JNI(jstring, withReaderLook)(JNIEnv* env, jclass, jstring html)
{
    std::lock_guard lock(gLock);
    return ToJava(env, summit::WithReaderLook(ToString(env, html), gProfile.readerLook));
}

// Keep the address, pages and commands in one snapshot. Android shows
// alternative engines in a single strip and bang completions as buttons.
SUMMIT_JNI(jstring, matchAddress)(JNIEnv* env, jclass, jstring typed, jint limit, jboolean complete,
    jstring tabList, jboolean privateMode, jboolean tor, jstring supported, jboolean page, jboolean site, jint container)
{
    using What = summit::AddressRow::What;
    using Kind = summit::Suggestion::Kind;
    std::lock_guard lock(gLock);
    summit::AddressListParts parts;
    const auto text = ToString(env, typed);
    parts.typed = text;
    parts.provider = summit::SuggestionSearchEngine(tor, privateMode);
    const std::vector<summit::PageRecord> empty;
    const auto& records = HistoryFor(container);
    auto& matches = parts.matches;
    matches = summit::MatchAddress(privateMode || tor ? empty : records.history, gProfile.bookmarks.Pages(), text, Now(),
        static_cast<size_t>(limit), complete, gProfile.neverSuggest);
    std::string resultBangTerms;
    json engines = json::array(), bangs = json::array(), pages = json::array();
    if (auto keyword = gProfile.bookmarks.ResolveKeyword(text); keyword && !site) {
        parts.keyword = summit::Suggestion { keyword->url, keyword->title, Kind::Bookmark };
        matches.fill = {};
    } else if (!site) {
        parts.address = ResolveTyped(text, privateMode && !tor);
        if (!parts.address.bang.empty() && parts.address.search) resultBangTerms = parts.address.terms;
        for (const auto& match : summit::bangs::Suggest(text, 8))
            if (match.fill != text)
                bangs.push_back({{"trigger", match.trigger}, {"name", match.name}, {"host", match.host}, {"fill", match.fill}});
        const auto ids = json::parse(ToString(env, supported), nullptr, false);
        if (parts.address.bang.empty() && ids.is_object()) {
            static const summit::commands::Picks none;
            parts.commands = summit::commands::Suggest(text, { bool(page), bool(privateMode), bool(tor) },
                privateMode || tor ? none : gProfile.commandPicks, std::time(nullptr), 3,
                [&](std::string_view id) { return ids.contains(std::string(id)); });
            for (auto& command : parts.commands) {
                const auto name = ids.find(command.command);
                if (name != ids.end() && name->is_string()) command.title = name->get<std::string>();
            }
        }
        std::vector<summit::OpenTab> tabs;
        const auto list = json::parse(ToString(env, tabList), nullptr, false);
        if (list.is_array()) for (const auto& tab : list) {
            if (tab.is_object()) tabs.push_back({tab.value("id", int64_t{}), tab.value("url", ""),
                tab.value("title", ""), tab.value("label", "")});
        }
        // Where a typed site leads, and an e-mail address's site (#722).
        if (!privateMode && !tor) summit::AddTypedRedirects(matches, records.typedRedirects, text, limit, complete, gProfile.neverSuggest);
        summit::AddEmailSite(matches, text, limit);
        summit::AddOpenTabs(matches, tabs, text, limit);
        if (gProfile.openTabFirst) summit::PreferOpenTab(matches, tabs, text, limit);
        if (!tor) parts.engines = summit::SearchChoices(text, privateMode);
    }
    json result = {{"fill", {{"text", matches.fill.text}, {"url", matches.fill.url}}},
        {"engine", parts.provider.name}, {"bangs", bangs}};
    const auto addPage = [&](const summit::Suggestion& item, bool enter) {
        pages.push_back({{"url", item.url}, {"title", item.title}, {"bookmark", item.kind == Kind::Bookmark},
            {"site", item.kind == Kind::Site}, {"preferred", enter}, {"tabID", item.tabID}, {"label", item.label},
            {"command", item.kind == Kind::Calculator ? "=" : item.command}});
    };
    if (site) {
        for (const auto& item : matches.pages) addPage(item, false);
        result["late"] = pages.size();
    } else {
        const auto rows = summit::AddressRows(std::move(parts));
        const auto late = summit::LateSearchPlace(rows, -1);
        for (size_t i = 0; i < rows.size(); ++i) {
            if (i == late) result["late"] = pages.size();
            const auto& row = rows[i];
            const auto& item = row.item;
            switch (row.what) {
            case What::Keyword:
            case What::Go:
                result["go"] = summit::ShortAddress(item.url);
                break;
            case What::Bang:
                result["bang"] = {{"name", item.title}, {"terms", resultBangTerms}, {"address", summit::ShortAddress(item.url)}};
                break;
            case What::Search:
                if (row.enter) result["search"] = row.engine.name;
                else pages.push_back({{"url", row.engine.URL(item.title)}, {"title", item.title},
                    {"label", "Search " + row.engine.name}, {"search", true}});
                break;
            case What::Command:
            case What::Page:
                addPage(item, row.enter);
                break;
            case What::Engine:
                engines.push_back({{"id", row.engine.id}, {"name", row.engine.name}});
                break;
            default:
                break;
            }
        }
    }
    result["pages"] = std::move(pages);
    result["engines"] = std::move(engines);
    return ToJava(env, result.dump());
}

SUMMIT_JNI(jlong, visit)(JNIEnv* env, jclass, jstring url, jstring title, jint container)
{
    std::lock_guard lock(gLock);
    summit::PageRecord page;
    page.url = ToString(env, url);
    page.title = ToString(env, title);
    const auto time = summit::HistoryNowMicroseconds();
    return ChangeHistory(container, [&](auto& records) { return records.VisitWithTransitionAt(page, 0, time); }) ? time : 0;
}

SUMMIT_JNI(void, setVisitTitle)(JNIEnv* env, jclass, jstring url, jlong time, jstring title, jint container)
{
    std::lock_guard lock(gLock);
    ChangeHistory(container, [&](auto& records) {
        return summit::SetVisitTitle(records.history, ToString(env, url), time, ToString(env, title));
    });
}

// -1 for all, 0 for shared (including extension queries), otherwise one container.
SUMMIT_JNI(jstring, history)(JNIEnv* env, jclass, jint limit, jint source)
{
    std::lock_guard lock(gLock);
    struct Row { const summit::PageRecord* page; uint32_t container; };
    std::vector<Row> pages;
    auto add = [&](uint32_t container) {
        if (source >= 0 && container != static_cast<uint32_t>(source)) return;
        for (const auto& page : HistoryFor(container).history)
            pages.push_back({ &page, container });
    };
    add(0);
    for (auto container : gOwnHistories->Containers()) add(container);
    std::stable_sort(pages.begin(), pages.end(), [](auto& a, auto& b) { return a.page->visited > b.page->visited; });
    json result = json::array();
    for (const auto& row : pages) {
        if (limit > 0 && static_cast<jint>(result.size()) >= limit) break;
        auto page = PageJson(*row.page);
        if (row.container) page["container"] = row.container;
        result.push_back(std::move(page));
    }
    return ToJava(env, result.dump());
}

void RemovePage(summit::Profile& profile, const std::string& url)
{
    const auto isIt = [&](const summit::PageRecord& page) { return page.url == url; };
    profile.RemoveSuggestion(url);
    profile.ForgetClosedPages([&](const summit::PageRecord& page, int64_t) { return isIt(page); });
}

SUMMIT_JNI(void, removeHistory)(JNIEnv* env, jclass, jstring url, jint container)
{
    std::lock_guard lock(gLock);
    const auto address = ToString(env, url);
    if (!container) RemovePage(gProfile, address);
    else gOwnHistories->Clear([&](auto& records) { RemovePage(records, address); }, container);
}

// A filtered History list, or all separate histories for browsingData.remove.
SUMMIT_JNI(void, clearOwnHistory)(JNIEnv*, jclass, jint container, jlong since)
{
    std::lock_guard lock(gLock);
    gOwnHistories->Clear([&](auto& records) {
        if (since) records.ForgetVisitsSince(since);
        else records.ClearHistory();
    }, container > 0 ? std::optional<uint32_t>(container) : std::nullopt);
    gOwnHistories->Flush();
}

SUMMIT_JNI(jboolean, isBookmarked)(JNIEnv* env, jclass, jstring url)
{
    std::lock_guard lock(gLock);
    return gProfile.bookmarks.Contains(ToString(env, url));
}

// Adds a bookmark for the page, or removes the existing one. Returns whether
// the page is bookmarked afterwards.
SUMMIT_JNI(jboolean, toggleBookmark)(JNIEnv* env, jclass, jstring url, jstring title)
{
    std::lock_guard lock(gLock);
    std::string address = ToString(env, url);
    const bool added = !gProfile.bookmarks.Contains(address);
    if (!added) gProfile.RemoveBookmark(address);
    else {
        summit::PageRecord page;
        page.url = address;
        page.title = ToString(env, title);
        gProfile.AddBookmark(page, false);
    }
    // Save as for other bookmark edits. Sync remembers what it sent, so
    // an edit lost to a crash would later look like the opposite change.
    if (gOpen && gWritable) gProfileWriter.Schedule(gProfile, gProfilePath);
    return added;
}

namespace {
json NodeJson(const summit::BookmarkNode& node)
{
    json result = {{"id", node.id}, {"title", node.title}};
    if (node.folder) {
        json children = json::array();
        for (const auto& child : node.children)
            children.push_back(NodeJson(child));
        result["children"] = children;
    } else if (node.separator) {
        result["separator"] = true;
    } else {
        result["url"] = node.url;
    }
    return result;
}
}

// The bookmark tree: {"bar": node, "other": node}; folders have "children".
SUMMIT_JNI(jstring, bookmarks)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    json result = {{"bar", NodeJson(gProfile.bookmarks.Bar())}, {"other", NodeJson(gProfile.bookmarks.Other())}};
    return ToJava(env, result.dump());
}

SUMMIT_JNI(jstring, readingList)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    json result = json::array();
    for (const auto& item : gProfile.readingList)
        result.push_back({{"url", item.url}, {"title", item.title}, {"read", item.read != 0}});
    return ToJava(env, result.dump());
}

SUMMIT_JNI(void, addToReadingList)(JNIEnv* env, jclass, jstring url, jstring title)
{
    std::lock_guard lock(gLock);
    summit::AddToReadingList(gProfile.readingList, ToString(env, url), ToString(env, title), Now());
    if (gOpen && gWritable) gProfileWriter.Schedule(gProfile, gProfilePath);
}

// Never expose a WebView or load a page while reading profile pins. A pin
// gets a tab only when opened, and keeps its original container by name.
SUMMIT_JNI(jstring, sidebar)(JNIEnv* env, jclass)
{
    // Locked spaces and their pins are marked (#1377): the app lists none of their contents.
    json spaces = json::array(), pins = json::array(), gone;
    {
        std::lock_guard lock(gLock);
        const auto ordered = summit::OrderedSpaces(gProfile.spaces, gProfile.spaceContainers);
        for (const auto& entry : ordered)
            spaces.push_back({{"id", entry.id}, {"name", entry.space.name}, {"icon", entry.space.icon}, {"color", entry.space.color}, {"hours", entry.space.hours},
                {"lock", summit::spacelock::HasLock(gProfile, entry.id)}, {"shut", !summit::spacelock::MayShow(gProfile, entry.id)}});
        for (const auto& row : summit::PlacePins(gProfile.pins, ordered)) {
            const auto& pin = row.pin;
            pins.push_back({{"id", row.id}, {"space", row.space}, {"folder", pin.folder}, {"parent", row.parent},
                {"title", summit::PinLabel(pin)}, {"name", pin.title}, {"url", pin.url}, {"container", pin.container}, {"hidden", !summit::spacelock::MayShow(gProfile, row)}});
        }
        gone = summit::spacelock::GoneSpaces(gProfile);
    }
    return ToJava(env, json{{"spaces", spaces}, {"pins", pins}, {"gone", gone}}.dump(-1, ' ', true, json::error_handler_t::replace));
}

// The return value is the affected id, empty if the change was refused.
SUMMIT_JNI(jstring, editSidebar)(JNIEnv* env, jclass, jbyteArray request)
{
    std::string bytes(env->GetArrayLength(request), '\0');
    env->GetByteArrayRegion(request, 0, bytes.size(), reinterpret_cast<jbyte*>(bytes.data()));
    const auto edit = json::parse(bytes, nullptr, false);
    if (!edit.is_object()) return ToJava(env, "");
    const auto action = edit.value("action", "");
    auto id = edit.value("id", "");
    const auto name = edit.value("name", "");
    const auto space = edit.value("space", "");
    const auto parent = edit.value("parent", "");
    std::lock_guard lock(gLock);
    if (!gWritable || !gOpen) return ToJava(env, "");
    auto& spaces = gProfile.spaces;
    auto& pins = gProfile.pins;
    const auto ordered = summit::OrderedSpaces(spaces, gProfile.spaceContainers);
    if (action == "newSpace")
        return ToJava(env, summit::AddSpace(spaces, name, "", ""));
    if (action == "renameSpace" || action == "spaceHours") {
        if (spaces.empty() && id.empty()) {
            id = summit::kDefaultSpaceID;
            spaces.emplace(id, summit::Space{summit::kDefaultSpaceName, "", "", 0});
        }
        const bool done = action == "renameSpace" ? summit::RenameSpace(spaces, id, name)
            : summit::SetSpaceHours(spaces, id, std::atoi(name.c_str()));
        return ToJava(env, done ? id : "");
    }
    if (action == "deleteSpace") {
        // Locked: unlock it first. Its lock goes with it.
        if (!summit::spacelock::MayShow(gProfile, id)) return ToJava(env, "");
        if (!summit::RemoveSpace(spaces, gProfile.spaceContainers, id)) return ToJava(env, "");
        summit::spacelock::RemoveLock(gProfile, id);
        return ToJava(env, id);
    }
    if (action == "pin" || action == "folder") {
        summit::Pin pin;
        pin.space = space;
        pin.parent = parent;
        pin.title = name;
        pin.folder = action == "folder";
        pin.url = edit.value("url", "");
        pin.pageTitle = edit.value("title", "");
        pin.container = ContainerName(edit.value("container", 0u));
        return ToJava(env, summit::AddPin(pins, ordered, std::move(pin)));
    }
    const auto found = pins.find(id);
    if (found == pins.end()) return ToJava(env, "");
    for (const auto& row : summit::PlacePins(pins, ordered))
        if (row.id == id && !summit::spacelock::MayShow(gProfile, row)) return ToJava(env, "");
    if (action == "renamePin")
        found->second.title = summit::CleanTabName(name);
    else if (action == "deletePin") {
        if (found->second.folder) summit::UngroupPin(pins, ordered, id);
        else summit::RemovePin(pins, ordered, id);
    } else if (action != "movePin" || !summit::MovePin(pins, ordered, id, space, parent))
        return ToJava(env, "");
    return ToJava(env, id);
}

SUMMIT_JNI(jstring, sidebarLocation)(JNIEnv* env, jclass)
{
    using namespace summit::importing;
    return ToJava(env, std::string(kSidebarPlaceOnMac) + "\n\n" + kSidebarPlaceOnWindows);
}

static summit::importing::SidebarChoice EverythingIn(const summit::importing::Sidebar& sidebar, bool asOpen)
{
    summit::importing::SidebarChoice choice;
    for (const auto& [profile, pages] : sidebar.favorites) choice.profiles.insert(profile);
    for (const auto& space : sidebar.spaces) choice.profiles.insert(space.profile);
    choice.asOpen = asOpen;
    return choice;
}

// The picker supplies a bounded copy in the app's cache. Read and parse
// outside gLock. Import and Undo run against the latest saved tab list.
SUMMIT_JNI(jstring, importSidebar)(JNIEnv* env, jclass, jstring path, jstring shown, jlong previewId, jboolean asOpen)
{
    using namespace summit::importing;
    if (!previewId) {
        std::string error;
        auto sidebar = ReadSidebarFile(ToString(env, path), &error);
        std::lock_guard lock(gLock);
        gPreview = std::move(sidebar);
        if (!gPreview) return ToJava(env, json{{"error", error}}.dump(-1, ' ', true, json::error_handler_t::replace));
        json result = {{"id", ++gPreviewId}, {"preview", ListSidebar(*gPreview, gProfile.spaces).Text()}};
        // The list of links that Arc exports for people (#1364).
        if (gPreview->list) {
            result["note"] = kListNote;
            result["asOpen"] = ListSidebar(ChooseSidebar(*gPreview, EverythingIn(*gPreview, true)), gProfile.spaces).Text();
        }
        return ToJava(env, result.dump(-1, ' ', true, json::error_handler_t::replace));
    }
    std::lock_guard lock(gLock);
    if (!gOpen || !gWritable || !gPreview || previewId != gPreviewId) return ToJava(env, "{}");
    if (asOpen && gPreview->list) gPreview = ChooseSidebar(*gPreview, EverythingIn(*gPreview, true));
    auto added = StoreSidebar(gProfile, *gPreview, TabsOpenIn(gProfile), ToString(env, shown));
    gPreview.reset();
    json tabs = json::array();
    for (const auto& tab : added.tabs)
        tabs.push_back({{"url", tab.url}, {"title", tab.title}, {"space", tab.space}});
    json result = {{"summary", added.Summary()}, {"notes", added.notes}, {"tabs", std::move(tabs)}};
    if (!added.Summary().empty()) gImported = std::move(added);
    return ToJava(env, result.dump(-1, ' ', true, json::error_handler_t::replace));
}

SUMMIT_JNI(void, discardSidebar)(JNIEnv*, jclass, jlong previewId)
{
    std::lock_guard lock(gLock);
    if (previewId == gPreviewId) gPreview.reset();
}

SUMMIT_JNI(void, undoSidebar)(JNIEnv*, jclass)
{
    std::lock_guard lock(gLock);
    if (gOpen && gWritable) summit::importing::UndoSidebar(gProfile, gImported);
    gImported = {};
}

// The first window's tabs: {"tabs": [{"url", "title", "name", "icon", "state": the back/forward list as base64, ...}],
// "selected": n}.
SUMMIT_JNI(jstring, session)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    json tabs = json::array(), groups = json::array();
    size_t selected = 0;
    if (!gProfile.windows.empty()) {
        const auto& window = gProfile.windows.front();
        for (const auto& group : window.groups)
            groups.push_back({{"title", group.title}, {"color", group.color}, {"collapsed", group.collapsed}});
        for (size_t i = 0; i < window.tabs.size(); ++i) {
            auto page = PageJson(window.tabs[i]);
            page["pinned"] = i < window.pinned;
            page["pinTarget"] = window.PinTarget(i);
            if (i < window.pinIDs.size()) page["pinId"] = window.pinIDs[i];
            if (i < window.tabSpaces.size()) page["space"] = window.tabSpaces[i];
            if (i < window.containers.size()) page["container"] = window.containers[i];
            // The name and icon the person gave it (#712).
            page["name"] = window.tabs[i].tabName;
            page["icon"] = window.tabs[i].tabIcon;
            page["byForgetting"] = window.tabs[i].byForgetting;
            if (i < window.lastUsed.size()) page["lastUsed"] = window.lastUsed[i];
            if (!window.tabs[i].sessionState.empty()) page["state"] = summit::Base64(window.tabs[i].sessionState);
            if (i < window.tabGroups.size()) page["group"] = window.tabGroups[i];
            tabs.push_back(std::move(page));
        }
        selected = gProfile.windows.front().selected;
    }
    json result = {{"tabs", tabs}, {"groups", groups}, {"selected", selected}, {"restore", gProfile.restoreSession}};
    if (!gProfile.windows.empty()) result["space"] = gProfile.windows.front().space;
    return ToJava(env, result.dump());
}

SUMMIT_JNI(void, setSession)(JNIEnv* env, jclass, jstring sessionJson)
{
    std::lock_guard lock(gLock);
    json session = json::parse(ToString(env, sessionJson), nullptr, false);
    if (session.is_discarded() || !session.is_object())
        return;
    summit::WindowSession window;
    // Tab groups (#741): each tab's is an index into them plus one.
    for (const auto& group : session.value("groups", json::array())) {
        window.groups.push_back({});
        window.groups.back().title = group.value("title", "");
        window.groups.back().color = group.value("color", "grey");
        window.groups.back().collapsed = group.value("collapsed", false);
    }
    for (const auto& tab : session.value("tabs", json::array())) {
        summit::PageRecord page;
        page.sessionState = SessionState(tab);
        page.byForgetting = tab.value("byForgetting", false);
        page.url = tab.value("url", "");
        page.title = tab.value("title", "");
        if (page.url.empty()) continue;
        page.tabName = summit::CleanTabName(tab.value("name", ""));
        page.tabIcon = summit::CleanTabIcon(tab.value("icon", ""));
        if (tab.value("pinned", false) && window.pinned == window.tabs.size()) {
            ++window.pinned;
            window.pinTargets.push_back(summit::WebActionURL(tab.value("pinTarget", "")));
            window.pinIDs.push_back(tab.value("pinId", ""));
        }
        window.tabs.push_back(std::move(page));
        window.tabSpaces.push_back(tab.value("space", ""));
        window.containers.push_back(tab.value("container", 0u));
        window.lastUsed.push_back(tab.value("lastUsed", int64_t{}));
        window.tabGroups.push_back(std::min<size_t>(tab.value("group", 0u), window.groups.size()));
    }
    window.space = session.value("space", "");
    window.selected = session.value("selected", 0u);
    if (window.selected >= window.tabs.size())
        window.selected = window.tabs.empty() ? 0 : window.tabs.size() - 1;
    gProfile.windows.clear();
    if (window.tabs.empty()) return;
    gProfile.windows.push_back(std::move(window));
    // Older releases only see pins in the session. Do not give one of
    // those releases a tab it would open outside its named container.
    if (gProfile.pinsKept && !gProfile.pins.empty()) {
        auto available = gProfile.pins;
        std::erase_if(available, [](const auto& entry) {
            const auto& name = entry.second.container;
            return !name.empty() && !ContainerNumber(name);
        });
        summit::WindowsForSaving(gProfile.windows, available,
            summit::OrderedSpaces(gProfile.spaces, gProfile.spaceContainers), ContainerNumber);
    }
}

// Settings shared with air/OS's Preferences, as strings ("true"/"false" for
// switches). Unknown keys read as "".
SUMMIT_JNI(jstring, setting)(JNIEnv* env, jclass, jstring keyString)
{
    std::lock_guard lock(gLock);
    std::string key = ToString(env, keyString);
    auto flag = [](bool value) { return std::string(value ? "true" : "false"); };
    std::string value;
    if (key == "searchEngine") value = summit::CurrentSearchEngine().id;
    else if (key == "privateSearchEngine") value = gProfile.privateSearchEngine;
    else if (key == "bangs") value = flag(gProfile.bangs);
    else if (key == "bangsAI") value = flag(gProfile.bangsAI);
    else if (key == "homeURL") value = gProfile.homeURL;
    else if (key == "userAgent") value = gProfile.userAgent;
    else if (key == "webFonts") value = gProfile.webFonts;
    // Energy Saver (#626; EnergyJni.cpp): "off", "battery" (with Android's Battery Saver) or "always".
    else if (key == "energySaver") value = gProfile.energySaver;
    else if (key == "unloadUnusedMinutes") value = std::to_string(gProfile.unloadUnusedMinutes);
    else if (key == "keepAwakeSites") {
        for (const auto& site : gProfile.keepAwakeSites) value += (value.empty() ? "" : ", ") + site;
    }
    else if (key == "webrtcIPPolicy") value = gProfile.webrtcIPPolicy;
    else if (key == "autoplay") value = gProfile.autoplay;
    else if (key == "restoreSession") value = flag(gProfile.restoreSession);
    // Since Last Visit (docs/since-last-visit.md).
    else if (key == "sinceLastVisit") value = flag(gProfile.sinceLastVisit.enabled);
    else if (key == "sinceLastVisitStyle") value = gProfile.sinceLastVisit.style;
    else if (key == "sinceLastVisitKeep") value = std::to_string(gProfile.sinceLastVisit.keepDays);
    else if (key == "verticalTabs") value = flag(gProfile.verticalTabs);
    else if (key == "verticalTabsCollapsed") value = flag(gProfile.verticalTabsCollapsed);
    else if (key == "verticalTabsWidth") value = std::to_string(gProfile.verticalTabsWidth);
    else if (key == "showBookmarksBar") value = flag(gProfile.showBookmarksBar);
    else if (key == "recentTabOrder") value = flag(gProfile.recentTabOrder);
    else if (key == "httpsFirst") value = flag(gProfile.httpsFirst);
    else if (key == "preventCrossSiteTracking") value = flag(gProfile.preventCrossSiteTracking);
    else if (key == "savePasswords") value = flag(gProfile.savePasswords);
    else if (key == "reduceMotion") value = flag(gProfile.reduceMotion);
    else if (key == "pullToReload") value = flag(gProfile.pullToReload);
    else if (key == "blockNotificationRequests") value = flag(gProfile.blockNotificationRequests);
    else if (key == "memorySaver") value = gProfile.memorySaver;
    else if (key == "autoPictureInPicture") value = gProfile.autoPictureInPicture.enabled ? "true" : "false";
    else if (key == "darkPages") value = gProfile.darkPages.enabled ? "true" : "false";
    else if (key == "openTabFirst") value = gProfile.openTabFirst ? "true" : "false";
    else if (key == "searchSuggestions") value = flag(gProfile.searchSuggestions);
    else if (key == "switchToOpen") value = flag(gProfile.tabPreferences.switchToOpen != "off");
    else if (key == "closeUnusedHours") value = std::to_string(summit::CloseUnusedHours(gProfile.tabPreferences.closeUnusedHours));
    else if (key == "unloadWhenMemoryIsLow") value = flag(gProfile.unloadWhenMemoryIsLow);
    else if (key == "freezeHiddenTabs") value = flag(gProfile.freezeHiddenTabs);
    else if (key == "spellChecking") value = flag(gProfile.spellChecking);
    else if (key == "minimumFontSize") value = std::to_string(gProfile.minimumFontSize);
    else if (key == "fingerprintingProtection") value = flag(gProfile.fingerprintingProtection);
    else if (key == "fingerprintingBlendIn") value = flag(gProfile.fingerprintingBlendIn);
    else if (key == "autoTranslateBlendIn") value = flag(gProfile.translation.autoBlendIn);
    else if (key == "translationNeverSites") value = json(gProfile.translation.neverSites).dump();
    else if (key == "vpnTimeZoneLookup") value = flag(gProfile.vpnTimeZoneLookup);
    else if (key == "contentBlocking") value = gProfile.contentBlocking;
    else if (key == "extensionDeveloperMode") value = flag(gProfile.extensionDeveloperMode);
    else if (key == "recordDownloadOrigin") value = flag(gProfile.recordDownloadOrigin);
    else if (key == "askDownloadPlace") value = flag(gProfile.askDownloadPlace);
    else if (key == "askAfterCrash") value = flag(gProfile.askAfterCrash);
    else if (key == "globalPrivacyControl") value = flag(gProfile.network.gpc);
    else if (key == "hardenedEverywhere") value = flag(gProfile.hardenedEverywhere);
    else if (key == "hardenedMode") value = gProfile.hardenedEverywhere ? "everywhere"
        : gProfile.hardenUnfamiliar ? "unfamiliar" : "chosen";
    return ToJava(env, value);
}

SUMMIT_JNI(jstring, familiarHosts)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    return ToJava(env, json(gProfile.FamiliarHosts()).dump());
}

SUMMIT_JNI(jint, webRTCPolicy)(JNIEnv*, jclass, jboolean privateTab)
{
    std::lock_guard lock(gLock);
    return summit::WebRTCIPPolicyInForce(gProfile, privateTab);
}

SUMMIT_JNI(jstring, extensionPrivacy)(JNIEnv* env, jclass, jstring regular, jstring incognito)
{
    summit::SetExtensionPrivacyValues(ToString(env, regular), ToString(env, incognito));
    return ToJava(env, summit::ExtensionPrivacyController("network.webRTCIPHandlingPolicy", false));
}

SUMMIT_JNI(jboolean, forgetExtensionSearchEngine)(JNIEnv* env, jclass, jstring identifier)
{
    std::lock_guard lock(gLock);
    return gProfile.ForgetExtensionSearchEngine(ToString(env, identifier));
}

// A list of sites as typed, with spaces between them.
static std::string SiteWords(std::string text)
{
    std::replace_if(text.begin(), text.end(), [](char c) { return c == ',' || c == ';' || c == '\n' || c == '\t'; }, ' ');
    return text;
}

SUMMIT_JNI(jboolean, setSetting)(JNIEnv* env, jclass, jstring keyString, jstring valueString)
{
    std::lock_guard lock(gLock);
    std::string key = ToString(env, keyString);
    std::string value = ToString(env, valueString);
    bool on = value == "true";
    if (key == "searchEngine") {
        gProfile.ChooseSearchEngine(value);
    } else if (key == "privateSearchEngine" || key == "bangs" || key == "bangsAI") {
        // Private tabs' own engine ("" for the normal one) and !bangs (#624).
        if (key == "bangs") gProfile.bangs = on;
        else if (key == "bangsAI") gProfile.bangsAI = on;
        else {
            const auto engines = summit::SearchEngines();
            if (!value.empty() && (value.starts_with("extension:")
                || std::none_of(engines.begin(), engines.end(), [&](const auto& engine) { return engine.id == value; }))) return false;
            gProfile.privateSearchEngine = value;
        }
        gProfile.ApplySearchSettings();
    } else if (key == "homeURL") gProfile.homeURL = value;
    else if (key == "userAgent") gProfile.userAgent = summit::FindUserAgentPreset(value).id;
    else if (key == "webFonts") {
        const auto& choices = summit::WebFontChoices();
        if (std::none_of(choices.begin(), choices.end(), [&](const auto& choice) { return choice.id == value; })) return false;
        gProfile.webFonts = value;
    }
    else if (key == "energySaver") gProfile.energySaver = summit::energy::ModeName(summit::energy::ParseMode(value));
    else if (key == "unloadUnusedMinutes") gProfile.unloadUnusedMinutes = std::clamp(std::atoi(value.c_str()), 0, 7 * 24 * 60);
    else if (key == "keepAwakeSites") {
        gProfile.keepAwakeSites.clear();
        std::istringstream words(SiteWords(value));
        for (std::string word; words >> word && gProfile.keepAwakeSites.size() < 500;)
            if (auto site = summit::energy::NormalizeSite(word); !site.empty()
                && std::find(gProfile.keepAwakeSites.begin(), gProfile.keepAwakeSites.end(), site) == gProfile.keepAwakeSites.end())
                gProfile.keepAwakeSites.push_back(std::move(site));
    }
    else if (key == "webrtcIPPolicy") return gProfile.SetWebRTCIPPolicy(value);
    else if (key == "autoplay") gProfile.autoplay = value;
    else if (key == "restoreSession") gProfile.restoreSession = on;
    // Since Last Visit: values outside the choices are refused.
    else if (key == "sinceLastVisit") gProfile.sinceLastVisit.enabled = on;
    else if (key == "sinceLastVisitStyle") {
        if (value != "tint" && value != "marks" && value != "count") return false;
        gProfile.sinceLastVisit.style = value;
    } else if (key == "sinceLastVisitKeep") {
        const int number = std::atoi(value.c_str());
        const auto& choices = summit::SinceLastVisitPreferences::kKeepChoices;
        if (std::find(std::begin(choices), std::end(choices), number) == std::end(choices)) return false;
        gProfile.sinceLastVisit.keepDays = number;
    }
    else if (key == "verticalTabs") gProfile.verticalTabs = on;
    else if (key == "verticalTabsCollapsed") gProfile.verticalTabsCollapsed = on;
    // Logical pixels (dp), 0 for the front end's default; as Profile::FromJSON clamps it.
    else if (key == "verticalTabsWidth") gProfile.verticalTabsWidth = std::clamp(std::atoi(value.c_str()), 0, 1000);
    else if (key == "showBookmarksBar") gProfile.showBookmarksBar = on;
    else if (key == "recentTabOrder") gProfile.recentTabOrder = on;
    else if (key == "httpsFirst") gProfile.httpsFirst = on;
    else if (key == "preventCrossSiteTracking") gProfile.preventCrossSiteTracking = on;
    else if (key == "savePasswords") gProfile.savePasswords = on;
    else if (key == "reduceMotion") gProfile.reduceMotion = on;
    else if (key == "pullToReload") gProfile.pullToReload = on;
    else if (key == "blockNotificationRequests") gProfile.blockNotificationRequests = on;
    else if (key == "autoPictureInPicture") gProfile.autoPictureInPicture.enabled = value == "true";
    else if (key == "darkPages") gProfile.darkPages.enabled = value == "true";
    else if (key == "openTabFirst") gProfile.openTabFirst = value == "true";
    else if (key == "searchSuggestions") gProfile.searchSuggestions = on;
    else if (key == "memorySaver") gProfile.memorySaver = summit::memory::ModeName(summit::memory::ParseMode(value));
    // One window here: "all" means the same to a profile used elsewhere.
    else if (key == "switchToOpen") gProfile.tabPreferences.switchToOpen = on ? "all" : "off";
    else if (key == "closeUnusedHours") gProfile.tabPreferences.closeUnusedHours = summit::CloseUnusedHours(std::atoi(value.c_str()));
    else if (key == "unloadWhenMemoryIsLow") gProfile.unloadWhenMemoryIsLow = on;
    else if (key == "freezeHiddenTabs") gProfile.freezeHiddenTabs = on;
    else if (key == "spellChecking") gProfile.spellChecking = on;
    else if (key == "minimumFontSize") gProfile.minimumFontSize = std::atoi(value.c_str());
    else if (key == "fingerprintingProtection") gProfile.fingerprintingProtection = on;
    else if (key == "fingerprintingBlendIn") gProfile.fingerprintingBlendIn = on;
    else if (key == "autoTranslateBlendIn") gProfile.translation.autoBlendIn = on;
    else if (key == "vpnTimeZoneLookup") gProfile.vpnTimeZoneLookup = on;
    else if (key == "extensionDeveloperMode") gProfile.extensionDeveloperMode = on;
    else if (key == "recordDownloadOrigin") gProfile.recordDownloadOrigin = on;
    else if (key == "askDownloadPlace") gProfile.askDownloadPlace = on;
    else if (key == "askAfterCrash") gProfile.askAfterCrash = on;
    else if (key == "globalPrivacyControl") gProfile.network.gpc = on;
    else if (key == "hardenedEverywhere") gProfile.hardenedEverywhere = on;
    else if (key == "hardenedMode") {
        if (value != "chosen" && value != "unfamiliar" && value != "everywhere") return false;
        gProfile.hardenedEverywhere = value == "everywhere";
        gProfile.hardenUnfamiliar = value == "unfamiliar";
    }
    else if (key == "contentBlocking") {
        // Preferences › Privacy › Block trackers and ads (#318, #346).
        auto level = summit::contentblocker::ParseLevel(value);
        if (!level) return false;
        gProfile.contentBlocking = summit::contentblocker::LevelName(*level);
    } else return false;
    return true;
}

// [{"id", "name"}] in menu order.
SUMMIT_JNI(jstring, searchEngines)(JNIEnv* env, jclass)
{
    json result = json::array();
    for (const auto& engine : summit::SearchEngines())
        result.push_back({{"id", engine.id}, {"name", engine.name}});
    return ToJava(env, result.dump());
}

// [{"id", "name", "agent"}]; an empty agent means the engine's own.
SUMMIT_JNI(jstring, userAgentPresets)(JNIEnv* env, jclass)
{
    json result = json::array();
    for (const auto& preset : summit::UserAgentPresets())
        result.push_back({{"id", preset.id}, {"name", preset.name}, {"agent", preset.agent}});
    return ToJava(env, result.dump());
}

// Summit's own connections (#625) as they are on Android: which there are, and where their other switches are.
namespace {
std::vector<summit::OwnConnection> OwnConnections(bool updates)
{
    std::vector<summit::OwnConnection> connections;
    for (auto connection : summit::kOwnConnections) {
        const std::string_view id = connection.id;
        // Not on Android: Google Play updates its builds, the system finds sign-in pages, and there are no
        // feeds or breach check.
        if ((id == "updates" && !updates) || id == "captive-portal" || id == "feeds" || id == "password-check") continue;
        if (id == "updates") {
            connection.destination = "github.com: the signed list of the latest release. A build is downloaded only when you choose Update";
            connection.when = "2 to 60 minutes after starting if due, then once a day while Summit is open";
            connection.control = "Security › \"Check for updates\"";
            connection.whenOff = "Summit does not look for new builds, not even with Check now";
        } else if (id == "search-suggestions") {
            connection.when = "while you type, once you have turned it on; never in private or Tor tabs";
            connection.control = "Search engine and home page \u203a \"Show suggestions from the search engine\"";
        } else if (id == "filter-lists") {
            connection.control = "Trackers and ads (the blocker and its filter lists)";
        } else if (id == "translation-models") {
            connection.when = "once per language pair, when you approve the download (pages are translated on this device)";
            connection.whenOff = "Only languages whose files are already on this device can be translated";
        } else if (id == "location") {
            connection.destination = "nowhere from Summit itself: Android's location service answers";
            connection.control = "Android's location settings, and Site permissions";
            connection.switchable = false;
        } else if (id == "proxy-time-zone") {
            connection.name = "VPN time zone";
            connection.destination = "vpn-api.proton.me through the VPN, for its exit's time zone";
            connection.when = "while Match VPN time zone is on";
            connection.control = "Fingerprinting › \"Match VPN time zone\"";
        } else if (id == "sync") connection.control = "Disconnect the vault in Sync";
        else if (id == "tor") {
            connection.when = "while a Tor tab is open";
            connection.control = "closing the Tor tabs";
        }
        connections.push_back(connection);
    }
    return connections;
}
}

// {"enabled", "notice": the consent text or "", "list": [{"id", "name", "destination", "when", "control", "whenOff",
// "switchable", "on"}]}; updates: whether this build looks for updates itself.
SUMMIT_JNI(jstring, ownConnections)(JNIEnv* env, jclass, jboolean updates)
{
    std::lock_guard lock(gLock);
    const auto pending = summit::PendingOwnConnections(gProfile.services);
    json list = json::array();
    for (const auto& connection : OwnConnections(updates))
        list.push_back({{"id", connection.id}, {"name", connection.name}, {"destination", connection.destination},
            {"when", connection.when}, {"control", connection.control}, {"whenOff", connection.whenOff},
            {"switchable", connection.switchable}, {"on", !gProfile.services.off.contains(connection.id)
                && !(connection.switchable && summit::OwnConnectionPending(gProfile.services, connection))}});
    return ToJava(env, json({{"enabled", gProfile.services.enabled},
        {"notice", pending.empty() ? std::string() : summit::OwnConnectionsNotice(pending)}, {"list", list}}).dump());
}

// One connection's switch, or the master switch (id "").
SUMMIT_JNI(void, setOwnConnection)(JNIEnv* env, jclass, jstring idString, jboolean on)
{
    std::lock_guard lock(gLock);
    const auto id = ToString(env, idString);
    if (id.empty()) gProfile.services.enabled = on;
    else summit::SetOwnConnectionOn(gProfile.services, id, on);
    summit::SetOwnConnectionChoices(gProfile.services);
}

// The answer for the connections a new version added: Allow or Keep Off.
SUMMIT_JNI(void, answerOwnConnections)(JNIEnv*, jclass, jboolean allow)
{
    std::lock_guard lock(gLock);
    summit::AnswerPendingOwnConnections(gProfile.services, allow);
    summit::SetOwnConnectionChoices(gProfile.services);
}

// "" when Summit may make the connection, or why not.
SUMMIT_JNI(jstring, ownConnectionOff)(JNIEnv* env, jclass, jstring idString)
{
    const auto id = ToString(env, idString);
    return ToJava(env, summit::OwnConnectionAllowed(id) ? std::string() : summit::OwnConnectionOffText(id));
}

// Whether all open tabs are Tor tabs: scheduled requests wait then (#831).
SUMMIT_JNI(void, setOnlyTorTabs)(JNIEnv*, jclass, jboolean only)
{
    summit::SetOnlyTorWindows(only);
}

// The seconds after which a scheduled request looks again; 0: it can go out.
SUMMIT_JNI(jlong, scheduledConnectionWait)(JNIEnv*, jclass)
{
    return summit::ScheduledConnectionsWait() ? summit::kScheduledConnectionWait : 0;
}

namespace {
const std::string androidReleaseBase = "https://github.com/airos-works/summit/releases/download/latest-android/";
std::atomic<bool> cancelAndroidDownload { false };
}

// Use the same bounded, cookie-free HTTPS requests as store updates. The
// release notes, the API response and redirects cannot choose an APK.
SUMMIT_JNI(jstring, backgroundUserAgent)(JNIEnv* env, jclass)
{
    return ToJava(env, summit::network::kBackgroundUserAgent);
}

SUMMIT_JNI(jint, updateCheckDelaySeconds)(JNIEnv*, jclass, jboolean first)
{
    return static_cast<jint>(summit::UpdateCheckDelaySeconds(first));
}

SUMMIT_JNI(jstring, androidUpdate)(JNIEnv* env, jclass)
{
    const std::atomic<bool> cancelled { false };
    std::string sums, signature, comment, error;
    if (!summit::OwnConnectionAllowed("updates") || !summit::FetchStoreText(androidReleaseBase + "SHA256SUMS", 16384, cancelled, sums, error)
        || !summit::FetchStoreText(androidReleaseBase + "SHA256SUMS.minisig", 4096, cancelled, signature, error)
        || !summit::VerifyMinisign(sums, signature, summit::ReleaseSigningKeys(), error, &comment)
        || comment.rfind("summit release latest-android ", 0) != 0)
        return nullptr;
#if defined(__aarch64__)
    constexpr auto abi = "arm64-v8a";
#elif defined(__x86_64__)
    constexpr auto abi = "x86_64";
#else
    constexpr auto abi = "";
#endif
    auto apk = summit::ParseAndroidInstaller(sums, abi);
    if (!apk)
        return nullptr;
    return ToJava(env, json { { "version", apk->version }, { "name", apk->fileName }, { "sha256", apk->sha256 } }.dump());
}

SUMMIT_JNI(void, cancelAndroidDownload)(JNIEnv*, jclass, jboolean cancel)
{
    cancelAndroidDownload = cancel;
}

SUMMIT_JNI(jboolean, downloadAndroidUpdate)(JNIEnv* env, jclass, jstring name, jstring sha256, jstring path)
{
    return summit::FetchVerifiedPackage(androidReleaseBase + ToString(env, name), ToString(env, path),
        384 * 1024 * 1024, ToString(env, sha256), cancelAndroidDownload);
}

namespace {
std::atomic<bool> cancelTranslationDownload { false };
}

SUMMIT_JNI(void, cancelTranslationDownload)(JNIEnv*, jclass, jboolean cancel)
{
    cancelTranslationDownload = cancel;
}

// One file of the registry that is compiled in, for a page of that kind of tab. Blocks for the network.
SUMMIT_JNI(jboolean, downloadTranslationFile)(JNIEnv* env, jclass, jstring url, jlong size, jstring sha256, jstring path, jboolean isPrivate)
{
    summit::android::PrivateRequests requests(isPrivate);
    return size > 0 && summit::FetchVerifiedPackage(ToString(env, url), ToString(env, path), static_cast<size_t>(size),
        ToString(env, sha256), cancelTranslationDownload);
}

SUMMIT_JNI(jstring, mobileUserAgent)(JNIEnv* env, jclass)
{
    return ToJava(env, summit::MobileUserAgent());
}

SUMMIT_JNI(jstring, scriptInOwnTask)(JNIEnv* env, jclass, jstring statements, jstring expression)
{
    return ToJava(env, summit::ScriptInOwnTask(ToString(env, statements), ToString(env, expression)));
}

// The browser's locale, never the page's (en-US under Blend in).
SUMMIT_JNI(jstring, translationTarget)(JNIEnv* env, jclass, jstring locale, jboolean isPrivate, jboolean manual)
{
    std::lock_guard lock(gLock);
    const auto& settings = gProfile.translation;
    if (!manual && (!settings.autoBlendIn || !gProfile.fingerprintingBlendIn || !summit::FingerprintingProtectionInForce(gProfile, isPrivate)))
        return ToJava(env, {});
    return ToJava(env, summit::PageLanguageKey(settings.target.empty() ? ToString(env, locale) : settings.target));
}

SUMMIT_JNI(void, neverTranslate)(JNIEnv* env, jclass, jstring url, jboolean never)
{
    const auto site = summit::CrossSiteCookieSite(ToString(env, url));
    if (site.empty()) return;
    std::lock_guard lock(gLock);
    if (never) gProfile.translation.neverSites.insert(site);
    else gProfile.translation.neverSites.erase(site);
}

SUMMIT_JNI(jstring, pageTranslation)(JNIEnv* env, jclass, jbyteArray text, jstring address, jstring language, jstring registry)
{
    // A byte array keeps supplementary characters in standard UTF-8 for CLD2.
    const jsize length = env->GetArrayLength(text);
    if (!length || length > 65536) return ToJava(env, "{}");
    std::string sample(length, '\0');
    env->GetByteArrayRegion(text, 0, length, reinterpret_cast<jbyte*>(sample.data()));
    const auto detected = summit::DetectPageLanguage(sample);
    const auto target = ToString(env, language);
    if (!summit::PageNeedsTranslation(detected, target)) return ToJava(env, "{}");
    static const auto models = summit::ReadTranslationModels(ToString(env, registry));
    const auto route = summit::TranslationRoute(models, detected.code, target);
    if (route.empty()) return ToJava(env, "{}");
    const auto site = summit::CrossSiteCookieSite(ToString(env, address));
    const auto from = summit::PageLanguageKey(detected.code);
    json files = json::object();
    for (const auto& model : route)
        for (const auto& file : model.files)
            files[file.sha256] = {{"size", file.size}, {"url", file.url}};
    json result = {{"from", from}, {"to", target}, {"site", site}, {"files", files},
        {"fromName", summit::TranslationLanguageName(from)}, {"toName", summit::TranslationLanguageName(target)},
        {"specification", summit::TranslationSpecification(route)}};
    {
        std::lock_guard lock(gLock);
        const auto& choices = gProfile.translation;
        result["allowed"] = summit::DecideTranslation(choices, from, site, true) != summit::TranslationOffer::None;
        result["offer"] = summit::DecideTranslation(choices, from, site) != summit::TranslationOffer::None;
        result["never"] = choices.neverSites.contains(site);
    }
    return ToJava(env, result.dump());
}

// Settings › Proxy (#484), as Linux's Preferences › Network: {"mode":
// "system" | "none" | "manual", "http", "https", "socks", "bypass"}.
SUMMIT_JNI(jstring, proxySettings)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    const auto& proxy = gProfile.network.proxy;
    return ToJava(env, json({ { "mode", proxy.mode }, { "http", proxy.http }, { "https", proxy.https }, { "socks", proxy.socks },
        { "bypass", proxy.bypass }, { "private", summit::network::PrivateProxyAddress(gProfile.privateProxy) } }).dump());
}

SUMMIT_JNI(jstring, setPrivateProxy)(JNIEnv* env, jclass, jstring server)
{
    auto proxy = summit::network::PrivateProxy(ToString(env, server));
    if (!proxy) return ToJava(env, "Enter a server and port, such as proxy.example:8080 or socks5://proxy.example:1080.");
    std::lock_guard lock(gLock);
    gProfile.privateProxy = std::move(*proxy);
    return ToJava(env, "");
}

// Changes them: {}, or why not, for each field (a server that is not host:port, #839).
SUMMIT_JNI(jstring, setProxySettings)(JNIEnv* env, jclass, jstring settingsJson)
{
    json value = json::parse(ToString(env, settingsJson), nullptr, false);
    if (!value.is_object())
        return ToJava(env, R"({"mode":"not JSON"})");
    std::lock_guard lock(gLock);
    // What this screen does not show stays as it is.
    auto proxy = gProfile.network.proxy;
    proxy.mode = value.value("mode", "system");
    if (proxy.mode != "system" && proxy.mode != "none" && proxy.mode != "manual")
        return ToJava(env, R"({"mode":"unknown mode"})");
    json problems = json::object();
    for (auto [key, field] : { std::pair { "http", &proxy.http }, std::pair { "https", &proxy.https }, std::pair { "socks", &proxy.socks } }) {
        auto text = summit::Trim(value.value(key, ""));
        if (text.empty() || summit::network::ValidHostPort(text))
            *field = std::move(text);
        else if (proxy.mode == "manual") // Otherwise the fields are not shown.
            problems[key] = "Write the proxy's name and port, such as proxy.example.com:8080.";
    }
    if (!problems.empty())
        return ToJava(env, problems.dump());
    proxy.bypass = value.value("bypass", proxy.bypass);
    gProfile.network.proxy = proxy;
    return ToJava(env, "{}");
}

SUMMIT_JNI(jstring, proxyToOfferForHttps)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    return ToJava(env, summit::network::ProxyToOfferForHttps(gProfile.network.proxy));
}

SUMMIT_JNI(jstring, siteListProblem)(JNIEnv* env, jclass, jstring sites)
{
    std::istringstream words(SiteWords(ToString(env, sites)));
    for (std::string word; words >> word;)
        if (summit::energy::NormalizeSite(word).empty())
            return ToJava(env, "\u201c" + word + "\u201d is not a site's name. Write it as in example.com.");
    return ToJava(env, "");
}

// Settings › Secure DNS (#484), as air/OS's and Linux's Preferences › Network:
// {"mode": "off" | "automatic" | "provider" | "custom", "provider", "nextDNSId",
// "customURL", "providers": [{"id", "name"}], "inUse": what applies with the
// network's name servers (a JSON array of addresses)}.
SUMMIT_JNI(jstring, secureDnsSettings)(JNIEnv* env, jclass, jstring nameServersJson)
{
    std::vector<std::string> servers;
    if (auto list = json::parse(ToString(env, nameServersJson), nullptr, false); list.is_array()) {
        for (const auto& server : list)
            if (server.is_string()) servers.push_back(server.get<std::string>());
    }
    std::lock_guard lock(gLock);
    const auto& dns = gProfile.network.dns;
    json providers = json::array();
    for (const auto& provider : summit::network::SecureDNSProviders())
        providers.push_back({ { "id", provider.id }, { "name", provider.name } });
    auto inUse = summit::network::ResolveSecureDNS(dns, servers).description;
    if (gProfile.network.proxy.Manual()) inUse += " (names a proxy reaches are looked up by the proxy)";
    return ToJava(env, json({ { "mode", dns.mode }, { "provider", dns.provider }, { "nextDNSId", dns.nextDNSId },
        { "customURL", dns.customURL }, { "providers", providers }, { "inUse", inUse } }).dump());
}

// Changes them; "" or why not.
SUMMIT_JNI(jstring, setSecureDnsSettings)(JNIEnv* env, jclass, jstring settingsJson)
{
    json value = json::parse(ToString(env, settingsJson), nullptr, false);
    if (!value.is_object())
        return ToJava(env, "not JSON");
    summit::network::SecureDNSSettings dns;
    dns.mode = value.value("mode", "automatic");
    dns.provider = value.value("provider", dns.provider);
    dns.nextDNSId = summit::Trim(value.value("nextDNSId", ""));
    dns.customURL = summit::Trim(value.value("customURL", ""));
    if (dns.mode != "off" && dns.mode != "automatic" && dns.mode != "provider" && dns.mode != "custom")
        return ToJava(env, "unknown mode");
    if (dns.mode == "provider" && !summit::network::FindSecureDNSProvider(dns.provider))
        return ToJava(env, "unknown provider");
    if (dns.mode == "provider" && dns.provider == "nextdns"
        && (dns.nextDNSId.empty() || dns.nextDNSId.find_first_not_of("abcdefABCDEF0123456789") != std::string::npos))
        return ToJava(env, "A NextDNS configuration ID has only digits and the letters a to f.");
    if (dns.mode == "custom" && !summit::network::ValidDoHURL(dns.customURL))
        return ToJava(env, "Write the server's whole address, starting with https://.");
    std::lock_guard lock(gLock);
    gProfile.network.dns = dns;
    return ToJava(env, "");
}

// Gives a network session the profile's network settings (#484: secure DNS;
// core/NetworkSettings' EngineSettingsJSON) through the engine's
// webkit_summit_network_session_set_network_settings; the normal tabs' session
// is the profile's own ("processDefault"), whose choice the network process
// follows. nameServersJson: the network's name servers (Automatic mode).
// ctLogList: Certificate Transparency's log list file (#408), or "".
SUMMIT_JNI(jboolean, applyNetworkSettings)(JNIEnv* env, jclass, jlong session, jboolean isPrivate, jboolean forProcess, jstring nameServersJson,
    jstring ctLogList, jstring roots, jstring vpnZone)
{
    using SetNetworkSettings = void (*)(void*, const char*);
    static auto setNetworkSettings = [] {
        SetNetworkSettings found = nullptr;
        if (void* webkit = dlopen("libWPEWebKit-2.0.so", RTLD_NOW | RTLD_NOLOAD))
            found = reinterpret_cast<SetNetworkSettings>(dlsym(webkit, "webkit_summit_network_session_set_network_settings"));
        if (!found)
            __android_log_print(ANDROID_LOG_WARN, "Summit", "the engine has no network settings: secure DNS is off");
        return found;
    }();
    if (!setNetworkSettings || !session)
        return false;
    std::vector<std::string> servers;
    if (auto list = json::parse(ToString(env, nameServersJson), nullptr, false); list.is_array()) {
        for (const auto& server : list)
            if (server.is_string()) servers.push_back(server.get<std::string>());
    }
    std::string settings;
    std::string revocations;
    bool blendIn;
    {
        std::lock_guard lock(gLock);
        settings = summit::network::EngineSettingsJSON(gProfile.network, servers, isPrivate, false);
        revocations = (gProfilePath.parent_path() / "SafeBrowsing" / summit::revocations::kFile).string();
        blendIn = gProfile.fingerprintingBlendIn && summit::FingerprintingProtectionInForce(gProfile, isPrivate);
    }
    if (auto value = json::parse(settings, nullptr, false); value.is_object()) {
        if (forProcess) value["processDefault"] = true;
        if (blendIn) {
            value["blendIn"] = true;
            if (auto zone = ToString(env, vpnZone); !zone.empty())
                value["timeZone"] = zone;
        }
        value["ct"] = { { "logs", ToString(env, ctLogList) }, { "roots", ToString(env, roots) },
            { "revocations", revocations } };
        settings = value.dump();
    }
    setNetworkSettings(reinterpret_cast<void*>(session), settings.c_str());
    return true;
}

SUMMIT_JNI(jstring, exitTimeZone)(JNIEnv* env, jclass, jstring country, jdouble latitude, jdouble longitude)
{
    return ToJava(env, summit::network::ExitTimeZone(ToString(env, country), summit::network::ExitCoordinates { latitude, longitude }));
}

// Whether opening a downloaded file of this name runs, installs or opens it as
// a local page (core DownloadText, #436): asked before opening.
SUMMIT_JNI(jboolean, riskyToOpen)(JNIEnv* env, jclass, jstring name)
{
    return summit::RiskyToOpen(ToString(env, name));
}

SUMMIT_JNI(jstring, displayAddress)(JNIEnv* env, jclass, jstring url)
{
    return ToJava(env, summit::DisplayAddress(ToString(env, url)));
}

// The unfocused Android field already omits the scheme and path. Keep the
// port if it fits, then use the same host boundaries as the desktop (#1332).
SUMMIT_JNI(jstring, hostForRoom)(JNIEnv* env, jclass, jstring authority, jobject measure)
{
    const auto type = env->GetObjectClass(measure);
    const auto test = env->GetMethodID(type, "test", "(Ljava/lang/Object;)Z");
    env->DeleteLocalRef(type);
    if (!test) return nullptr;
    const auto fits = [&](std::string_view text) {
        auto candidate = ToJava(env, std::string(text));
        const bool result = env->CallBooleanMethod(measure, test, candidate);
        env->DeleteLocalRef(candidate);
        return env->ExceptionCheck() || result;
    };
    const auto name = ToString(env, authority);
    // Leave unbounded non-host text to Compose's middle ellipsis.
    if (name.size() > 1024 || fits(name)) return env->ExceptionCheck() ? nullptr : authority;
    constexpr std::string_view prefix = "https://";
    const auto end = summit::AddressHostEnd(std::string(prefix) + name);
    if (end <= prefix.size()) return authority;
    const auto host = std::string_view(name).substr(0, end - prefix.size());
    const auto shown = summit::HostForRoom(host, fits);
    return env->ExceptionCheck() ? nullptr : ToJava(env, shown);
}

SUMMIT_JNI(jstring, shortAddress)(JNIEnv* env, jclass, jstring url)
{
    return ToJava(env, summit::ShortAddress(ToString(env, url)));
}

// A site's saved answer for a permission (Profile::sitePermissions, the same
// list air/OS's Preferences › Site Permissions edits): "allow", "deny" or "".
SUMMIT_JNI(jstring, sitePermission)(JNIEnv* env, jclass, jstring permissionString, jstring originString)
{
    std::lock_guard lock(gLock);
    auto permission = gProfile.sitePermissions.find(ToString(env, permissionString));
    if (permission == gProfile.sitePermissions.end())
        return ToJava(env, "");
    auto entry = permission->second.find(ToString(env, originString));
    if (entry == permission->second.end())
        return ToJava(env, "");
    return ToJava(env, entry->second ? "allow" : "deny");
}

// Every saved answer, for Settings › Site Permissions (#485): [{"permission",
// "origin", "allowed", "until"}], as air/OS's Preferences list them.
SUMMIT_JNI(jstring, sitePermissions)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    json list = json::array();
    for (const auto& [permission, origins] : gProfile.sitePermissions)
        for (const auto& [origin, allowed] : origins)
            list.push_back({{"permission", permission}, {"origin", origin}, {"allowed", allowed},
                {"until", gProfile.SitePermissionUntil(permission, origin)}});
    // Sites that may open links in other apps (#815), with the rest.
    for (const auto& [scheme, origins] : gProfile.externalApplications)
        for (const auto& origin : origins)
            list.push_back({{"permission", "opens:" + scheme}, {"origin", origin}, {"allowed", true}, {"until", 0}});
    return ToJava(env, list.dump());
}

// Saves (or, with "", forgets) an answer. Returns false for permissions and
// origins the profile does not keep.
SUMMIT_JNI(jboolean, setSitePermission)(JNIEnv* env, jclass, jstring permission, jstring origin, jstring answer)
{
    std::lock_guard lock(gLock);
    std::string value = ToString(env, answer);
    std::optional<bool> allowed;
    if (value == "allow") allowed = true;
    else if (value == "deny") allowed = false;
    return gProfile.SetSitePermission(ToString(env, permission), ToString(env, origin), allowed);
}

// The shields (#319, #346): a site's choices, by registrable domain
// (CrossSiteCookieSite), as air/OS's shield panel shows them.
SUMMIT_JNI(jstring, shieldChoices)(JNIEnv* env, jclass, jstring originString)
{
    std::lock_guard lock(gLock);
    const auto url = ToString(env, originString);
    const std::string site = summit::CrossSiteCookieSite(url);
    if (site.empty())
        return ToJava(env, "{}");
    const auto choices = gProfile.ShieldChoices(site);
    const auto policy = gProfile.HardeningFor(url);
    // As "user-agent" and "web-fonts" changes take them: an index into siteChoices(), 0 or -1 the default (#639).
    const auto index = [](const std::vector<summit::SiteChoice>& list, const std::string& id, int none) {
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i].id == id) return int(i);
        return none;
    };
    const int agent = index(summit::SiteUserAgentChoices(), choices.shields.userAgent, 0);
    const int fonts = index(summit::WebFontChoices(), choices.shields.webFonts, -1);
    return ToJava(env, json({ { "site", site }, { "off", choices.shields.off || choices.shields.compatibility }, { "compatibility", choices.shields.compatibility },
        { "blocking", choices.shields.blocking },
        { "blockerOff", choices.blockerOff }, { "cookieNoticesShown", choices.shields.cookieNoticesShown },
        { "scriptsOff", choices.shields.scriptsOff }, { "httpsOnly", choices.shields.httpsOnly },
        { "hardened", choices.shields.hardened }, { "hardenedOff", choices.shields.hardenedOff },
        { "userAgent", agent }, { "webFonts", fonts }, { "reader", choices.shields.readerAlways },
        { "hardenedOn", policy.enabled }, { "hardenedDefault", policy.defaultOn }, { "unfamiliar", policy.unfamiliar } }).dump());
}

// The labels of a site's own user agents and web font choices (#639), and the web font choices' ids:
// {"userAgents": [], "webFonts": [], "webFontIds": []}.
SUMMIT_JNI(jstring, siteChoices)(JNIEnv* env, jclass)
{
    json agents = json::array(), fonts = json::array(), ids = json::array();
    for (const auto& choice : summit::SiteUserAgentChoices()) agents.push_back(choice.label);
    for (const auto& choice : summit::WebFontChoices()) {
        fonts.push_back(choice.label);
        ids.push_back(choice.id);
    }
    return ToJava(env, json({ { "userAgents", agents }, { "webFonts", fonts }, { "webFontIds", ids } }).dump());
}

// The user agent chosen for url's site (#639), or null for the window's.
SUMMIT_JNI(jstring, siteUserAgent)(JNIEnv* env, jclass, jstring url)
{
    std::lock_guard lock(gLock);
    const auto found = gProfile.siteShields.find(summit::CrossSiteCookieSite(ToString(env, url)));
    const char* agent = found == gProfile.siteShields.end() ? nullptr : summit::SiteUserAgent(found->second.UserAgentChoice());
    return agent ? ToJava(env, agent) : nullptr;
}

// A change from the shield panel (core ApplyShieldChange's permission and
// state: "shields" 0 down / -1 up, "content-blocker" 0/1/2/-1,
// "cookie-notices" 0 shown / -1 hidden, "forget"...). Saved in the profile;
// the answer is {"site", "policies": [[policy, state]]}: every policy of the
// site for the engine, -1 for those it has none of.
SUMMIT_JNI(jstring, changeShield)(JNIEnv* env, jclass, jstring originString, jstring permission, jint state)
{
    std::lock_guard lock(gLock);
    const std::string site = summit::CrossSiteCookieSite(ToString(env, originString));
    if (site.empty())
        return ToJava(env, "{}");
    auto choices = gProfile.ShieldChoices(site);
    if (!summit::ApplyShieldChange(choices, ToString(env, permission), state))
        return ToJava(env, "{}");
    gProfile.SetShieldChoices(site, choices);
    json policies = json::array();
    for (const auto& [policy, value] : summit::ShieldSitePolicies(choices))
        policies.push_back({ policy, value });
    return ToJava(env, json({ { "site", site }, { "policies", policies } }).dump());
}

// Page zoom (core/Zoom.h), kept for each site as on the desktops: 1 for the
// sites that have none.
SUMMIT_JNI(jdouble, pageZoom)(JNIEnv* env, jclass, jstring url)
{
    std::lock_guard lock(gLock);
    const auto zoom = gProfile.siteZoom.find(summit::ZoomKey(ToString(env, url)));
    return zoom != gProfile.siteZoom.end() ? zoom->second : 1;
}

SUMMIT_JNI(void, setPageZoom)(JNIEnv* env, jclass, jstring url, jdouble zoom)
{
    std::lock_guard lock(gLock);
    const auto key = summit::ZoomKey(ToString(env, url));
    if (key.empty()) return;
    if (summit::IsDefaultZoom(zoom)) gProfile.siteZoom.erase(key);
    else gProfile.siteZoom[key] = std::clamp(double(zoom), summit::kMinimumZoom, summit::kMaximumZoom);
    if (gOpen && gWritable) gProfileWriter.Schedule(gProfile, gProfilePath);
}

// The step above or below (direction 1 or -1).
SUMMIT_JNI(jdouble, nextZoom)(JNIEnv*, jclass, jdouble zoom, jint direction)
{
    return summit::NextZoomLevel(zoom, direction);
}

SUMMIT_JNI(jstring, zoomLabel)(JNIEnv* env, jclass, jdouble zoom)
{
    return ToJava(env, summit::ZoomLabel(zoom));
}

// The sites in Compatibility mode (#628), where no extension runs.
SUMMIT_JNI(jstring, compatibilitySites)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    return ToJava(env, json(gProfile.CompatibilitySites()).dump());
}

// Every site's choices for the engine at start: [[site, policy, state]].
SUMMIT_JNI(jstring, shieldPolicies)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    json result = json::array();
    for (const auto& site : gProfile.ShieldSites())
        for (const auto& [policy, value] : summit::ShieldSitePolicies(gProfile.ShieldChoices(site)))
            if (value >= 0)
                result.push_back({ site, policy, value });
    return ToJava(env, result.dump());
}

// The sites with choices of their own (Settings › Privacy lists them).
SUMMIT_JNI(jstring, shieldSites)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    return ToJava(env, json(gProfile.ShieldSites()).dump());
}

// The error page's text for a failed load, the same words air/OS's Summit
// uses (core/LoadError.h). kind: "host", "refused", "reset", "timeout",
// "offline", "secure" or anything else. Returns {"title", "explanation"}.
SUMMIT_JNI(jstring, describeLoadFailure)(JNIEnv* env, jclass, jstring kindString, jstring url, jstring description)
{
    std::string kind = ToString(env, kindString);
    summit::LoadFailure failure = summit::LoadFailure::Other;
    if (kind == "host") failure = summit::LoadFailure::HostNotFound;
    else if (kind == "proxy") failure = summit::LoadFailure::Proxy;
    else if (kind == "byproxy") failure = summit::LoadFailure::ByProxy;
    else if (kind == "refused") failure = summit::LoadFailure::Refused;
    else if (kind == "reset") failure = summit::LoadFailure::Reset;
    else if (kind == "timeout") failure = summit::LoadFailure::TimedOut;
    else if (kind == "offline") failure = summit::LoadFailure::Offline;
    else if (kind == "secure") failure = summit::LoadFailure::Secure;
    else if (kind == "onion") failure = summit::LoadFailure::Onion;
    else if (kind == "securedns") failure = summit::LoadFailure::SecureDNS;
    auto text = summit::DescribeLoadFailure(failure, ToString(env, url), ToString(env, description));
    json result = {{"title", text.title}, {"explanation", text.explanation}};
    return ToJava(env, result.dump());
}

// ---------------------------------------------------------------- extensions

namespace {

// The extension APIs' view of the profile (core/ExtensionBrowserData), as
// air/OS's SharedProfileStore: history changes are saved with the next save,
// bookmark changes at once.
class AndroidProfileStore final : public summit::ProfileStore {
public:
    void Read(const std::function<void(const summit::Profile&)>& function) const override
    {
        std::lock_guard lock(gLock);
        function(gProfile);
    }
    void Change(Kind kind, const std::function<bool(summit::Profile&)>& function) override
    {
        std::lock_guard lock(gLock);
        if (function(gProfile) && kind == Kind::Bookmarks && gOpen && gWritable)
            gProfileWriter.Schedule(gProfile, gProfilePath);
    }
    void ClearHistory() override
    {
        std::lock_guard lock(gLock);
        summit::android::ForgetSinceLastVisit(0);
        gProfile.ClearHistory();
        gOwnHistories->Clear([](auto& records) { records.ClearHistory(); });
        gOwnHistories->Flush();
        if (gOpen && gWritable) {
            gProfileWriter.Schedule(gProfile, gProfilePath);
            gProfileWriter.Flush();
            summit::Profile::ScrubBackups(gProfilePath, [](summit::Profile& profile) { profile.ClearHistory(); });
        }
    }
};

summit::BookmarkChangeReporter gBookmarkReporter;

json BookmarkEventsJSON()
{
    std::lock_guard lock(gLock);
    json events = json::array();
    for (const auto& event : gBookmarkReporter.Changes(gProfile.bookmarks))
        events.push_back({{"event", event.kind}, {"id", std::to_string(event.id)}, {"json", event.info.dump()}});
    return events;
}

} // namespace

// An extension's chrome.history or chrome.bookmarks call (kind "history" or
// "bookmarks"): {"status": "B_OK"..., "data": JSON text, "error",
// "historyEvents": [{"event", "json"}], "bookmarkEvents": [{"event", "id", "json"}]}.
SUMMIT_JNI(jstring, browserData)(JNIEnv* env, jclass, jstring kind, jstring method, jstring arguments)
{
    AndroidProfileStore store;
    const std::string which = ToString(env, kind);
    const auto answer = which == "history"
        ? summit::ExtensionHistoryCommand(store, ToString(env, method), ToString(env, arguments))
        : which == "bookmarks" ? summit::ExtensionBookmarksCommand(store, ToString(env, method), ToString(env, arguments))
        : summit::BrowserDataAnswer::Failure(summit::BrowserDataAnswer::Status::NotSupported);
    const char* status = answer.status == summit::BrowserDataAnswer::Status::Ok ? "B_OK"
        : answer.status == summit::BrowserDataAnswer::Status::BadValue ? "B_BAD_VALUE" : "B_NOT_SUPPORTED";
    json history = json::array();
    for (const auto& [event, info] : answer.historyEvents)
        history.push_back({{"event", event}, {"json", info}});
    json result = {{"status", status}, {"data", answer.data}, {"error", answer.error}, {"historyEvents", history},
        {"bookmarkEvents", answer.bookmarksChanged ? BookmarkEventsJSON() : json::array()}};
    return ToJava(env, result.dump());
}

// The bookmark events since the last call (bookmarks the browser itself
// changed), as browserData's "bookmarkEvents". The first call reports none.
SUMMIT_JNI(jstring, bookmarkChanges)(JNIEnv* env, jclass)
{
    return ToJava(env, BookmarkEventsJSON().dump());
}

// chrome.history's HistoryItem for a page in the history (for
// history.onVisited after a visit), or "" when it is not there.
SUMMIT_JNI(jstring, historyItem)(JNIEnv* env, jclass, jstring url)
{
    std::lock_guard lock(gLock);
    const std::string address = ToString(env, url);
    for (const auto& page : gProfile.history) {
        if (page.url == address)
            return ToJava(env, summit::HistoryItemJSON(page).dump());
    }
    return ToJava(env, "");
}

// browser.search (core/ExtensionBrowserData): {"status", "data", "error", "url", "disposition"}.
SUMMIT_JNI(jstring, extensionSearch)(JNIEnv* env, jclass, jstring method, jstring arguments)
{
    std::lock_guard lock(gLock);
    const auto search = summit::ExtensionSearchCommand(ToString(env, method), ToString(env, arguments));
    const char* status = search.answer.status == summit::BrowserDataAnswer::Status::Ok ? "B_OK"
        : search.answer.status == summit::BrowserDataAnswer::Status::BadValue ? "B_BAD_VALUE" : "B_NOT_SUPPORTED";
    json result = {{"status", status}, {"data", search.answer.data}, {"error", search.answer.error}, {"url", search.url},
        {"disposition", search.disposition}};
    return ToJava(env, result.dump());
}

// i18n.detectLanguage's answer (JSON).
SUMMIT_JNI(jstring, detectLanguage)(JNIEnv* env, jclass, jstring text)
{
    return ToJava(env, summit::ExtensionDetectLanguageAnswer(ToString(env, text)));
}

// Fingerprinting protection (#322, #323, #350), as air/OS's Preferences ›
// Privacy and shield panel keep it. The engine's choices for the profile
// (core/Fingerprinting SitePolicies): [[site, value]], "*" first.
SUMMIT_JNI(jstring, fingerprintingPolicies)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    json result = json::array();
    for (const auto& [site, value] : summit::fingerprinting::SitePolicies(gProfile))
        result.push_back({ site, value });
    return ToJava(env, result.dump());
}

// The person turned it off (or on again) for url's site: saved in the
// profile. {"site", "value"} (the engine's value for the site: 0 off, -1
// the default), {} when url has no site.
SUMMIT_JNI(jstring, setFingerprintingSiteOff)(JNIEnv* env, jclass, jstring url, jboolean off)
{
    std::lock_guard lock(gLock);
    const auto [site, value] = summit::fingerprinting::SetSiteOff(gProfile, ToString(env, url), off);
    return ToJava(env, site.empty() ? "{}" : json({ { "site", site }, { "value", value } }).dump());
}

// The sites the person turned it off for (Settings › Privacy lists them).
SUMMIT_JNI(jstring, fingerprintingSitesOff)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    return ToJava(env, json(gProfile.fingerprintingOff).dump());
}
