// Editing bookmarks and their folders (#941, core/Bookmarks.h).
// Kotlin: works.airos.summit.browser.BookmarkEditNative.
#include "core/Bookmarks.h"
#include "core/Profile.h"

#include <jni.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <ctime>
#include <mutex>
#include <optional>
#include <string>

using nlohmann::json;

// SummitCoreJni.cpp's profile, and its lock.
extern std::mutex gLock;
extern summit::Profile gProfile;

namespace {

// What Remove took, for Undo: the node with all in it, and where it was.
struct Removed {
    summit::BookmarkNode node;
    int64_t folder;
    size_t index;
};
std::optional<Removed> gRemoved;

std::string ToString(JNIEnv* env, jstring value)
{
    const char* chars = value ? env->GetStringUTFChars(value, nullptr) : nullptr;
    std::string result(chars ? chars : "");
    if (chars)
        env->ReleaseStringUTFChars(value, chars);
    return result;
}

summit::BookmarkNode* FindFolder(summit::BookmarkNode& node, int64_t id)
{
    if (node.id == id)
        return node.folder ? &node : nullptr;
    for (auto& child : node.children)
        if (child.folder)
            if (auto* found = FindFolder(child, id))
                return found;
    return nullptr;
}

} // namespace

#define BOOKMARK_EDIT_JNI(ret, name) \
    extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_BookmarkEditNative_##name

// The folders to choose from: [{"id", "depth", "title"}]; without one and what is in it.
BOOKMARK_EDIT_JNI(jstring, folders)(JNIEnv* env, jclass, jlong except)
{
    json list = json::array();
    {
        std::lock_guard lock(gLock);
        for (const auto& folder : gProfile.bookmarks.Folders(except))
            list.push_back({ { "id", folder.id }, { "depth", folder.depth }, { "title", folder.title } });
    }
    return env->NewStringUTF(list.dump(-1, ' ', true, json::error_handler_t::replace).c_str());
}

// The first bookmark of an address (0: none), and the folder of a node.
BOOKMARK_EDIT_JNI(jlong, find)(JNIEnv* env, jclass, jstring url)
{
    std::lock_guard lock(gLock);
    const auto* node = gProfile.bookmarks.FindURL(ToString(env, url));
    return node ? node->id : 0;
}

BOOKMARK_EDIT_JNI(jlong, folderOf)(JNIEnv*, jclass, jlong id)
{
    std::lock_guard lock(gLock);
    const auto* folder = gProfile.bookmarks.Parent(id);
    return folder ? folder->id : 0;
}

BOOKMARK_EDIT_JNI(jlong, addFolder)(JNIEnv* env, jclass, jlong parent, jstring title)
{
    std::lock_guard lock(gLock);
    return gProfile.bookmarks.AddFolder(parent, ToString(env, title), summit::kBookmarkEnd, std::time(nullptr));
}

// The new name, address (of a bookmark) and folder of a node. False, and
// nothing changed, for an address that cannot be kept.
BOOKMARK_EDIT_JNI(jboolean, change)(JNIEnv* env, jclass, jlong id, jstring title, jstring address, jlong folder)
{
    std::lock_guard lock(gLock);
    auto& bookmarks = gProfile.bookmarks;
    const auto* node = bookmarks.Find(id);
    if (!node)
        return false;
    std::string url;
    if (!node->folder) {
        url = summit::NormalizeBookmarkAddress(ToString(env, address));
        if (!summit::IsBookmarkableURL(url))
            return false;
    }
    bookmarks.Edit(id, ToString(env, title), url);
    const auto* parent = bookmarks.Parent(id);
    if (parent && parent->id != folder)
        bookmarks.Move(id, folder, summit::kBookmarkEnd);
    return true;
}

// One place up (-1) or down (1) in its folder, past any separator.
BOOKMARK_EDIT_JNI(jboolean, step)(JNIEnv*, jclass, jlong id, jint direction)
{
    std::lock_guard lock(gLock);
    size_t index = 0;
    const auto* folder = gProfile.bookmarks.Parent(id, &index);
    if (!folder)
        return false;
    const auto& children = folder->children;
    auto place = static_cast<int64_t>(index) + direction;
    while (place >= 0 && place < static_cast<int64_t>(children.size()) && children[place].separator)
        place += direction;
    if (place < 0 || place >= static_cast<int64_t>(children.size()))
        return false;
    const size_t before = static_cast<size_t>(direction > 0 ? place + 1 : place);
    return gProfile.bookmarks.Move(id, folder->id, before >= children.size() ? summit::kBookmarkEnd : before);
}

// Removes a bookmark, or a folder with all in it, and keeps it for undo().
BOOKMARK_EDIT_JNI(jboolean, remove)(JNIEnv*, jclass, jlong id)
{
    std::lock_guard lock(gLock);
    size_t index = 0;
    const auto* folder = gProfile.bookmarks.Parent(id, &index);
    if (!folder)
        return false;
    Removed removed { folder->children[index], folder->id, index };
    if (!gProfile.bookmarks.Remove(id))
        return false;
    gRemoved = std::move(removed);
    return true;
}

// Puts it back where it was, with the same numbers, tags and keywords; at the
// end of Other Bookmarks when its folder went meanwhile.
BOOKMARK_EDIT_JNI(jboolean, undo)(JNIEnv*, jclass)
{
    std::lock_guard lock(gLock);
    if (!gRemoved)
        return false;
    auto removed = std::move(*gRemoved);
    gRemoved.reset();
    auto bar = gProfile.bookmarks.Bar(), other = gProfile.bookmarks.Other();
    auto* folder = FindFolder(bar, removed.folder);
    if (!folder)
        folder = FindFolder(other, removed.folder);
    if (!folder) {
        folder = &other;
        removed.index = other.children.size();
    }
    const auto place = std::min(removed.index, folder->children.size());
    folder->children.insert(folder->children.begin() + static_cast<ptrdiff_t>(place), std::move(removed.node));
    gProfile.bookmarks.Assign(std::move(bar), std::move(other), gProfile.bookmarks.NextID());
    return true;
}
