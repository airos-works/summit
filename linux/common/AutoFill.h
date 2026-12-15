// Summit for Linux: AutoFill of addresses and form history (#149), as air/OS's
// (BrowserWindowAutoFill.cpp): air/OS's page script (kAutoFillScript) runs in
// every frame, in a world of Summit's own that pages cannot see or post
// from, and recognises address fields and the ordinary text fields of forms.
// When one gets the focus, the saved addresses that fit the form (or what
// was typed into fields of that name before) are listed under it, in
// Summit's own interface, which a page cannot read or click; the chosen entry
// goes to the frame that asked, which fills its form. A form sent with a new
// address offers to save it, and its text fields add to the form history;
// private windows fill but never save. Payment cards (as air/OS's) are kept
// in the keyring (Secrets.h, without the security code), listed under card
// fields of secure pages, filled after the user confirms (a finger where
// fprintd knows one), and offered to be saved when a form sends a new one.
#pragma once

#include "core/AutoFill.h"
#include "core/FormHistory.h"
#include "core/PaymentCards.h"

#include <wpe/webkit.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace summit::desktop {

class Browser;
class Tab;

// The list under a field, for the window to show (and show again as typing
// filters it): the field's box in the view's pixels, and the rows.
struct AutoFillList {
    uint64_t serial = 0;
    double left = 0, top = 0, right = 0, bottom = 0;
    struct Row {
        std::string label, detail;
    };
    std::vector<Row> rows;
    bool history = false; // remembered values, not addresses
};

// A sent form had an address AutoFill does not have: "Save this address?";
// or a card (heading and explanation set: "Save the card Visa •••• 4242 for
// AutoFill?", with save "Update" for a saved card's new expiry or name).
struct AddressSaveOffer {
    std::string site, summary;
    std::function<void(bool save)> answer;
    std::string heading, explanation, save;
};

class AutoFill {
public:
    explicit AutoFill(Browser&);
    ~AutoFill();

    // A page got made: its content manager gets the page script.
    void pageCreated(WebKitWebView*);
    // The tab's page loads another document, or goes: its list closes.
    void pageChanged(Tab&);

    // The person chose a row of the list serial shows; or closed it
    // (Escape, a click elsewhere).
    void choose(uint64_t serial, size_t row);
    void dismiss();

    // Passkeys offered under a sign-in field (Passkeys.h, conditional
    // mediation): its rows in the same list, at the field's place in the
    // page (CSS pixels of the top frame); chosen gets the row the person
    // picks. withdrawPasskeys closes the tab's, if it shows.
    void offerPasskeys(Tab&, double left, double top, double right, double bottom, std::vector<summit::autofill::Entry> rows,
        std::function<void(size_t)> chosen);
    void withdrawPasskeys(uint64_t tab);

    // What was typed into forms (form-history.json in the profile).
    summit::FormHistory& formHistory() { return *fForms; }

private:
    struct Offer {
        uint64_t serial = 0, tab = 0;
        WebKitScriptMessageReply* reply = nullptr;
        JSCValue* value = nullptr;
        std::string kind, text;
        std::vector<std::string> keys;
        std::vector<summit::autofill::Entry> entries;
        std::vector<size_t> shown;
        double left = 0, top = 0, right = 0, bottom = 0;
        // A passkey list's: the row picked (no page reply).
        std::function<void(size_t)> chosen;
        std::string site;
        // A card was chosen: the user is asked, then its number read.
        bool confirming = false;
    };

    static gboolean message(WebKitUserContentManager*, JSCValue*, WebKitScriptMessageReply*, gpointer);
    void handle(Tab&, const std::string& body, JSCValue*, WebKitScriptMessageReply*);
    Tab* tabFor(WebKitUserContentManager*) const;
    void show();
    void close(bool tellWindow);
    static void answer(WebKitScriptMessageReply*, JSCValue*, const std::string& text);
    void offerCards(uint64_t serial, const std::string& focused);
    void fillCard(uint64_t serial, const std::string& values);
    void offerToSaveCard(Tab&, summit::AutoFillCard);

    Browser& fBrowser;
    std::unique_ptr<summit::FormHistory> fForms;
    std::optional<Offer> fOffer;
    uint64_t fSerial = 0;
    uint64_t fListTab = 0; // whose window shows the list
};

} // namespace summit::desktop
