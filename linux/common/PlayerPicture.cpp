// Summit for Linux: the picture in the desktop's player. docs/linux.md.
#include "PlayerPicture.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace summit::desktop {

namespace {

constexpr const char* kKey = "summit-player-picture";
constexpr const char* kPrefix = "summit-player-";
constexpr gsize kLargest = 4 * 1024 * 1024;

struct Picture {
    uint64_t owner = 0;
    std::string path;

    void drop()
    {
        if (!path.empty())
            g_unlink(path.c_str());
        path.clear();
    }
};

std::vector<Picture*>& Pictures()
{
    static std::vector<Picture*> pictures;
    return pictures;
}

// This Summit's folder, locked for as long as it runs: another one's sweep
// leaves a locked folder alone.
struct Folder {
    std::string path;
    int lock = -1;
};

Folder& Own()
{
    static Folder folder;
    return folder;
}

bool Lock(const std::string& path, int& lock)
{
    lock = open(path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (lock < 0)
        return false;
    // The name may be gone, or another folder's, by the time it is locked.
    struct stat held, named;
    if (!flock(lock, LOCK_EX | LOCK_NB) && !fstat(lock, &held) && !lstat(path.c_str(), &named)
        && held.st_uid == getuid() && held.st_dev == named.st_dev && held.st_ino == named.st_ino)
        return true;
    close(lock);
    lock = -1;
    return false;
}

const std::string& OwnFolder()
{
    auto& folder = Own();
    // Taken away with the runtime folder, or never made.
    if (folder.lock >= 0 && g_file_test(folder.path.c_str(), G_FILE_TEST_IS_DIR))
        return folder.path;
    if (folder.lock >= 0)
        close(std::exchange(folder.lock, -1));
    folder.path.clear();
    for (int i = 0; i < 3; ++i) {
        // For the user alone (0700).
        g_autofree char* made = g_build_filename(g_get_user_runtime_dir(), (std::string(kPrefix) + "XXXXXX").c_str(), nullptr);
        if (!g_mkdtemp(made))
            break;
        if (Lock(made, folder.lock)) {
            folder.path = made;
            break;
        }
    }
    return folder.path;
}

// The engine makes a PNG of at most 512 pixels a side. The process it comes
// from shows websites, so what it sends is looked at first.
bool IsPicture(const guint8* data, gsize size)
{
    static constexpr guint8 start[] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0, 0, 0, 13, 'I', 'H', 'D', 'R' };
    if (!data || size < 33 || size > kLargest || memcmp(data, start, sizeof(start)))
        return false;
    const auto number = [&](gsize at) { return guint32(data[at]) << 24 | guint32(data[at + 1]) << 16 | guint32(data[at + 2]) << 8 | data[at + 3]; };
    return number(16) >= 1 && number(16) <= 512 && number(20) >= 1 && number(20) <= 512;
}

// The name says nothing of the site, and is new for each picture: a desktop
// that keeps pictures by their name shows the right one.
std::string Write(const guint8* data, gsize size)
{
    const auto& folder = OwnFolder();
    if (folder.empty())
        return { };
    g_autofree char* id = g_uuid_string_random();
    const std::string path = folder + '/' + id + ".png";
    const int file = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (file < 0)
        return { };
    bool good = true;
    for (gsize done = 0; good && done < size;) {
        const auto count = write(file, data + done, size - done);
        if (count > 0)
            done += count;
        else if (count == 0 || errno != EINTR)
            good = false;
    }
    if (close(file) || !good) {
        g_unlink(path.c_str());
        return { };
    }
    return path;
}

gboolean Received(WebKitWebView* view, WebKitUserMessage* message, Picture* picture)
{
    if (g_strcmp0(webkit_user_message_get_name(message), kKey))
        return FALSE;
    GVariant* parameters = webkit_user_message_get_parameters(message);
    std::string address;
    if (parameters && g_variant_is_of_type(parameters, G_VARIANT_TYPE("(tay)"))) {
        guint64 owner = 0;
        g_autoptr(GVariant) bytes = nullptr;
        g_variant_get(parameters, "(t@ay)", &owner, &bytes);
        gsize size = 0;
        const auto* data = static_cast<const guint8*>(g_variant_get_fixed_array(bytes, &size, 1));
        // What stopped playing takes only its own picture away.
        if (size || owner == picture->owner)
            picture->drop();
        if (IsPicture(data, size) && !webkit_network_session_is_ephemeral(webkit_web_view_get_network_session(view))) {
            picture->owner = owner;
            picture->path = Write(data, size);
            g_autofree char* uri = picture->path.empty() ? nullptr : g_filename_to_uri(picture->path.c_str(), nullptr, nullptr);
            address = uri ? uri : "";
        }
    }
    webkit_user_message_send_reply(message, webkit_user_message_new(kKey, g_variant_new_string(address.c_str())));
    return TRUE;
}

} // namespace

void SweepPlayerPictures()
{
    const std::string runtime = g_get_user_runtime_dir();
    std::vector<std::string> folders;
    if (g_autoptr(GDir) dir = g_dir_open(runtime.c_str(), 0, nullptr))
        while (const char* name = g_dir_read_name(dir))
            if (g_str_has_prefix(name, kPrefix))
                folders.push_back(runtime + '/' + name);
    for (const auto& folder : folders) {
        int lock = -1;
        if (folder == Own().path || !Lock(folder, lock))
            continue;
        if (g_autoptr(GDir) dir = g_dir_open(folder.c_str(), 0, nullptr))
            while (const char* name = g_dir_read_name(dir))
                g_unlink((folder + '/' + name).c_str());
        g_rmdir(folder.c_str());
        close(lock);
    }
}

void WatchPlayerPicture(WebKitWebView* view)
{
    if (!view || g_object_get_data(G_OBJECT(view), kKey))
        return;
    auto* picture = new Picture;
    Pictures().push_back(picture);
    g_object_set_data_full(G_OBJECT(view), kKey, picture, [](gpointer data) {
        auto* picture = static_cast<Picture*>(data);
        picture->drop();
        std::erase(Pictures(), picture);
        delete picture;
    });
    g_signal_connect(view, "user-message-received", G_CALLBACK(Received), picture);
    g_signal_connect(view, "web-process-terminated", G_CALLBACK(+[](WebKitWebView*, WebKitWebProcessTerminationReason, Picture* picture) { picture->drop(); }), picture);
    g_signal_connect(view, "load-changed", G_CALLBACK(+[](WebKitWebView*, WebKitLoadEvent event, Picture* picture) {
        if (event == WEBKIT_LOAD_COMMITTED)
            picture->drop();
    }), picture);
}

void DropPlayerPictures()
{
    for (auto* picture : Pictures())
        picture->drop();
    auto& folder = Own();
    if (folder.lock < 0)
        return;
    g_rmdir(folder.path.c_str());
    close(std::exchange(folder.lock, -1));
    folder.path.clear();
}

} // namespace summit::desktop
