#include "Connection.h"
#include "Address.h"
#include "Tor.h"

namespace summit {

Connection ConnectionOf(std::string_view url, bool verified, bool torWindow)
{
    if (torWindow && tor::IsOnionURL(url)) return Connection::Onion;
    if (url.starts_with("https:")) return verified ? Connection::Secure : Connection::Faulty;
    return InsecurePage(url) ? Connection::NotSecure : Connection::None;
}

ConnectionWords WordsFor(Connection connection)
{
    switch (connection) {
    case Connection::Secure:
        return { "", "Connection is secure", "The connection to this site is encrypted, and its certificate was verified." };
    case Connection::Onion:
        return { "", "Onion site: connection is encrypted by Tor", "This is an onion site. Tor encrypts the connection from end to end." };
    case Connection::NotSecure:
        return { "Not secure", "Connection is not secure", "The connection to this site is not encrypted. Others on the way can read and change what is sent, also what you type." };
    case Connection::Faulty:
        return { "Not secure", "Connection is not secure: certificate not verified",
            "Summit could not verify this site's certificate. Somebody else may be answering in its name." };
    case Connection::None:
        break;
    }
    return { "", "", "" };
}
}
