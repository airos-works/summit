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

#include <nlohmann/json.hpp>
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
enum class PasswordAnswer { NotNow, Save, Never };
struct PasswordSaveOffer {
    std::string site; // the origin's host, to show
    std::string user;
    bool update = false; // the user's other password is saved
    // Never: the origin goes to the profile's passwordNever (Preferences
    // lists it), and its sign-ins are not offered again.
    std::function<void(PasswordAnswer)> answer;
};

// Preferences' saved passwords, as air/OS's (BrowsingPreferences.cpp).
// Export writes them to a CSV file (url,username,password, as Firefox and
// Chrome export them) readable by the user only; done says what came of it.
void ExportPasswords(const std::string& path, std::function<void(std::string message)> done);
// Imports a Firefox or Chrome CSV export.
void ImportPasswords(const std::string& path, std::function<void(std::string message)> done);
// Password health (#423): weak and reused passwords, and with breaches
// those Have I Been Pwned knows (only 5 characters of each SHA-1 leave the
// computer). done gets the report.
void CheckPasswords(bool breaches, std::function<void(std::string report)> done);
// The CSV's rows (Passwords.cpp, also for tests); quoted fields may hold
// commas, quotes and line breaks.
std::vector<std::vector<std::string>> ParsePasswordsCSV(const std::string& text);
// A URL's origin as Summit keys saved passwords ("https://example.com", a
// port when not the scheme's own); empty for what is not http(s).
std::string PasswordOrigin(const std::string& url);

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

    // A strong password for the field for a new one that has the focus
    // (#953, core/PasswordSuggestion), in the same menu; empty in sign-in
    // forms and private windows, and where the password would not be kept.
    std::string suggestion(const Tab&) const;
    // The person takes it: it goes to the field and its repetition, and is
    // saved when the form is sent.
    void fillSuggestion(Tab&);

private:
    struct Field {
        int index = 0;
        std::string type, autocomplete, value;
        // For a new password: what the site says of it.
        std::string name, id, rules;
        int minLength = 0, maxLength = 0;
    };
    struct Form {
        std::string token, origin, host;
        int generation = 0;
        std::vector<Field> fields;
        std::vector<std::string> accounts;
        // The fields for a new password while one has the focus, and the
        // password offered for this form; taken: the person filled it in.
        std::vector<int> newFields;
        std::string suggestion;
        bool taken = false;
        bool keyring = false; // there is one to keep it in
        // The frame's message about the form, which a fill answers.
        WebKitScriptMessageReply* pending = nullptr;
        JSCValue* pendingValue = nullptr;
    };

    static gboolean message(WebKitUserContentManager*, JSCValue*, WebKitScriptMessageReply*, gpointer);
    Tab* tabFor(WebKitUserContentManager*) const;
    void focused(Tab&, const FocusMessage&);
    void submitted(Tab&);
    // Whether something about the offer changed.
    bool suggest(const Tab&, Form&, int focusedField);
    static void send(Form&, const nlohmann::json& values);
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
