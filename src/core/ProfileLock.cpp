#include "ProfileLock.h"
#include "FileLock.h"
#include <cstdlib>
#include <cstring>

namespace summit {
ProfileLock::Result ProfileLock::Take(const std::filesystem::path& directory, int64_t team, int64_t& holder, std::string& error)
{
    Release();
    holder = 0;
    error.clear();
    const int descriptor = file::Open(directory / "lock");
    if (descriptor < 0) {
        error = std::strerror(errno);
        return Result::Unsupported;
    }
    if (const int failure = file::Lock(descriptor, false)) {
        if (failure == EWOULDBLOCK) holder = std::strtoll(file::Read(descriptor, 31).c_str(), nullptr, 10);
        file::Close(descriptor);
        if (failure == EWOULDBLOCK) return Result::Held;
        error = std::strerror(failure);
        return Result::Unsupported;
    }
    if (!file::Write(descriptor, std::to_string(team) + "\n")) {
        // Locked all the same; only a second copy's hand-over needs the team.
        error = std::strerror(errno);
    }
    fDescriptor = descriptor;
    return Result::Taken;
}

void ProfileLock::Release()
{
    if (fDescriptor < 0) return;
    // Closing drops the lock; the file stays, naming nobody.
    file::Write(fDescriptor, {});
    file::Close(fDescriptor);
    fDescriptor = -1;
}
}
