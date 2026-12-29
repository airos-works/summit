#pragma once

// The address field follows the page that is shown: a tab's address is its
// page's until another page is committed, whatever the engine reports while a
// load waits. Only an address the person entered shows earlier, and only while
// its load is the newest one. The shell passes on what the engine tells it.

#include "PrivacyStats.h"
#include "Protocol.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace summit {

// Where the host ends in an address (a byte offset; 0: it has none). A field
// too narrow for the host shows this end: its last labels name the site.
inline size_t AddressHostEnd(std::string_view address)
{
    const auto scheme = address.find("://");
    if (scheme == std::string_view::npos || address.find_first_of("/?#\\") < scheme)
        return 0;
    const size_t start = scheme + 3;
    const size_t end = std::min(address.find_first_of("/?#\\", start), address.size());
    const auto authority = address.substr(start, end - start);
    const auto at = authority.rfind('@');
    const size_t host = at == std::string_view::npos ? 0 : at + 1;
    // An IPv6 address has colons of its own.
    const auto bracket = authority.find(']', host);
    const auto port = authority.find(':', bracket == std::string_view::npos ? host : bracket);
    const size_t hostEnd = std::min(port, authority.size());
    return hostEnd > host ? start + hostEnd : 0;
}

// A host too long for its room, cut so that it doesn't read as another site's
// (#1036): in front only at a dot, and never into the site's own name
// ("notpaypal.com" is not "…paypal.com"). A name that doesn't fit by itself is
// cut in its middle: "notpa…al.com". Of the label that anyone can choose, two
// letters at most are behind the "…". fits tells of a text.
template<typename Fits> std::string HostForRoom(std::string_view host, const Fits& fits)
{
    if (fits(host))
        return std::string(host);
    const std::string cut = "\xE2\x80\xA6";
    const auto site = RegistrableDomain(host);
    const bool number = host.starts_with('[') || host.find_first_not_of("0123456789.") == std::string_view::npos;
    // The site as it is written in the host: its last labels.
    size_t start = 0;
    if (!number) {
        const auto name = host.ends_with('.') ? host.substr(0, host.size() - 1) : host;
        size_t labels = size_t(std::count(site.begin(), site.end(), '.')) + 1;
        if (site.empty())
            labels = 2;
        for (size_t at = name.size(); labels && at != std::string_view::npos; --labels) {
            const auto dot = at ? name.rfind('.', at - 1) : std::string_view::npos;
            start = dot == std::string_view::npos ? 0 : dot + 1;
            at = dot;
        }
        // As many labels before it as fit.
        for (size_t dot = host.find('.'); dot != std::string_view::npos && dot < start; dot = host.find('.', dot + 1))
            if (auto shown = cut + std::string(host.substr(dot + 1)); fits(shown))
                return shown;
        if (start && fits(host.substr(start)))
            return std::string(host.substr(start));
    }
    const auto name = host.substr(start);
    // Where letters begin, not between a letter and the mark on it.
    std::vector<size_t> letters;
    for (size_t i = 0; i < name.size(); ++i) {
        const auto byte = static_cast<unsigned char>(name[i]);
        const bool mark = byte == 0xCC || (byte == 0xCD && i + 1 < name.size() && static_cast<unsigned char>(name[i + 1]) < 0xB0);
        if ((byte & 0xC0) != 0x80 && !mark)
            letters.push_back(i);
    }
    letters.push_back(name.size());
    const size_t count = letters.size() - 1, dot = number ? std::string_view::npos : name.find('.');
    const size_t suffix = dot == std::string_view::npos ? count
        : size_t(std::count_if(letters.begin(), letters.end() - 1, [&](size_t at) { return at >= dot; }));
    for (size_t shown = count - 1; shown >= 2 && shown < count; --shown) {
        size_t tail = std::min(shown - (shown * 9 + 19) / 20, suffix + 2);
        if (tail == suffix && tail + 1 < shown)
            ++tail; // "n…l.com", not "no….com"
        auto text = std::string(name.substr(0, letters[shown - tail])) + cut + std::string(name.substr(letters[count - tail]));
        if (fits(text))
            return text;
    }
    return cut;
}

// What a narrow field draws while it does not have the focus (#1036): the whole
// address where its scheme and host fit, whose end the field cuts off. Else the
// host with its port, the host, or what HostForRoom leaves of it.
template<typename Fits> std::string AddressForRoom(std::string_view address, const Fits& fits)
{
    const size_t end = AddressHostEnd(address);
    if (!end || fits(address.substr(0, end)))
        return std::string(address);
    size_t start = address.find("://") + 3;
    if (const auto at = address.substr(0, end).rfind('@'); at != std::string_view::npos && at >= start)
        start = at + 1;
    const size_t port = std::min(address.find_first_of("/?#\\", end), address.size());
    if (const auto host = address.substr(start, port - start); fits(host))
        return std::string(host);
    return HostForRoom(address.substr(start, end - start), fits);
}

