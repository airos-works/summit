// A reused descriptor number can retain FD_CLOEXEC on Haiku R1/beta6 (#881).
#include "TestPosix.h"
#include "HaikuProcess.h"

#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv)
{
    // WebKit starts a child with a process identifier and a connection.
    if (argc == 3)
        return write(std::atoi(argv[2]), "x", 1) == 1 ? 0 : 1;

    if (argc == 1) {
        int ends[2];
        if (pipe(ends) < 0)
            return 2;
        // Mark a range so the loader can reuse a few slots during exec.
        // Only the original ends of the pipe should survive.
        for (int i = 0; i < 16; ++i) {
            int fd = fcntl(ends[1], F_DUPFD, 4);
            if (fd < 0 || fcntl(fd, F_SETFD, FD_CLOEXEC) < 0)
                return 3;
        }
        auto reader = std::to_string(ends[0]);
        auto writer = std::to_string(ends[1]);
        execl(argv[0], argv[0], "launch", reader.c_str(), writer.c_str(), nullptr);
        return 4;
    }
    if (argc != 4)
        return 5;
    int reader = std::atoi(argv[2]);
    int writer = std::atoi(argv[3]);
    if (fcntl(writer, F_SETFD, FD_CLOEXEC) < 0)
        return 6;
    // Skip the low numbers that may already have been reused.
    for (int i = 0; i < 6; ++i) {
        if (open("/dev/null", O_RDONLY) < 0)
            return 9;
    }
    auto child = WebKit::spawnHaikuProcess(argv[0], 1, writer);
    close(writer);
    if (!child.process) {
        std::fprintf(stderr, "Failed to launch child (%d)\n", child.error);
        return 7;
    }
    int status;
    char byte;
    if (waitpid(child.process, &status, 0) != child.process || !WIFEXITED(status)
        || WEXITSTATUS(status) || read(reader, &byte, 1) != 1 || byte != 'x') {
        std::fprintf(stderr, "Child lost its connection\n");
        return 8;
    }
    return 0;
}
