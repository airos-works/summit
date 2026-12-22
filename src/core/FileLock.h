#pragma once
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <fcntl.h>
#ifdef _WIN32
#include <io.h>
#include <sys/stat.h>
#include <windows.h>
#else
#include <sys/file.h>
#include <unistd.h>
#endif

// A file of the profile that several copies of Summit share, by descriptor,
// with errno's codes on every system.
namespace summit::file {
// For reading and writing, created for this user only; not inherited by the
// processes Summit starts, which would keep it open (and locked). -1 on failure.
inline int Open(const std::filesystem::path& path, bool empty = false)
{
#ifdef _WIN32
    return ::_wopen(path.c_str(), _O_RDWR | _O_CREAT | _O_BINARY | _O_NOINHERIT | (empty ? _O_TRUNC : 0), _S_IREAD | _S_IWRITE);
#else
    return ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | (empty ? O_TRUNC : 0), 0600);
#endif
}

inline void Close(int descriptor)
{
#ifdef _WIN32
    ::_close(descriptor);
#else
    ::close(descriptor);
#endif
}

// The lock ends with the descriptor, or the process. 0, or why not: EWOULDBLOCK
// when another has it (and wait is false).
inline int Lock(int descriptor, bool wait)
{
#ifdef _WIN32
    // Of a byte far behind the contents: Windows does not let others read a
    // locked range, and they read who holds the lock.
    OVERLAPPED range {};
    range.OffsetHigh = 0x40000000;
    const DWORD flags = LOCKFILE_EXCLUSIVE_LOCK | (wait ? 0 : LOCKFILE_FAIL_IMMEDIATELY);
    if (LockFileEx(reinterpret_cast<HANDLE>(::_get_osfhandle(descriptor)), flags, 0, 1, 0, &range)) return 0;
    const DWORD error = GetLastError();
    return error == ERROR_LOCK_VIOLATION || error == ERROR_IO_PENDING ? EWOULDBLOCK : EINVAL;
#else
    while (::flock(descriptor, LOCK_EX | (wait ? 0 : LOCK_NB)) != 0) {
        if (errno == EINTR) continue;
        return errno == EAGAIN ? EWOULDBLOCK : errno;
    }
    return 0;
#endif
}

// The contents, up to maximum bytes.
inline std::string Read(int descriptor, size_t maximum)
{
    std::string text(maximum, '\0');
#ifdef _WIN32
    ::_lseeki64(descriptor, 0, SEEK_SET);
    const auto size = ::_read(descriptor, text.data(), static_cast<unsigned>(maximum));
#else
    const auto size = ::pread(descriptor, text.data(), maximum, 0);
#endif
    text.resize(size > 0 ? static_cast<size_t>(size) : 0);
    return text;
}

// These bytes become the whole contents.
inline bool Write(int descriptor, std::string_view text)
{
#ifdef _WIN32
    if (const auto error = ::_chsize_s(descriptor, 0)) {
        errno = error;
        return false;
    }
    ::_lseeki64(descriptor, 0, SEEK_SET);
    return ::_write(descriptor, text.data(), static_cast<unsigned>(text.size())) == static_cast<int>(text.size());
#else
    return ::ftruncate(descriptor, 0) == 0 && ::pwrite(descriptor, text.data(), text.size(), 0) == static_cast<ssize_t>(text.size());
#endif
}

// Onto the disk, not only to the system.
inline bool Flush(int descriptor)
{
#ifdef _WIN32
    return ::_commit(descriptor) == 0;
#else
    return ::fsync(descriptor) == 0;
#endif
}
}
