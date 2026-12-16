#include "RendererSandbox.h"
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <initializer_list>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

static bool policyWorks()
{
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) || write(pair[0], "S", 1) != 1)
        return false;
    char byte;
    if (read(pair[1], &byte, 1) != 1 || byte != 'S')
        return false;
    close(pair[0]);
    close(pair[1]);
    for (auto family : { AF_INET, AF_INET6 }) {
        int fd = socket(family, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (fd != -1 || errno != EPERM)
            return false;
    }
    return prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) == 1;
}

int main()
{
    std::atomic<bool> ready(false), installed(false);
    bool prior = false, after = false;
    std::thread other([&] {
        ready = true;
        while (!installed)
            std::this_thread::yield();
        prior = policyWorks();
    });
    while (!ready)
        std::this_thread::yield();
    if (!RendererSandbox::install()) {
        perror("install");
        _exit(1);
    }
    installed = true;
    std::thread([&] { after = policyWorks(); }).join();
    other.join();
    if (!policyWorks() || !prior || !after)
        return 1;
    puts("Existing, calling and new threads allowed local IPC and denied IPv4 and IPv6");
}
