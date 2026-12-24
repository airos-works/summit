#pragma once

// Links for other programs (mailto:, tel:, the ones that start a meeting; #437,
// #815): which may be handed on, whether to ask first, and the words, as GNOME
// and KDE have them. A front end finds the program and starts it.

#include "Address.h"
#include "Profile.h"
#include "Protocol.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace summit::externallinks {

// Schemes whose programs take instructions rather than an address, or show what
// a site sends as the system's own. Never handed on, on any platform.
inline bool Refused(std::string_view scheme)
{
    static constexpr std::string_view refused[] = { "afp", "disk", "disks", "hcp", "help", "its", "jar", "mhtml", "mk", "ms-appinstaller",
        "ms-cxh", "ms-cxh-full", "ms-help", "ms-its", "ms-msdt", "ms-officecmd", "ms-search", "res", "resource", "search", "search-ms",
        "shell", "vbscript", "vnd.ms.radio", "ws", "wss" };
    // Summit's and the engine's own schemes are no other program's.
    return std::ranges::find(refused, scheme) != std::end(refused) || scheme.starts_with("summit") || scheme.starts_with("webkit")
        || scheme.starts_with("ie.");
}

// Of a button or link on Summit's own pages and cards (summit-otr:,
// summit-extension:, ...): the application's to act on, before it asks whether
// the address is another program's.
inline bool Own(std::string_view url)
{
    return URLScheme(url).starts_with("summit-");
}

// Whether the address is another program's at all: then no page loads for it.
inline bool Is(std::string_view url)
{
    const auto scheme = URLScheme(url);
    return !scheme.empty() && IsExternalScheme(scheme);
}

inline bool MayHandOn(std::string_view url, size_t limit = 64 * 1024)
{
    return url.size() <= limit && Is(url) && !Refused(URLScheme(url));
}

struct Request {
    std::string scheme;
    // The site that asks: a frame's own. Empty for an address the person typed.
    std::string origin;
    // A key, click or touch of the person's led to it.
    bool gesture = false;
    // In a frame of another site than the page's.
    bool otherFrame = false;
    bool privateWindow = false;
    // The page's tab is the one on the screen.
    bool shown = true;
    // This page had its question. One that loads itself again without a key,
    // click or touch of the person's is the same page still.
    bool asked = false;
};

enum class Answer { Refuse, Ask, Open };

inline Answer Decide(const Request& request, const Profile& profile)
{
    if (Refused(request.scheme) || !IsExternalScheme(request.scheme)) return Answer::Refuse;
    if (request.origin.empty() && request.gesture) return Answer::Ask;
    if (!request.gesture) {
        // A page may start a meeting by itself, with one question. Not a
        // frame of another site, not from behind, and not again and again.
        return request.otherFrame || !request.shown || request.asked ? Answer::Refuse : Answer::Ask;
    }
    // Allowed always, by a click on that very site.
    if (!request.privateWindow && !request.otherFrame && profile.ExternalApplicationAllowed(request.scheme, request.origin)) return Answer::Open;
    return Answer::Ask;
}

// The address as a program gets it: nothing in it can end an argument or be
// more than text to a command line. It stays the same address.
inline std::string ForProgram(std::string_view url)
{
    static constexpr char digits[] = "0123456789ABCDEF";
    std::string result;
    for (const unsigned char c : url) {
        if (c > 0x20 && c < 0x7F && std::string_view("\"<>\\^`{|}").find(char(c)) == std::string_view::npos) result += char(c);
        else {
            result += '%';
            result += digits[c >> 4];
            result += digits[c & 15];
        }
    }
    return result;
}

inline std::string Title(const std::string& program) { return "Open in " + program + "?"; }
inline std::string Text(const std::string& origin, const std::string& program, std::string_view url)
{
    return (origin.empty() ? "Open this link in " + program + "?" : DisplayText(origin, 120) + " wants to open a link in " + program + ".")
        + "\n\n" + DisplayText(url, 200);
}
// "Always allow": only for the site and scheme, and not where nothing is kept.
inline std::string Option(const Request& request)
{
    if (request.privateWindow || request.otherFrame || request.origin.empty() || ProtocolOrigin(request.origin) != request.origin) return {};
    return "Always allow " + DisplayText(request.origin, 120) + " to open " + request.scheme + ": links";
}
inline std::string NoProgram(const std::string& scheme) { return "No application on this device opens " + scheme + ": links"; }
inline std::string DidNotStart() { return "The application for this link did not start"; }

} // namespace summit::externallinks