// What a field does when its tab's address changes: typed words stay; entered
// but untouched it shows the new address with all of it selected, so what is
// typed next replaces it.
enum class AddressFieldStep { Keep, Show, ShowSelected };
inline AddressFieldStep NextAddressFieldStep(std::string_view shown, std::string_view inField, bool focused, bool typed)
{
    if (typed)
        return AddressFieldStep::Keep;
    if (!focused)
        return AddressFieldStep::Show;
    return shown == inField ? AddressFieldStep::Keep : AddressFieldStep::ShowSelected;
}

// What Reload loads anew (#812, #821); empty: the engine reloads the page the
// tab shows. `asked` is the address of the person's own load that is under
// way, `noPage` whether the tab shows none (the load failed, or was stopped
// before the first page came), `address` the tab's.
inline std::string AddressToLoad(std::string_view asked, bool noPage, std::string_view address)
{
    return std::string(!asked.empty() ? asked : noPage ? address : std::string_view());
}

// The address of a tab that a page opened, until its own page is there: the tab
// is about:blank. One without an opener (a link with a target) can show the
// address it waits for (`target`), as a tab the person opened does.
inline std::string OpenedTabAddress(bool opener, std::string_view target)
{
    return std::string(opener || target.empty() ? std::string_view("about:blank") : target);
}

class PageAddress {
public:
    // The app asked the engine for target (the engine's own spelling of it),
    // or, with none, for a step back or forward.
    void AppLoads(std::string target = {})
    {
        fAppLoad = true;
        fAppTarget = std::move(target);
        if (!fHasPage && !fAppTarget.empty())
            fUnshown = fAppTarget;
    }

    // The load just asked for is of an address the person entered.
    void Entered(std::string shown)
    {
        fEntered = std::move(shown);
        fEnteredTarget = fAppTarget;
        fEnteredStarted = false;
    }
    // Shows in place of the page's address ("": none).
    const std::string& EnteredAddress() const { return fEntered; }
    void ForgetEntered()
    {
        fEntered.clear();
        fEnteredTarget.clear();
        fEnteredStarted = false;
    }

    // The engine asks whether the main frame may go to target.
    void Decided(std::string_view target, bool redirect, bool history)
    {
        if (redirect && fWaiting) {
            fTarget = target;
            return;
        }
        fDecided = target;
        fDecidedHistory = history;
    }
    // Whether the navigation last decided on is the entered one.
    bool DecidedEntered() const { return !fEntered.empty() && fDecided == fEnteredTarget; }

    // A load started: nothing of it shows yet.
    void Started()
    {
        fWaiting = true;
        fTarget = fDecided;
        if (!fHasPage && !fTarget.empty())
            fUnshown = fTarget;
        if (DecidedEntered())
            fEnteredStarted = true;
        else
            ForgetEntered();
        if (fAppLoad && (fAppTarget.empty() ? fDecidedHistory : fDecided == fAppTarget))
            fAppLoad = false;
    }

    // A page is committed: its address. The engine names a load the app asked
    // for meanwhile before the page's own.
    std::string Committed(std::string_view reported)
    {
        fWaiting = false;
        if (fEnteredStarted || !fAppLoad)
            ForgetEntered();
        fHasPage = true;
        return fAppLoad && !fTarget.empty() ? fTarget : std::string(reported);
    }

    // A load ended; whether it had shown a page.
    bool Ended()
    {
        if (!std::exchange(fWaiting, false))
            return true;
        if (fEnteredStarted)
            ForgetEntered();
        return false;
    }

    // The engine reports another address: the page's, or none when it is one
    // that waits.
    std::optional<std::string> Reported(std::string_view page, std::string_view reported, bool loading)
    {
        if (reported.empty())
            return std::nullopt;
        if (loading && (fWaiting || fAppLoad || !fHasPage || !SameDocumentSite(page, reported)))
            return std::nullopt;
        fHasPage = true;
        return std::string(reported);
    }

    // Nothing loads any more: what the engine reports is the page's address.
    // Ended follows for a load that ended. Without it the engine asks for the
    // entered address again (http after https failed), so that one stays.
    void Idle()
    {
        fAppLoad = false;
        if (!fWaiting || !fEnteredStarted)
            ForgetEntered();
    }

    // The tab shows a page (or a blank one a page opened), not only an
    // address it will load.
    bool HasPage() const { return fHasPage; }
    // The address of a new tab whose first load ended or was stopped before a
    // page came: the tab keeps it, for Reload and the saved session (#821).
    // Empty once there is a page: Stop then goes back to that one's address.
    std::string UnshownAddress() const { return fHasPage ? std::string() : fUnshown; }
    bool Waiting() const { return fWaiting; }

    // A document's own address changes only within its site.
    static bool SameDocumentSite(std::string_view a, std::string_view b)
    {
        const auto origin = ProtocolOrigin(a);
        if (!origin.empty())
            return origin == ProtocolOrigin(b);
        return a.substr(0, a.find('#')) == b.substr(0, b.find('#'));
    }

private:
    std::string fEntered, fEnteredTarget, fAppTarget, fDecided, fTarget;
    std::string fUnshown;
    bool fHasPage = false, fWaiting = false, fAppLoad = false, fDecidedHistory = false, fEnteredStarted = false;
};

} // namespace summit
