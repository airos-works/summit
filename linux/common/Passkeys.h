// Summit for Linux: passkeys and security keys (#111), as air/OS's. The
// engine's authenticator (air/OS's, WebAuthenticatorCoordinatorProxyHaiku.cpp
// on WPE) makes and uses the passkeys; this side keeps their records in the
// desktop's keyring (Secrets.h), fetches a site's related origins as the
// page's window would, and asks the user: the passkey prompt of the GNOME
// and KDE windows (create, sign in, a security key's touch, PIN or account),
// the passkeys offered in a sign-in field's AutoFill list (conditional
// mediation), and a passkey made without asking right after a sign-in with a
// saved password (conditional create).
#pragma once

#include <wpe/webkit.h>

#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace summit::desktop {

class Browser;
class Tab;
class Window;

// What the window's passkey prompt shows, as air/OS's PasskeyPrompt::Fields,
// with its texts ready. The interface shows heading, then each of lines,
// then an account menu (accounts, when more than one) or the PIN fields
// (pinFields: 1, or 2 for a new PIN), problem and note, and its buttons
// (confirm, and cancel unless empty). Its answers: Passkeys::confirm(),
// decline(), and for the PIN Passkeys::checkPin() first.
struct PasskeyPromptFields {
    enum class Kind {
        Create, AlreadySaved, SignIn, NoPasskey,
        // Only a security key may answer: insert it and touch it.
        SecurityKey,
        // The key's PIN, a new PIN for it, or which of its passkeys.
        SecurityKeyPin, SecurityKeyNewPin, SecurityKeyAccount,
    };
    uint64_t identifier = 0;
    Kind kind = Kind::SignIn;
    std::string heading, confirm, cancel;
    std::vector<std::string> lines;
    // The accounts to choose from ("Name (user)"), for SignIn and
    // SecurityKeyAccount.
    std::vector<std::string> accounts;
    int pinFields = 0;
    int minimumPinLength = 4;
    std::string problem;
    // What a security key or the fingerprint reader is doing; changes in
    // place (passkeyNoteChanged).
    std::string note;
    // A finger the reader knows confirms (Fingerprint.h): the interface shows
    // the fingerprint glyph; confirm is empty while the reader waits, or Try
    // Again once it gave up.
    bool fingerprint = false;
};

class Passkeys {
public:
    explicit Passkeys(Browser&);
    ~Passkeys();

    // The engine's keyring and fetcher (once, at start).
    void install();
    // A page got made: its requests come here, and its frames get the
    // passkey-field script (a page opened by another shares its manager).
    void pageCreated(Tab&);
    // The tab's page goes: its requests and prompts go with it.
    void pageDestroying(Tab&);
    // The window shows another tab: its waiting prompt, if any, shows.
    void tabSelected(Window&);

    // The prompt's answers. account: the passkey chosen in a SignIn prompt
    // (its index in accounts), else 0.
    void confirm(uint64_t identifier, int account);
    // Whether a finger is the confirmation on this computer (a reader that
    // knows one, and SUMMIT_PASSKEY_FINGERPRINT is not 0).
    static bool fingerprintConfirms();
    void decline(uint64_t identifier);
    // A security key's PIN (SecurityKeyPin, SecurityKeyNewPin): the problem
    // to show, or empty when it went to the key.
    std::string answerPin(uint64_t identifier, const std::string& pin, const std::string& again);
    // A security key's account (SecurityKeyAccount).
    void chooseKeyAccount(uint64_t identifier, int account);

    // A sign-in with a password saved in Summit (Passwords): a conditional
    // create() for the same site and account within five minutes makes a
    // passkey without asking.
    void notePasswordSignIn(const std::string& origin, const std::string& user);

    // The passkey records of every site, for Preferences' saved passwords
    // (answered on the main loop; available false without a keyring).
    struct Saved {
        std::string site, credential, user, displayName;
        int64_t created = 0; // microseconds since the epoch
    };
    static void list(std::function<void(std::vector<Saved>, bool available)>);
    static void remove(const std::string& site, const std::string& credential, std::function<void(bool removed)>);

    // The keyring's name (SUMMIT_KEYRING_SUFFIX gives tests their own, as
    // on air/OS).
    static std::string keyring();

private:
    struct Account {
        std::string name, displayName;
    };
    struct Request {
        uint64_t identifier = 0, tab = 0;
        bool create = false, conditional = false, securityKey = false, platform = true;
        bool exists = false, replaces = false;
        std::string site, origin, topOrigin, userName, displayName;
        std::vector<Account> accounts;
        // A security key's question, until it is answered ("pin",
        // "new_pin", "account", or "sent" once answered).
        std::string keyState, keyNote, keyPinProblem;
        int keyRetries = -1, keyMinLength = 4;
        bool keyWrongPin = false;
        std::vector<Account> keyAccounts;
        // The fingerprint reader's part: "" (the button confirms), "waiting"
        // for a finger, "gave-up" (Try Again), "failed" (the button again).
        std::string fingerprint;
    };
    struct Conditional {
        uint64_t identifier = 0, tab = 0;
        std::string site;
        std::vector<Account> accounts;
    };
    struct SignIn {
        std::string origin, user;
        int64_t when = 0;
    };

    static void handler(WebKitWebView*, const char* kind, GVariant*, gpointer);
    static gboolean fieldMessage(WebKitUserContentManager*, JSCValue*, WebKitScriptMessageReply*, gpointer);
    void requested(Tab&, GVariant*);
    void securityKeyChanged(GVariant*);
    void withdrawn(uint64_t identifier, GVariant*);
    void changed(Tab&, GVariant*);
    void unhandled(Tab&, bool create);
    void fieldEntered(Tab&, double left, double top, double right, double bottom);
    void show(Window&);
    PasskeyPromptFields fields(const Request&) const;
    Request* find(uint64_t identifier);
    Window* windowOf(uint64_t tab) const;
    Tab* tabOf(uint64_t tab) const;
    bool takePasswordSignIn(const std::string& site, const std::string& origin, const std::string& user);
    void answer(uint64_t identifier, int account, bool verified);
    void verifyFinger(uint64_t identifier);
    void verifyConditional(uint64_t identifier, uint64_t tab, size_t account);
    void stopFinger(uint64_t identifier);
    void reshow(uint64_t identifier);

    Browser& fBrowser;
    std::deque<Request> fRequests;
    std::vector<Conditional> fConditional;
    std::vector<SignIn> fSignIns;
    // The prompt each window shows, by its request.
    std::vector<std::pair<Window*, uint64_t>> fShown;
    // The request the fingerprint reader verifies for, if any.
    uint64_t fVerifying = 0;
};

} // namespace summit::desktop
