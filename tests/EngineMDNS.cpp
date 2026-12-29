#include "../engine/windows/platform/MDNSAnswer.h"
#include <iostream>
#include <cstdlib>

int main()
{
    constexpr std::string_view name = "12345678-1234-4567-8910-123456789abc.local";
    std::array<uint8_t, 60> query { };
    query[1] = 31;
    query[5] = 1;
    query[12] = 36;
    std::copy(name.begin(), name.end(), query.begin() + 13);
    query[49] = 5;
    query[57] = query[59] = 1;
    constexpr std::array<uint8_t, 4> ip { 192, 0, 2, 17 };
    auto check = [](bool ok, const char* what) {
        if (!ok) {
            std::cerr << what << '\n';
            std::exit(1);
        }
    };
    for (size_t i = 0; i < query.size(); ++i)
        check(!SummitMDNS::answer(std::span(query).first(i), name, ip, false).size, "truncated question");
    const auto multicast = SummitMDNS::answer(query, name, ip, false);
    check(multicast.size == 70 && !multicast.unicast && multicast.bytes[1] == 0 && multicast.bytes[58] == 128
        && std::equal(ip.begin(), ip.end(), multicast.bytes.begin() + 66), "multicast address record");
    const auto legacy = SummitMDNS::answer(query, name, ip, true);
    check(legacy.size == 76 && legacy.unicast && legacy.bytes[1] == 31 && legacy.bytes[5] == 1
        && legacy.bytes[60] == 0xc0 && !legacy.bytes[64] && legacy.bytes[69] <= 10, "legacy reply");
    query[58] = 128;
    query[50] = 'L';
    const auto qu = SummitMDNS::answer(query, name, ip, false);
    check(qu.unicast && qu.size == 70, "case insensitive QU question");
    for (auto i : { 2, 5, 12, 17, 49, 52, 55, 57, 59 }) {
        auto copy = query;
        copy[i] ^= 0x80;
        check(!SummitMDNS::answer(copy, name, ip, false).size, "malformed or unrelated");
    }
}
