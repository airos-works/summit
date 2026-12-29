// Summit for Linux: a private window's download while it runs
// (PrivateDownload.h).
#include "common/PrivateDownload.h"
#include "core/DownloadPlace.h"

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <random>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>
#include <vector>

namespace summit::desktop {

namespace {

constexpr char kPrefix[] = ".summit-private-";
constexpr char kFile[] = "download";
constexpr char kPiece[] = "download.wkdownload";

// The folder, open and locked by this process; -1 if another one holds it
// (or locks do not work there) or it is not a folder of this user's.
int Lock(const std::filesystem::path& folder)
{
    const int fd = open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return -1;
    struct stat info;
    if (fstat(fd, &info) || info.st_uid != geteuid() || flock(fd, LOCK_EX | LOCK_NB)) {
        close(fd);
        return -1;
    }
    return fd;
}

// Only what Summit put there: a folder with anything else in it stays.
void Remove(const std::filesystem::path& folder, int lock)
{
    unlinkat(lock, kFile, 0);
    unlinkat(lock, kPiece, 0);
    rmdir(folder.c_str());
}

} // namespace

std::filesystem::path NumberedFile(const std::filesystem::path& target, int number)
{
    constexpr size_t available = 255 - std::string_view(".wkdownload").size();
    return target.parent_path() / downloads::FitFileName(target.filename().string(), available, number);
}

PrivateDownload::PrivateDownload(std::filesystem::path folder, int lock)
    : fFolder(std::move(folder))
    , fLock(lock)
{
}

PrivateDownload::~PrivateDownload()
{
    Remove(fFolder, fLock);
    close(fLock);
}

std::unique_ptr<PrivateDownload> PrivateDownload::Create(const std::filesystem::path& folder)
{
    std::random_device random;
    for (int tries = 0; tries < 8; ++tries) {
        char name[sizeof(kPrefix) + 16];
        std::snprintf(name, sizeof(name), "%s%08x%08x", kPrefix, static_cast<unsigned>(random()), static_cast<unsigned>(random()));
        auto path = folder / name;
        if (mkdir(path.c_str(), 0700)) {
            if (errno == EEXIST)
                continue;
            return nullptr;
        }
        const int lock = Lock(path);
        if (lock < 0) {
            // Locks do not work here, or a Summit that starts just now took
            // it for a leftover.
            rmdir(path.c_str());
            continue;
        }
        // That one may have removed it before it was locked.
        struct stat held, there;
        if (!fstat(lock, &held) && !lstat(path.c_str(), &there) && held.st_ino == there.st_ino && held.st_dev == there.st_dev)
            return std::unique_ptr<PrivateDownload>(new PrivateDownload(std::move(path), lock));
        close(lock);
    }
    return nullptr;
}

std::filesystem::path PrivateDownload::FolderFor(const std::filesystem::path& target, const std::filesystem::path& downloads)
{
    const auto own = target.parent_path();
    struct stat there, here;
    return !stat(own.c_str(), &there) && !stat(downloads.c_str(), &here) && there.st_dev == here.st_dev ? downloads : own;
}

std::filesystem::path PrivateDownload::file() const
{
    return fFolder / kFile;
}

std::filesystem::path PrivateDownload::keep(const std::filesystem::path& target, bool overwrite, std::string& error)
{
    const auto from = file();
    for (int number = 1; number < 1000; ++number) {
        const auto to = overwrite ? target : NumberedFile(target, number);
        int failed = 0;
        if (overwrite)
            failed = rename(from.c_str(), to.c_str()) ? errno : 0;
        else if (renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE)) {
            failed = errno;
            if (failed == EINVAL || failed == ENOSYS) {
                // This file system cannot do it in one step.
                struct stat info;
                failed = !lstat(to.c_str(), &info) ? EEXIST : rename(from.c_str(), to.c_str()) ? errno : 0;
            }
        }
        if (failed == EEXIST && !overwrite)
            continue;
        if (failed == EXDEV) {
            // The same device, mounted twice.
            std::error_code copied;
            std::filesystem::copy_file(from, to, overwrite ? std::filesystem::copy_options::overwrite_existing : std::filesystem::copy_options::none, copied);
            if (copied == std::errc::file_exists)
                continue;
            failed = copied ? copied.value() : 0;
        }
        if (failed) {
            error = std::strerror(failed);
            return {};
        }
        // The engine sets it on the name it knows, before this or not at all.
        removexattr(to.c_str(), "user.xdg.origin.url");
        return to;
    }
    error = std::strerror(EEXIST);
    return {};
}

std::unique_ptr<PrivateDownload> PrivateDownload::Copy(const std::filesystem::path& from, const std::filesystem::path& folder,
    const std::atomic<bool>& stop, std::string& error)
{
    // One of a Summit that ended while it copied there.
    RemoveLeftovers(folder);
    errno = 0;
    auto copy = Create(folder);
    if (!copy) {
        error = std::strerror(errno ? errno : EACCES);
        return nullptr;
    }
    const int source = open(from.c_str(), O_RDONLY | O_CLOEXEC);
    const int target = source < 0 ? -1 : open(copy->file().c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    int failed = target < 0 ? errno : 0;
    struct stat info;
    if (!failed && !fstat(source, &info))
        (void)!fchmod(target, info.st_mode & 0777); // (a USB stick's file system may have no rights)
    std::vector<char> part(1 << 20);
    while (!failed && !stop) {
        const auto size = read(source, part.data(), part.size());
        if (size < 0 && errno == EINTR)
            continue;
        if (size <= 0) {
            failed = size < 0 ? errno : 0;
            break;
        }
        for (ssize_t done = 0; !failed && done < size;) {
            const auto count = write(target, part.data() + done, static_cast<size_t>(size - done));
            if (count > 0)
                done += count;
            else if (count < 0 && errno != EINTR)
                failed = errno;
        }
    }
    // The first copy goes only when this one is on the disk; a network folder
    // says as late as this that it is full.
    if (!failed && !stop && fsync(target) && errno != EINVAL && errno != ENOTSUP)
        failed = errno;
    if (target >= 0 && close(target) && !failed)
        failed = errno;
    if (source >= 0)
        close(source);
    if (!failed && !stop)
        return copy;
    if (failed)
        error = std::strerror(failed);
    return nullptr;
}

void PrivateDownload::RemoveLeftovers(const std::filesystem::path& folder)
{
    std::error_code error;
    std::vector<std::filesystem::path> found;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        if (!it->path().filename().native().rfind(kPrefix, 0))
            found.push_back(it->path());
    }
    for (const auto& path : found) {
        const int lock = Lock(path);
        if (lock < 0)
            continue;
        Remove(path, lock);
        close(lock);
    }
}

} // namespace summit::desktop
