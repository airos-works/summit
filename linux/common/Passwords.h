// Summit for Linux: passwords of web forms (#487), kept in the desktop's
// Secret Service (GNOME Keyring, KWallet: Secrets.h), encrypted at rest and
// unlocked with the login. As air/OS's saved passwords after their fix: the
// form helper (resources/autofill/summit-autofill.js, also Android's) runs in
// a script world of its own in every frame, so the page's scripts cannot see
// it, call its handler or read what it fills; a form is filled only when the
// person picks an account in Summit's own interface (the address field's key
// button), and only in the frame, and origin, whose focused form it was; and
// Summit asks before it saves a password, never in private windows.
#pragma once

#include <wpe/webkit.h>

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace summit::desktop {

class Browser;
class Tab;
struct FocusMessage;

// A sign-in the person sent that the keyring does not have: the interface
// asks "Save password for site?" and answers once.
struct PasswordSaveOffer {
    std::string site; // the origin's host, to show
    std::string user;
    bool update = false; // the user's other password is saved
    std::function<void(bool save)> answer;
};

class Passwords {
public:
    explicit Passwords(Browser& browser) : fBrowser(browser) { }
    ~Passwords();

    // A page got made: its content manager gets the helper (a page opened by
    // another shares its opener's).
    void pageCreated(WebKitWebView*);
    // The tab's page loads another document, or goes: its form is gone.
    void pageChanged(Tab&);

    // The accounts saved for the login form that has (or last had) the focus
    // in the tab (none while it has no such form): the address field's key
    // button and its menu. Their change is a PasswordsChanged.
    const std::vector<std::string>& accounts(const Tab&) const;
    // The form's site, for the menu.
    std::string site(const Tab&) const;
    // The person picked an account: its password goes to the form.
    void fill(Tab&, const std::string& user);

private:
    struct Field {
        int index = 0;
        std::string type, autocomplete, value;
    };
    struct Form {
        std::string token, origin, host;
        int generation = 0;
        std::vector<Field> fields;
        std::vector<std::string> accounts;
        // The frame's message about the form, which a fill answers.
        WebKitScriptMessageReply* pending = nullptr;
        JSCValue* pendingValue = nullptr;
    };

    static gboolean message(WebKitUserContentManager*, JSCValue*, WebKitScriptMessageReply*, gpointer);
    Tab* tabFor(WebKitUserContentManager*) const;
    void focused(Tab&, const FocusMessage&);
    void submitted(Tab&);
    static void answer(WebKitScriptMessageReply*, JSCValue*, const char* text);
    void dropPending(Form&);
    void changed(Tab&);

    Browser& fBrowser;
    std::map<const Tab*, Form> fForms;
};

// The form fields a fill goes to (Passwords.cpp, also for tests): the user
// name (-1: none) and the password field, by the helper's indexes.
struct LoginFields {
    int user = -1, password = -1;
};
struct HelperField {
    int index = 0;
    std::string type, autocomplete;
};
LoginFields FindLoginFields(const std::vector<HelperField>&);

} // namespace summit::desktop
