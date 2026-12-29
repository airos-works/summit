// Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause
#pragma once

#include "MDNSAnswer.h"
#include <bit>
#include <wtf/HashMap.h>
#include <wtf/MonotonicTime.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/RunLoop.h>
#include <wtf/TZoneMallocInlines.h>
#include <wtf/text/CString.h>
#include <wtf/text/WTFString.h>

namespace WebKit {

// Windows resolves .local names for us. Answer questions about our own
// candidates on their LAN while the corresponding documents are alive.
// All accesses are on the network process's main run loop.
class MDNSResponderWin {
public:
    static MDNSResponderWin& singleton()
    {
        static NeverDestroyed<MDNSResponderWin> instance;
        return instance;
    }

    void add(const String& name, const String& address)
    {
        in_addr local { };
        if (::InetPtonA(AF_INET, makeASCIICString(address).data(), &local) != 1 || !local.s_addr || local.s_addr == INADDR_NONE)
            return;
        auto it = m_interfaces.find(local.s_addr);
        if (it == m_interfaces.end()) {
            auto adapter = makeUnique<Interface>();
            if (!adapter->open(local))
                return;
            it = m_interfaces.add(local.s_addr, WTF::move(adapter)).iterator;
        }
        it->value->names.add(name, MonotonicTime());
        if (!m_pending)
            schedule();
    }

    void remove(const String& name)
    {
        m_interfaces.removeIf([&](auto& entry) {
            entry.value->names.remove(name);
            return entry.value->names.isEmpty();
        });
    }

private:
    struct Interface {
        WTF_MAKE_TZONE_ALLOCATED_INLINE(Interface);
    public:
        SOCKET channel { INVALID_SOCKET };
        SOCKET sender { INVALID_SOCKET };
        in_addr local { };
        ULONG mask { 0 };
        sockaddr_in group { };
        HashMap<String, MonotonicTime> names;

        ~Interface()
        {
            if (channel != INVALID_SOCKET)
                ::closesocket(channel);
            if (sender != INVALID_SOCKET)
                ::closesocket(sender);
        }

        bool open(in_addr address)
        {
            channel = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            sender = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (channel == INVALID_SOCKET || sender == INVALID_SOCKET)
                return false;
            std::array<INTERFACE_INFO, 128> interfaces { };
            DWORD length = 0;
            if (::WSAIoctl(channel, SIO_GET_INTERFACE_LIST, nullptr, 0, interfaces.data(), sizeof(interfaces), &length, nullptr, nullptr))
                return false;
            for (auto& item : std::span(interfaces).first(length / sizeof(INTERFACE_INFO))) {
                if ((item.iiFlags & IFF_UP) && (item.iiFlags & IFF_MULTICAST) && !(item.iiFlags & IFF_LOOPBACK)
                    && item.iiAddress.AddressIn.sin_addr.s_addr == address.s_addr) {
                    mask = item.iiNetmask.AddressIn.sin_addr.s_addr;
                    break;
                }
            }
            if (!mask)
                return false;
            local = address;
            group.sin_family = AF_INET;
            group.sin_port = htons(5353);
            group.sin_addr.s_addr = htonl(0xe00000fb);
            sockaddr_in any = group;
            any.sin_addr.s_addr = INADDR_ANY;
            // A wildcard listener is needed for multicast. On a multi-homed
            // Windows host even IP_MULTICAST_IF can leave a wildcard sender
            // using a different source address. Bind the reply socket as well.
            sockaddr_in source = group;
            source.sin_addr = local;
            ULONG one = 1;
            DWORD ttl = 255;
            ip_mreq membership { group.sin_addr, local };
            auto option = [](SOCKET socket, int level, int key, const auto& value) {
                return ::setsockopt(socket, level, key, reinterpret_cast<const char*>(&value), sizeof(value)) == 0;
            };
            return !::ioctlsocket(channel, FIONBIO, &one)
                && !::ioctlsocket(sender, FIONBIO, &one)
                && option(sender, SOL_SOCKET, SO_REUSEADDR, one)
                && option(channel, SOL_SOCKET, SO_REUSEADDR, one)
                && !::bind(channel, reinterpret_cast<const sockaddr*>(&any), sizeof(any))
                && option(channel, IPPROTO_IP, IP_ADD_MEMBERSHIP, membership)
                && !::bind(sender, reinterpret_cast<const sockaddr*>(&source), sizeof(source))
                && option(sender, IPPROTO_IP, IP_MULTICAST_IF, local)
                && option(sender, IPPROTO_IP, IP_MULTICAST_TTL, ttl);
        }

        void receive()
        {
            std::array<uint8_t, 1500> packet;
            for (unsigned i = 0; i < 16; ++i) {
                sockaddr_in from { };
                int size = sizeof(from);
                auto length = ::recvfrom(channel, reinterpret_cast<char*>(packet.data()), packet.size(), 0, reinterpret_cast<sockaddr*>(&from), &size);
                if (length == SOCKET_ERROR)
                    break;
                if (!from.sin_port || ((from.sin_addr.s_addr ^ local.s_addr) & mask))
                    continue;
                auto now = MonotonicTime::now();
                for (auto& entry : names) {
                    if (now - entry.value < 1_s)
                        continue;
                    auto name = makeASCIICString(entry.key);
                    auto response = SummitMDNS::answer(std::span(packet).first(length), { name.data(), name.length() },
                        std::bit_cast<std::array<uint8_t, 4>>(local), from.sin_port != group.sin_port);
                    if (!response.size)
                        continue;
                    const auto& destination = response.unicast ? from : group;
                    if (::sendto(sender, reinterpret_cast<const char*>(response.bytes.data()), response.size, 0,
                            reinterpret_cast<const sockaddr*>(&destination), sizeof(destination)) != SOCKET_ERROR)
                        entry.value = now;
                    break;
                }
            }
        }
    };

    void schedule()
    {
        m_pending = true;
        RunLoop::mainSingleton().dispatchAfter(50_ms, [this] {
            m_pending = false;
            for (auto& adapter : m_interfaces.values())
                adapter->receive();
            if (!m_interfaces.isEmpty())
                schedule();
        });
    }

    HashMap<ULONG, std::unique_ptr<Interface>> m_interfaces;
    bool m_pending { false };
};

} // namespace WebKit
