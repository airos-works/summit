#pragma once

// The address field follows the page that is shown: a tab's address is its
// page's until another page is committed, whatever the engine reports while a
// load waits. Only an address the person entered shows earlier, and only while
// its load is the newest one. The shell passes on what the engine tells it.

#include "Protocol.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace summit {

class PageAddress {
public:
    // The app asked the engine for target (the engine's own spelling of it),
    // or, with none, for a step back or forward.
    void AppLoads(std::string target = {})
    {
        fAppLoad = true;
        fAppTarget = std::move(target);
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
    // (Ended follows for a load that ended.)
    void Idle()
    {
        fAppLoad = false;
        ForgetEntered();
    }

    // The tab shows a page (or a blank one a page opened), not only an
    // address it will load.
    bool HasPage() const { return fHasPage; }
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
    bool fHasPage = false, fWaiting = false, fAppLoad = false, fDecidedHistory = false, fEnteredStarted = false;
};

} // namespace summit
