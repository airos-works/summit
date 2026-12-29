#pragma once

#include <string_view>

// What the address field says about the connection of the page it shows
// (#937). It is a statement about that page, not about one that is on its way:
// a front end asks when a page has arrived, and keeps the answer with it.
namespace summit {
enum class Connection {
    None, // nothing to say: a page of Summit's own, a file, this computer
    Secure, // https with a certificate that was verified
    Onion, // an onion site in a Tor window: tor encrypts from end to end
    NotSecure, // plain http
    Faulty, // https, but the certificate was not verified
};

// verified: what the engine says of the page's certificate.
Connection ConnectionOf(std::string_view url, bool verified, bool torWindow);

struct ConnectionWords {
    const char* label; // beside the icon; empty where the icon is enough
    const char* name; // the icon's tooltip and what a screen reader says
    const char* text; // one or two sentences for a panel
};
ConnectionWords WordsFor(Connection);
}
