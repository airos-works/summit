// Bookmarks written to and read from a file (#823, core/BookmarkIO.h).
// Kotlin: works.airos.summit.browser.BookmarkFilesNative.
#include "core/BookmarkIO.h"
#include "core/BrowserImport.h"
#include "core/Profile.h"

#include <jni.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <mutex>
#include <string>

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
    jbyteArray bytes = env->NewByteArray(static_cast<jsize>(html.size()));
    if (bytes)
        env->SetByteArrayRegion(bytes, 0, static_cast<jsize>(html.size()), reinterpret_cast<const jbyte*>(html.data()));
    return bytes;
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
