// Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause
#include "TestPosix.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <sys/ioctl.h>
#include <termios.h>

// PTYs transfer bytes but don't provide USB modem lines. Intercept only
// the session's unqualified ioctl calls and record what the driver sees.
namespace WebKit::SerialHaiku {
static int modemLines;

static int ioctl(int, unsigned long op, void* data, size_t size = sizeof(int))
{
    if (!data || size != sizeof(int))
        return -1;
    auto& bits = *static_cast<int*>(data);
    if (op == TIOCMBIS)
        modemLines |= bits;
    else if (op == TIOCMBIC)
        modemLines &= ~bits;
    else if (op == TIOCMGET)
        bits = TIOCM_CTS | TIOCM_CD;
    else
        return -1;
    return 0;
}
}

#include "SerialSessionHaiku.h"

using namespace WebKit::SerialHaiku;

#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "line %d failed: %s\n", __LINE__, #condition); return 1; } } while (false)

int main()
{
    CHECK(isUSBPort("usb0"));
    CHECK(isUSBPort("usb19"));
    for (auto name : { "usb", "USB0", "serial1", "usb/1", "../usb0", "usb1x", "usb1234" })
        CHECK(!isUSBPort(name));

    int master = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
    CHECK(master >= 0);
    CHECK(!grantpt(master) && !unlockpt(master));
    const char* path = ptsname(master);
    CHECK(path);
    struct stat info;
    CHECK(!lstat(path, &info));
    Port port { path, info.st_dev, info.st_ino };
    CHECK(port.present());
    Session session;
    Options options { 1200, 8, 1, Options::Parity::None, false };
    Port stale = port;
    ++stale.node;
    CHECK(!stale.present());
    CHECK(!session.open(stale, options));
    for (auto invalid : { Options { 0, 8, 1 }, Options { 1200, 9, 1 }, Options { 1200, 8, 3 } })
        CHECK(!session.open(port, invalid));

    // The two opens made by MeshCore's nRF52 DFU transport.
    CHECK(session.open(port, options));
    CHECK(!session.open(port, options));
    CHECK(session.connected());
    termios settings;
    CHECK(!tcgetattr(master, &settings) && cfgetospeed(&settings) == B1200);
    CHECK(modemLines == (TIOCM_DTR | TIOCM_RTS));
    session.close();
    // The bootloader touch must drop DTR even while RTS remains asserted.
    CHECK(modemLines == TIOCM_RTS);
    options.baudRate = 115200;
    CHECK(session.open(port, options));
    CHECK(!tcgetattr(master, &settings) && cfgetospeed(&settings) == B115200);
    CHECK(modemLines == (TIOCM_DTR | TIOCM_RTS));
    CHECK(session.signals() == (TIOCM_CTS | TIOCM_CD));
    CHECK(session.setSignals(std::nullopt, false) && modemLines == TIOCM_DTR);
    CHECK(session.setSignals(false, true) && modemLines == TIOCM_RTS);
    CHECK(session.setSignals(true, std::nullopt) && modemLines == (TIOCM_DTR | TIOCM_RTS));
    std::array<uint8_t, 8> data { 0, 3, 10, 13, 17, 19, 0xc0, 0xdb };
    decltype(data) received { };
    CHECK(session.read(received) == 0);
    CHECK(write(master, data.data(), data.size()) == static_cast<ssize_t>(data.size()));
    CHECK(session.read(received) == static_cast<ssize_t>(data.size()));
    CHECK(data == received);
    received.fill(0);
    CHECK(session.write(data));
    pollfd descriptor { master, POLLIN, 0 };
    CHECK(poll(&descriptor, 1, 500) == 1);
    CHECK(read(master, received.data(), received.size()) == static_cast<ssize_t>(received.size()));
    CHECK(data == received);
    CHECK(!close(master));
    CHECK(session.read(received) < 0);
    CHECK(!session.write(data));
    session.cancel();
    session.close();
    CHECK(!session.open(port, options));
    CHECK(!session.connected());
    return 0;
}
