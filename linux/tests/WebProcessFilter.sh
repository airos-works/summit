#!/bin/bash
# Run against the patched WebKit source tree in the Linux build image.
# Each test installs the real renderer rules (the allow-list, then the
# deny-list, as the launcher does) on itself. No connections.
set -euo pipefail
source_file=${1:?pass the patched WebKit directory}/Source/WebKit/UIProcess/Launcher/glib/BubblewrapLauncher.cpp
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

{
    cat <<'CPP'
#include <cerrno>
#include <cstdlib>
#include <glib.h>
#include <initializer_list>
#include <seccomp.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <pthread.h>
#include <fcntl.h>
#include <unistd.h>

static const char* seccompStrerror(int result) { return g_strerror(-result); }
CPP
    sed -n '/^static void restrictWebProcessSummit(/,/^}/p' "$source_file"
    sed -n '/^static constexpr const char\* summitRendererSyscalls\[\] = {/,/^};/p' "$source_file"
    cat <<'CPP'
static void* thread(void*) { return nullptr; }

// As bubblewrap loads each --add-seccomp-fd program: prctl, in order.
static void load(scmp_filter_ctx filter)
{
    int fd = memfd_create("filter", 0);
    g_assert_cmpint(seccomp_export_bpf(filter, fd), ==, 0);
    off_t size = lseek(fd, 0, SEEK_CUR);
    g_assert_cmpint(size % sizeof(sock_filter), ==, 0);
    static sock_filter program[4096];
    g_assert_cmpint(pread(fd, program, size, 0), ==, size);
    close(fd);
    sock_fprog fprog { static_cast<unsigned short>(size / sizeof(sock_filter)), program };
    g_assert_cmpint(prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0), ==, 0);
    g_assert_cmpint(prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &fprog), ==, 0);
    seccomp_release(filter);
}

int main(int argc, char**)
{
    const bool localOnly = argc == 1;
    // The allow-list first, as the launcher passes them to bubblewrap.
    auto allow = seccomp_init(SCMP_ACT_ERRNO(ENOSYS));
    g_assert_nonnull(allow);
    unsigned allowed = 0;
    for (const char* name : summitRendererSyscalls) {
        int call = seccomp_syscall_resolve_name(name);
        if (call != __NR_SCMP_ERROR && seccomp_rule_add(allow, SCMP_ACT_ALLOW, call, 0) >= 0)
            ++allowed;
    }
    g_assert_cmpuint(allowed, >, 150);
    load(allow);
    auto filter = seccomp_init(SCMP_ACT_ALLOW);
    g_assert_nonnull(filter);
    restrictWebProcessSummit(filter, localOnly);
    load(filter);

    // Ordinary work still runs; a call off the list fails as on an old kernel.
    int file = open("/proc/self/status", O_RDONLY | O_CLOEXEC);
    g_assert_cmpint(file, >=, 0);
    close(file);
    pthread_t worker;
    g_assert_cmpint(pthread_create(&worker, nullptr, thread, nullptr), ==, 0);
    pthread_join(worker, nullptr);
    g_assert_cmpint(syscall(SYS_kcmp, getpid(), getpid(), 0, 0, 0), ==, -1);
    g_assert_cmpint(errno, ==, ENOSYS);
    // The deny-list's own answers stay when both refuse a call.
    g_assert_cmpint(syscall(SYS_bpf, 0, nullptr, 0), ==, -1);
    g_assert_cmpint(errno, ==, EPERM);

    int pair[2];
    g_assert_cmpint(socketpair(AF_UNIX, SOCK_STREAM, 0, pair), ==, 0);
    close(pair[0]);
    close(pair[1]);
    for (int family : { AF_UNIX, AF_NETLINK, AF_INET, AF_INET6 }) {
        int fd = socket(family, SOCK_DGRAM, 0);
        int error = errno;
        if (localOnly && (family == AF_INET || family == AF_INET6)) {
            g_assert_cmpint(fd, ==, -1);
            g_assert_cmpint(error, ==, EAFNOSUPPORT);
        } else {
            g_assert_cmpint(fd, >=, 0);
            close(fd);
        }
    }
}
CPP
} > "$work/filter.cpp"
"${CXX:-c++}" -std=c++17 -Wall -Wextra "$work/filter.cpp" $(pkg-config --cflags --libs glib-2.0 libseccomp) -pthread -o "$work/test"
"$work/test"
"$work/test" inspector
