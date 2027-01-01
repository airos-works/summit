// Bookmarks written to and read from a file (#823, core/BookmarkIO.h).
// Kotlin: works.airos.summit.browser.BookmarkFilesNative.
#include "core/BookmarkIO.h"
#include "core/BrowserImport.h"
#include "core/PlaceLinks.h"
#include "core/Profile.h"

#include <jni.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>

using nlohmann::json;

// SummitCoreJni.cpp's profile, and its lock.
extern std::mutex gLock;
extern summit::Profile gProfile;

namespace {

std::string ToString(JNIEnv* env, jbyteArray value)
{
    std::string text(value ? env->GetArrayLength(value) : 0, '\0');
    if (!text.empty())
        env->GetByteArrayRegion(value, 0, static_cast<jsize>(text.size()), reinterpret_cast<jbyte*>(text.data()));
    return text;
}

jbyteArray ToBytes(JNIEnv* env, const std::string& text)
{
    jbyteArray bytes = env->NewByteArray(static_cast<jsize>(text.size()));
    if (bytes)
        env->SetByteArrayRegion(bytes, 0, static_cast<jsize>(text.size()), reinterpret_cast<const jbyte*>(text.data()));
    return bytes;
}

// [{"url", "title", "name"}]
std::vector<summit::PageRecord> Tabs(const json& list)
{
    std::vector<summit::PageRecord> tabs;
    if (list.is_array())
        for (const auto& tab : list) {
            if (!tab.is_object()) continue;
            tabs.push_back({ tab.value("url", ""), tab.value("title", "") });
            tabs.back().tabName = tab.value("name", "");
        }
    return tabs;
}

} // namespace

#define BOOKMARK_FILES_JNI(ret, name) \
    extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_BookmarkFilesNative_##name

// Every bookmark as the page all browsers import.
BOOKMARK_FILES_JNI(jbyteArray, write)(JNIEnv* env, jclass)
{
    summit::Bookmarks bookmarks;
    {
        std::lock_guard lock(gLock);
        bookmarks = gProfile.bookmarks;
    }
    const auto html = summit::WriteNetscapeBookmarks(bookmarks);
    return ToBytes(env, html);
}

BOOKMARK_FILES_JNI(jint, count)(JNIEnv*, jclass)
{
    std::lock_guard lock(gLock);
    return static_cast<jint>(gProfile.bookmarks.Count());
}

// {"text": what came in or why nothing did, "changed": the profile has to be saved}.
BOOKMARK_FILES_JNI(jstring, read)(JNIEnv* env, jclass, jbyteArray path)
{
    summit::BookmarkImportOptions options;
    options.history = false;
    summit::ImportedBookmarks imported;
    std::string text;
    bool changed = false;
    if (summit::ReadImport(std::filesystem::path(ToString(env, path)), options, imported, text)) {
        std::lock_guard lock(gLock);
        text = summit::importing::StoreBookmarks(gProfile, imported, changed);
    }
    // ASCII only: NewStringUTF takes modified UTF-8.
    return env->NewStringUTF(
        json {{"text", text}, {"changed", changed}}.dump(-1, ' ', true, json::error_handler_t::replace).c_str());
}

// Copy Links (#1363): {"space", "folder", "pins": whether those pins are meant, "tabs", "name": a folder around the tabs}.
BOOKMARK_FILES_JNI(jbyteArray, links)(JNIEnv* env, jclass, jbyteArray request)
{
    const auto what = json::parse(ToString(env, request), nullptr, false);
    if (!what.is_object()) return ToBytes(env, "");
    std::vector<summit::BookmarkNode> nodes;
    if (what.value("pins", false)) {
        std::lock_guard lock(gLock);
        nodes = summit::PinLinks(gProfile, what.value("space", ""), what.value("folder", ""));
    }
    if (const auto tabs = what.find("tabs"); tabs != what.end())
        for (auto& node : summit::TabLinks(Tabs(*tabs), what.value("name", ""))) nodes.push_back(std::move(node));
    return ToBytes(env, summit::LinksMarkdown(nodes));
}

// Export Spaces. tabs: {space: the open ones that are no pins}. The first byte is 1 when a locked space was left out.
BOOKMARK_FILES_JNI(jbyteArray, writeSpaces)(JNIEnv* env, jclass, jbyteArray tabs)
{
    std::map<std::string, std::vector<summit::PageRecord>> open;
    if (const auto list = json::parse(ToString(env, tabs), nullptr, false); list.is_object())
        for (const auto& [space, pages] : list.items()) open[space] = Tabs(pages);
    bool locked = false;
    std::lock_guard lock(gLock);
    auto file = summit::SpacesFile(gProfile, open, &locked);
    return ToBytes(env, std::string(1, locked ? '\1' : '\0') + file);
}

// Open All: {"pins": the ids, "ask": there are many}.
BOOKMARK_FILES_JNI(jstring, pinsIn)(JNIEnv* env, jclass, jstring folder)
{
    const char* text = env->GetStringUTFChars(folder, nullptr);
    const std::string id = text ? text : "";
    if (text) env->ReleaseStringUTFChars(folder, text);
    auto pins = json::array();
    std::lock_guard lock(gLock);
    for (const auto& pin : summit::PinsIn(gProfile, id)) pins.push_back(pin.id);
    const bool ask = pins.size() > summit::kOpenAllAsks;
    return env->NewStringUTF(json {{"pins", pins}, {"ask", ask}}.dump(-1, ' ', true, json::error_handler_t::replace).c_str());
}
