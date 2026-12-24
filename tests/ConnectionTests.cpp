#include "core/Connection.h"

#include <iostream>
#include <string>

using namespace summit;

static int failures = 0;
#define CHECK(...) do { if (!(__VA_ARGS__)) { std::cerr << "FAIL " << __LINE__ << ": " #__VA_ARGS__ "\n"; ++failures; } } while (0)

int main()
{
    const std::string onion = "http://duckduckgogg42xjoc72x3sjasowoarfbgcmvfimaftt6twagswzczad.onion/";
    CHECK(ConnectionOf("https://example.com/", true, false) == Connection::Secure);
    CHECK(ConnectionOf("https://example.com/", false, false) == Connection::Faulty);
    // Plain http is never secure, whatever is said about a certificate.
    CHECK(ConnectionOf("http://example.com/", true, false) == Connection::NotSecure);
    CHECK(ConnectionOf("http://192.168.1.1/", false, true) == Connection::NotSecure);
    CHECK(ConnectionOf(onion, false, true) == Connection::Onion && ConnectionOf(onion, false, false) == Connection::NotSecure);
    for (const auto* none : { "", "about:blank", "summit:home", "file:///C:/a.html", "data:text/html,x", "http://localhost:8080/", "http://127.0.0.1/", "http://[::1]:80/" })
        CHECK(ConnectionOf(none, true, false) == Connection::None);

    // A name that only looks like this computer's.
    for (const auto* other : { "http://127.0.0.1.example.com/", "http://127.example.com/", "http://localhost.example.com/", "http://notlocalhost/", "http://localhost@example.com/" })
        CHECK(ConnectionOf(other, false, false) == Connection::NotSecure);

    for (auto state : { Connection::Secure, Connection::Onion, Connection::NotSecure, Connection::Faulty })
        CHECK(*WordsFor(state).name && *WordsFor(state).text);
    CHECK(!*WordsFor(Connection::None).name && !*WordsFor(Connection::Secure).label && *WordsFor(Connection::Faulty).label);
    if (!failures) std::cout << "connection tests passed\n";
    return failures != 0;
}
