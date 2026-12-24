#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// A proxy script (PAC) that cannot be loaded: nothing goes out around it
// until the person says so. The words and the rule, for every platform.
namespace summit::network {

enum class ProxyScriptFrom {
    System,      // the desktop's or the system's own settings
    Preferences, // Summit's
    Extension,
};
enum class ProxyScriptFault {
    NotLoaded,
    NotAScript, // an answer that is something else, such as a network's sign-in page
    NoAnswer,   // it is in use, and has an error for this address
};

struct ProxyScriptPage {
    std::string title;
    std::vector<std::string> paragraphs; // plain text; the first alone says why, for a notice or sync
    std::string tryAgain, without;       // the buttons
};
// name: the extension's, or what the system's settings are called ("your
// desktop’s settings", "Windows’ settings"). address: empty for a script that
// is given as text.
ProxyScriptPage ProxyScriptProblem(ProxyScriptFrom, ProxyScriptFault, const std::string& name, std::string_view address);

// Whether an answer can be a proxy script at all.
bool LooksLikeProxyScript(std::string_view text);
// The script for a library that takes an error in it for "no proxy": an error
// answers with a proxy that nobody listens on. Asked for kProxyScriptQuestion
// it names the copy (letters and digits), so that one can see which copy the
// library runs: GuardedProxyScriptAnswer(copy).
std::string GuardedProxyScript(const std::string& text, const std::string& copy);
inline constexpr const char* kProxyScriptQuestion = "https://proxy-script.invalid/";
std::string GuardedProxyScriptAnswer(const std::string& copy);
inline constexpr const char* kProxyScriptError = "http://127.0.0.1:9"; // the answer for an error, as an address

// The state of the script that is in force. Keep one for normal windows and
// Summit's own requests and one for private windows: each has its own choice.
// Tor windows have none. Automatic detection (WPAD) that finds no script is no
// fault: give Use("") then. One thread, or the caller's lock.
class ProxyScriptChoice {
public:
    // The script in force: its address or text, empty for none. Another one
    // starts anew. True when something changed.
    bool Use(std::string_view script);
    // The answer for it. True when it now has to be asked or loaded again:
    // Stops() changed.
    bool Loaded(bool usable);
    // Another network (its route, not every signal of the system): the choice
    // ends, and the script has to be loaded again before anything goes out.
    void NetworkChanged();
    // The button. Until the network changes, the script does or Summit quits.
    // noAnswer: on the page of a script that is in use (NoAnswer).
    void LoadWithout(bool noAnswer = false);
    // The last private window closed.
    void Forget() { fWithout = false; }

    bool Stops() const { return !fScript.empty() && !fUsable && !fWithout; }
    bool Without() const { return !fScript.empty() && fWithout; }
    // Not answered yet: wait rather than show the page.
    bool Waiting() const { return Stops() && !fAnswered; }

    // Whether to fetch it now (seconds of a steady clock), at most every 30
    // seconds. Ask only while something wants to load. byPerson: Try Again.
    bool FetchNow(int64_t now, bool byPerson = false);
    static constexpr int64_t kFetchInterval = 30;

private:
    std::string fScript;
    bool fUsable = false, fAnswered = false, fWithout = false, fFetched = false;
    int64_t fLastFetch = 0;
};

} // namespace summit::network
