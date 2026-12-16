#!/bin/bash
# Run against the patched WebKit source tree in the Linux build image.
# Each test installs the real renderer rules on itself. No connections.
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
#include <sys/socket.h>
#include <unistd.h>

static const char* seccompStrerror(int result) { return g_strerror(-result); }
CPP
    sed -n '/^static void restrictWebProcessSummit(/,/^}/p' "$source_file"
    cat <<'CPP'
int main(int argc, char**)
{
    const bool localOnly = argc == 1;
    auto filter = seccomp_init(SCMP_ACT_ALLOW);
    g_assert_nonnull(filter);
    restrictWebProcessSummit(filter, localOnly);
    g_assert_cmpint(seccomp_load(filter), ==, 0);
    seccomp_release(filter);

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
"${CXX:-c++}" -std=c++17 -Wall -Wextra "$work/filter.cpp" $(pkg-config --cflags --libs glib-2.0 libseccomp) -o "$work/test"
"$work/test"
"$work/test" inspector
