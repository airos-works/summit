#pragma once
#include "AppNetwork.h"
#include "core/ProxyScript.h"

#include <gio/gio.h>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

namespace summit::desktop {

// The proxy script (PAC) that the desktop's settings or Preferences name. Summit loads it
// itself and gives the system's library (libproxy) a copy: on its own the
// library says "no proxy" when it cannot load a script, and GNOME's needs a
// helper that the network process's sandbox cannot reach (#892). The library
// finds the copy through variables that it reads once, in each process, and
// reads the copy again when the network changes.
// Main thread.
class DesktopScript {
public:
    static DesktopScript& shared();

    // Before the first network session. Sets the variables when the desktop
    // names a script or asks to find one; without one nothing changes.
    // answered is called when a script was loaded or could not be.
    // own: the address of the script in Preferences (#952), which counts
    // instead of the desktop's settings; empty for none.
    void prepare(const std::filesystem::path& folder, const std::string& own, std::function<void()> answered);
    // The desktop's setting, for private windows or for everything else.
    ProxyChoice choice(bool isPrivate);
    // The script in Preferences.
    ProxyChoice ownChoice(const std::string& script, bool isPrivate);

    // Of the last choice(). Nothing goes out while it stops.
    bool stops(bool isPrivate) const { return state(isPrivate).Stops(); }
    bool waiting(bool isPrivate) const { return state(isPrivate).Waiting(); }
    // The script decides, for this address too.
    bool decides(bool isPrivate) const { return fPrepared && !fScript.empty() && !state(isPrivate).Stops() && !state(isPrivate).Without(); }
    // noAnswer: it has an error for the page's address.
    summit::network::ProxyScriptPage page(bool noAnswer = false) const;

    // Something could not load for want of the script: tries again, not
    // more often than ProxyScriptChoice says.
    void wanted();
    void tryAgain();
    void loadWithout(bool isPrivate, bool noAnswer = false);
    void privateClosed() { fPrivate.Forget(); }
    // Calls changed when GNOME's setting is another. Once.
    void watch(std::function<void()> changed);
    // For every signal of the system's; only another route counts.
    void networkChanged();

private:
    const summit::network::ProxyScriptChoice& state(bool isPrivate) const { return isPrivate ? fPrivate : fNormal; }
    void use(const std::string& script);
    ProxyChoice follow(const std::string& script, bool isPrivate);
    void fetch(bool byPerson);

    std::function<void()> fAnswered;
    std::filesystem::path fCopy;
    bool fPrepared = false, fFetching = false, fDetect = false;
    bool fOwn = false; // the script is Preferences'
    int64_t fMoved = 0; // when the network changed last
    // Named after the library had read its variables, or its copy of another.
    bool fLate = false;
    std::string fScript, fPlace;
    std::string fInUse, fText, fName; // the script whose copy the library runs, and the copy's
    summit::network::ProxyScriptFault fFault = summit::network::ProxyScriptFault::NotLoaded;
    summit::network::ProxyScriptChoice fNormal, fPrivate;
};

// The environment as it was before prepare(), for programs that are not
// Summit's own: a variable's value, and all of them for g_spawn_*().
std::string OwnVariable(const char* name);
gchar** SystemEnvironment();
void RestoreEnvironment(GAppLaunchContext*);

} // namespace summit::desktop
