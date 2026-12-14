// Summit for Linux: AutoFill of addresses and form history (AutoFill.h).
#include "AutoFill.h"

#include "Browser.h"
#include "core/ExtensionPrivacy.h"
#include "ui/PageScripts.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <ctime>

namespace summit::desktop {

using nlohmann::json;
namespace autofill = summit::autofill;

namespace {

constexpr const char* kWorld = "summit-autofill-forms";
constexpr const char* kHandler = "summitAutoFill";

// air/OS's script, its messages also saying which frame sent them (Linux's
// script messages do not): from Summit's own world, which no page can post
// from. Empty when the script posts differently now.
std::string PageScript()
{
    std::string script = summit::kAutoFillScript;
    const std::string post = "const post = (message) => handler.postMessage(JSON.stringify(message));";
    const auto at = script.find(post);
    if (at == std::string::npos) {
        g_warning("Summit: AutoFill's page script posts its messages differently now; AutoFill is off");
        return {};
    }
    script.replace(at, post.size(),
        "const post = (message) => handler.postMessage(JSON.stringify(Object.assign({}, message, "
        "{ frameOrigin: location.origin, topFrame: window === window.top })));");
    return script;
}

std::string Text(const json& object, const char* key, size_t limit = 1024)
{
    auto found = object.find(key);
    return found != object.end() && found->is_string() ? found->get<std::string>().substr(0, limit) : std::string();
}

double Number(const json& object, const char* key)
{
    auto found = object.find(key);
    return found != object.end() && found->is_number() ? found->get<double>() : 0.0;
}

std::string OriginOf(const std::string& url)
{
    const auto scheme = url.find("://");
    if (scheme == std::string::npos)
        return {};
    std::string origin = url.substr(0, url.find_first_of("/?#", scheme + 3));
    std::transform(origin.begin(), origin.end(), origin.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return origin;
}

} // namespace

AutoFill::AutoFill(Browser& browser)
    : fBrowser(browser)
    , fForms(std::make_unique<summit::FormHistory>(browser.dataDirectory() / "form-history.json", true))
{
}

AutoFill::~AutoFill()
{
    close(false);
}

void AutoFill::pageCreated(WebKitWebView* view)
{
    auto* manager = webkit_web_view_get_user_content_manager(view);
    // A page opened by another shares its manager.
    if (!manager || g_object_get_data(G_OBJECT(manager), kWorld))
        return;
    g_object_set_data(G_OBJECT(manager), kWorld, GINT_TO_POINTER(1));
    // As air/OS: the script runs while either is on (each is turned off on
    // its own in Preferences; the messages check again).
    const auto& profile = fBrowser.profile();
    if (!profile.autoFill && !profile.formHistory)
        return;
    static const std::string script = PageScript();
    if (script.empty() || !webkit_user_content_manager_register_script_message_handler_with_reply(manager, kHandler, kWorld))
        return;
    g_signal_connect(manager, "script-message-with-reply-received::summitAutoFill", G_CALLBACK(message), this);
    auto* userScript = webkit_user_script_new_for_world(script.c_str(), WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_END, kWorld, nullptr, nullptr);
    webkit_user_content_manager_add_script(manager, userScript);
    webkit_user_script_unref(userScript);
}

Tab* AutoFill::tabFor(WebKitUserContentManager* manager) const
{
    Tab* found = nullptr;
    int foundRank = -1;
    for (auto& window : fBrowser.windows()) {
        for (auto& tab : window->tabs()) {
            if (!tab->view() || webkit_web_view_get_user_content_manager(tab->view()) != manager)
                continue;
            int rank = (window->selected() == tab.get() ? 1 : 0) + (fBrowser.focusedWindow() == window.get() ? 2 : 0);
            if (rank > foundRank) {
                found = tab.get();
                foundRank = rank;
            }
        }
    }
    return found;
}

gboolean AutoFill::message(WebKitUserContentManager* manager, JSCValue* value, WebKitScriptMessageReply* reply, gpointer data)
{
    auto* self = static_cast<AutoFill*>(data);
    Tab* tab = self->tabFor(manager);
    g_autofree char* text = jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
    if (!tab || !text) {
        answer(reply, value, "");
        return TRUE;
    }
    self->handle(*tab, text, value, reply);
    return TRUE;
}

void AutoFill::answer(WebKitScriptMessageReply* reply, JSCValue* value, const std::string& text)
{
    JSCValue* result = jsc_value_new_string(jsc_value_get_context(value), text.c_str());
    webkit_script_message_reply_return_value(reply, result);
    g_object_unref(result);
}

void AutoFill::handle(Tab& tab, const std::string& text, JSCValue* value, WebKitScriptMessageReply* reply)
{
    const json body = json::parse(text, nullptr, false);
    const std::string type = body.is_object() ? Text(body, "type") : std::string();
    const std::string origin = body.is_object() ? Text(body, "frameOrigin") : std::string();
    const bool topFrame = body.is_object() && body.value("topFrame", false);
    Window& window = tab.window();
    const bool isPrivate = window.isPrivate();
    const auto& profile = fBrowser.profile();

    if (type == "leave") {
        answer(reply, value, "");
        if (fOffer && fOffer->tab == tab.id())
            close(true);
        return;
    }
    if (type == "filter") {
        answer(reply, value, "");
        if (fOffer && fOffer->tab == tab.id()) {
            fOffer->text = Text(body, "text", 200);
            show();
        }
        return;
    }
    if (type == "field") {
        // The field's passkeys (Passkeys, conditional mediation) keep it:
        // its own list comes after them in either order.
        if (fOffer && fOffer->chosen && fOffer->tab == tab.id()) {
            const double zoom = std::max(0.1, tab.zoom());
            if (std::abs(Number(body, "left") * zoom - fOffer->left) < 2 && std::abs(Number(body, "top") * zoom - fOffer->top) < 2) {
                answer(reply, value, "");
                return;
            }
        }
        // The list of another field (or of the same one again) goes first.
        close(true);
        const std::string kind = Text(body, "kind"), focused = Text(body, "field"), historyName = Text(body, "history");
        std::vector<std::string> keys;
        if (auto found = body.find("keys"); found != body.end() && found->is_array())
            for (const auto& key : *found)
                if (key.is_string() && keys.size() < 40)
                    keys.push_back(key.get<std::string>());
        // Only the top document, or a frame of the same site: another site's
        // frame (an ad) can neither place the list over the page's fields
        // nor receive what is chosen there. And only the tab that shows.
        const bool sameSite = topFrame || (!origin.empty() && origin == OriginOf(tab.url()));
        const double left = Number(body, "left"), top = Number(body, "top"), right = Number(body, "right"), bottom = Number(body, "bottom");
        if (!sameSite || window.selected() != &tab || right <= left || bottom <= top || kind == "card") {
            answer(reply, value, "");
            return;
        }
        Offer offer;
        if (kind == "address" && summit::AutoFillInForce(profile, isPrivate))
            offer.entries = autofill::AddressEntries(profile.autoFillAddresses, keys, focused);
        offer.kind = kind;
        // What was typed into fields of this name before: for any other
        // text field, and for an address field no saved address has
        // anything for. Private windows offer them too; they only never add.
        if (offer.entries.empty() && !historyName.empty() && profile.formHistory) {
            offer.entries = autofill::HistoryEntries(fForms->Values(historyName, autofill::HostOf(origin)));
            offer.kind = "history";
        }
        if (offer.entries.empty()) {
            answer(reply, value, "");
            return;
        }
        offer.serial = ++fSerial;
        offer.tab = tab.id();
        offer.reply = webkit_script_message_reply_ref(reply);
        offer.value = JSC_VALUE(g_object_ref(value));
        offer.keys = std::move(keys);
        offer.text = Text(body, "text", 200);
        // In the view's pixels: the page's are zoomed.
        const double zoom = std::max(0.1, tab.zoom());
        offer.left = left * zoom;
        offer.top = top * zoom;
        offer.right = right * zoom;
        offer.bottom = bottom * zoom;
        fOffer = std::move(offer);
        show();
        return;
    }
    answer(reply, value, "");
    if (type != "submit" || isPrivate)
        return;
    // Web pages and files only.
    if (!origin.starts_with("https://") && !origin.starts_with("http://") && !origin.starts_with("file://"))
        return;
    // What was typed into the form's other text fields (the script leaves out
    // passwords, autocomplete=off and card fields; FormHistory checks again).
    if (auto found = body.find("history"); profile.formHistory && found != body.end() && found->is_array()) {
        std::vector<std::pair<std::string, std::string>> values;
        for (const auto& pair : *found) {
            if (!pair.is_array() || pair.size() != 2 || !pair[0].is_string() || !pair[1].is_string())
                continue;
            values.emplace_back(pair[0].get<std::string>().substr(0, 256), pair[1].get<std::string>().substr(0, 1024));
            if (values.size() >= 50)
                break;
        }
        if (!values.empty())
            fForms->Remember(autofill::HostOf(origin), values, std::time(nullptr));
    }
    if (!summit::AutoFillInForce(profile, false))
        return;
    auto found = body.find("address");
    if (found == body.end() || !found->is_object())
        return;
    auto address = autofill::AddressFromJSON(*found);
    if (!autofill::AddressWorthSaving(address)
        || std::any_of(profile.autoFillAddresses.begin(), profile.autoFillAddresses.end(),
            [&](const AutoFillAddress& saved) { return autofill::AddressCovers(saved, address); }))
        return;
    if (!window.delegate())
        return;
    AddressSaveOffer saveOffer;
    saveOffer.site = autofill::HostOf(origin);
    saveOffer.summary = autofill::AddressName(address);
    const std::string summary = autofill::AddressSummary(address);
    if (!summary.empty())
        saveOffer.summary += (saveOffer.summary.empty() ? "" : "\n") + summary;
    Browser* browser = &fBrowser;
    saveOffer.answer = [browser, address](bool save) mutable {
        if (!save)
            return;
        address.id = autofill::NewID();
        address.added = std::time(nullptr);
        browser->profile().autoFillAddresses.push_back(address);
        browser->saveSoon();
    };
    window.delegate()->offerToSaveAddress(saveOffer);
}

void AutoFill::show()
{
    if (!fOffer)
        return;
    fOffer->shown = autofill::Filtered(fOffer->entries, fOffer->text, fOffer->kind == "history");
    Window* window = nullptr;
    for (auto& candidate : fBrowser.windows())
        if (candidate->find(fOffer->tab))
            window = candidate.get();
    if (!window || !window->delegate())
        return;
    // Nothing that fits what is typed: no list, but typing on may bring one.
    if (fOffer->shown.empty()) {
        window->delegate()->hideAutoFill();
        return;
    }
    AutoFillList list;
    list.serial = fOffer->serial;
    list.left = fOffer->left;
    list.top = fOffer->top;
    list.right = fOffer->right;
    list.bottom = fOffer->bottom;
    list.history = fOffer->kind == "history";
    for (size_t index : fOffer->shown)
        list.rows.push_back({ fOffer->entries[index].label, fOffer->entries[index].detail });
    fListTab = fOffer->tab;
    window->delegate()->showAutoFill(list);
}

void AutoFill::close(bool tellWindow)
{
    if (fOffer) {
        if (fOffer->reply) {
            answer(fOffer->reply, fOffer->value, "");
            webkit_script_message_reply_unref(fOffer->reply);
        }
        if (fOffer->value)
            g_object_unref(fOffer->value);
        fOffer.reset();
    }
    if (tellWindow && fListTab) {
        for (auto& window : fBrowser.windows())
            if (window->find(fListTab) && window->delegate())
                window->delegate()->hideAutoFill();
    }
    fListTab = 0;
}

void AutoFill::choose(uint64_t serial, size_t row)
{
    if (!fOffer || fOffer->serial != serial || row >= fOffer->shown.size())
        return;
    if (fOffer->chosen) {
        auto chosen = std::move(fOffer->chosen);
        const size_t index = fOffer->shown[row];
        close(true);
        chosen(index);
        return;
    }
    const auto& entry = fOffer->entries[fOffer->shown[row]];
    const std::string values = autofill::ValuesForKeys(entry.values, fOffer->kind, fOffer->keys);
    answer(fOffer->reply, fOffer->value, values);
    webkit_script_message_reply_unref(fOffer->reply);
    fOffer->reply = nullptr;
    close(true);
}

void AutoFill::dismiss()
{
    close(true);
}

void AutoFill::offerPasskeys(Tab& tab, double left, double top, double right, double bottom, std::vector<summit::autofill::Entry> rows,
    std::function<void(size_t)> chosen)
{
    close(true);
    if (rows.empty() || tab.window().selected() != &tab)
        return;
    Offer offer;
    offer.serial = ++fSerial;
    offer.tab = tab.id();
    offer.kind = "passkey";
    offer.entries = std::move(rows);
    offer.chosen = std::move(chosen);
    // In the view's pixels: the page's are zoomed.
    const double zoom = std::max(0.1, tab.zoom());
    offer.left = left * zoom;
    offer.top = top * zoom;
    offer.right = right * zoom;
    offer.bottom = bottom * zoom;
    fOffer = std::move(offer);
    show();
}

void AutoFill::withdrawPasskeys(uint64_t tab)
{
    if (fOffer && fOffer->tab == tab && fOffer->chosen)
        close(true);
}

void AutoFill::pageChanged(Tab& tab)
{
    if (fOffer && fOffer->tab == tab.id())
        close(true);
}

} // namespace summit::desktop
