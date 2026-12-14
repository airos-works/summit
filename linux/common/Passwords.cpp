#include "Passwords.h"

#include "Browser.h"
#include "Protections.h"
#include "Secrets.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <sstream>

namespace summit::desktop {

constexpr const char* kWorld = "summit-autofill";
constexpr const char* kHandler = "summitAutofill";

namespace {

bool HasToken(const std::string& autocomplete, const std::string& token)
{
    std::istringstream words(autocomplete);
    std::string word;
    while (words >> word) {
        if (word == token)
            return true;
    }
    return false;
}

} // namespace

// The password field: the one marked current-password, else the first that
// is not marked new-password, else the first. The user name: the one marked
// username (or email), else the last text or email field before the password.
LoginFields FindLoginFields(const std::vector<HelperField>& fields)
{
    LoginFields found;
    for (const auto& field : fields) {
        if (field.type != "password")
            continue;
        if (HasToken(field.autocomplete, "current-password")) {
            found.password = field.index;
            break;
        }
        if (found.password < 0 && !HasToken(field.autocomplete, "new-password"))
            found.password = field.index;
    }
    if (found.password < 0) {
        for (const auto& field : fields) {
            if (field.type == "password") {
                found.password = field.index;
                break;
            }
        }
    }
    for (const auto& field : fields) {
        if (field.type != "password" && (HasToken(field.autocomplete, "username") || HasToken(field.autocomplete, "email"))) {
            found.user = field.index;
            return found;
        }
    }
    for (const auto& field : fields) {
        if (found.password >= 0 && field.index >= found.password)
            break;
        if (field.type == "text" || field.type == "email" || field.type == "tel")
            found.user = field.index;
    }
    return found;
}

struct FocusMessage {
    std::string token, origin;
    bool entered = false;
    int generation = 0;
    nlohmann::json fields;
};

Passwords::~Passwords()
{
    for (auto& [tab, form] : fForms)
        dropPending(form);
}

void Passwords::pageCreated(WebKitWebView* view)
{
    auto* manager = webkit_web_view_get_user_content_manager(view);
    // A page opened by another shares its manager.
    if (!manager || g_object_get_data(G_OBJECT(manager), kWorld))
        return;
    g_object_set_data(G_OBJECT(manager), kWorld, GINT_TO_POINTER(1));
    const std::string script(BuiltInResource("autofill/summit-autofill.js"));
    if (script.empty() || !webkit_user_content_manager_register_script_message_handler_with_reply(manager, kHandler, kWorld))
        return;
    g_signal_connect(manager, "script-message-with-reply-received::summitAutofill", G_CALLBACK(message), this);
    auto* userScript = webkit_user_script_new_for_world(script.c_str(), WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_END, kWorld, nullptr, nullptr);
    webkit_user_content_manager_add_script(manager, userScript);
    webkit_user_script_unref(userScript);
}

void Passwords::answer(WebKitScriptMessageReply* reply, JSCValue* value, const char* text)
{
    JSCValue* result = jsc_value_new_string(jsc_value_get_context(value), text);
    webkit_script_message_reply_return_value(reply, result);
    g_object_unref(result);
}

void Passwords::dropPending(Form& form)
{
    if (!form.pending)
        return;
    answer(form.pending, form.pendingValue, "");
    webkit_script_message_reply_unref(form.pending);
    g_object_unref(form.pendingValue);
    form.pending = nullptr;
    form.pendingValue = nullptr;
}

void Passwords::changed(Tab& tab)
{
    if (auto* delegate = tab.window().delegate())
        delegate->tabChanged(tab, PasswordsChanged);
}

// The tab the message came from: the one whose page uses the manager; of a
// page and the windows it opened (which share it), the one shown in the
// window the person uses.
Tab* Passwords::tabFor(WebKitUserContentManager* manager) const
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

gboolean Passwords::message(WebKitUserContentManager* manager, JSCValue* value, WebKitScriptMessageReply* reply, gpointer data)
{
    auto* self = static_cast<Passwords*>(data);
    gchar* text = jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
    auto body = nlohmann::json::parse(text ? text : "", nullptr, false);
    g_free(text);
    Tab* tab = self->tabFor(manager);
    if (!tab || !body.is_object()) {
        answer(reply, value, "");
        return TRUE;
    }
    const std::string type = body.value("t", "");
    const std::string token = body.value("token", "");
    if (type == "focus") {
        auto& form = self->fForms[tab];
        FocusMessage focus { token, body.value("origin", ""), body.value("entered", false), body.value("gen", 0),
            body.value("fields", nlohmann::json::array()) };
        // The message waits for a fill (or the next message of a form).
        self->dropPending(form);
        form.pending = webkit_script_message_reply_ref(reply);
        form.pendingValue = JSC_VALUE(g_object_ref(value));
        self->focused(*tab, focus);
        return TRUE;
    }
    auto it = self->fForms.find(tab);
    if (it != self->fForms.end() && it->second.token == token) {
        auto& form = it->second;
        if (type == "value" && !tab->unrecorded()) {
            const int index = body.value("i", -1);
            for (auto& field : form.fields) {
                if (field.index == index && body.value("value", nlohmann::json()).is_string())
                    field.value = body["value"].get<std::string>();
            }
        } else if (type == "submit")
            self->submitted(*tab);
    }
    answer(reply, value, "");
    return TRUE;
}

void Passwords::focused(Tab& tab, const FocusMessage& focus)
{
    auto& form = fForms[&tab];
    GUri* uri = g_uri_parse(focus.origin.c_str(), G_URI_FLAGS_NONE, nullptr);
    const std::string scheme = uri && g_uri_get_scheme(uri) ? g_uri_get_scheme(uri) : "";
    const std::string host = uri && g_uri_get_host(uri) ? g_uri_get_host(uri) : "";
    if (uri)
        g_uri_unref(uri);
    // Opaque origins (sandboxed frames, data: documents) and pages that are
    // not on the web get nothing.
    if ((scheme != "https" && scheme != "http") || host.empty() || !focus.fields.is_array()) {
        dropPending(form);
        return;
    }
    const bool sameForm = form.token == focus.token && form.origin == focus.origin;
    form.token = focus.token;
    form.origin = focus.origin;
    form.host = host;
    form.generation = focus.generation;
    std::vector<Field> fields;
    for (const auto& item : focus.fields) {
        if (!item.is_object())
            continue;
        Field field;
        field.index = item.value("i", 0);
        field.type = item.value("type", "");
        field.autocomplete = item.value("ac", "");
        // A private window's values are never kept (nothing is saved there),
        // nor an off-the-record tab's (#345).
        field.value = tab.unrecorded() ? std::string() : item.value("value", "");
        fields.push_back(std::move(field));
    }
    form.fields = std::move(fields);
    if (sameForm || !focus.entered)
        return;
    const bool hadAccounts = !form.accounts.empty();
    form.accounts.clear();
    if (hadAccounts)
        changed(tab);
    const uint64_t tabId = tab.id();
    const std::string token = form.token, origin = form.origin;
    LookUpFormLogins(origin, [this, tabId, token, origin](std::vector<FormLogin> logins, bool) {
        for (auto& window : fBrowser.windows()) {
            Tab* tab = window->find(tabId);
            auto it = tab ? fForms.find(tab) : fForms.end();
            if (it == fForms.end() || it->second.token != token || it->second.origin != origin)
                continue;
            it->second.accounts.clear();
            for (auto& login : logins)
                it->second.accounts.push_back(login.user);
            if (!it->second.accounts.empty())
                changed(*tab);
        }
    });
}

void Passwords::submitted(Tab& tab)
{
    auto it = fForms.find(&tab);
    if (it == fForms.end() || tab.unrecorded())
        return;
    auto& form = it->second;
    std::vector<HelperField> helperFields;
    for (const auto& field : form.fields)
        helperFields.push_back({ field.index, field.type, field.autocomplete });
    const auto login = FindLoginFields(helperFields);
    std::string user, password;
    for (const auto& field : form.fields) {
        if (field.index == login.user)
            user = field.value;
        if (field.index == login.password)
            password = field.value;
    }
    // A new password of a sign-up or change form counts as the one to save.
    for (const auto& field : form.fields) {
        if (field.type == "password" && HasToken(field.autocomplete, "new-password") && !field.value.empty())
            password = field.value;
    }
    if (password.empty())
        return;
    const uint64_t tabId = tab.id();
    const std::string origin = form.origin, host = form.host;
    LookUpFormLogins(origin, [this, tabId, origin, host, user, password](std::vector<FormLogin> logins, bool available) {
        // Nowhere to keep it: no offer.
        if (!available)
            return;
        bool update = false;
        for (const auto& saved : logins) {
            if (saved.user == user) {
                if (saved.password == password)
                    return;
                update = true;
            }
        }
        for (auto& window : fBrowser.windows()) {
            Tab* tab = window->find(tabId);
            if (!tab || !window->delegate())
                continue;
            PasswordSaveOffer offer { host, user, update, [origin, user, password](bool save) {
                if (save)
                    SaveFormLogin(origin, { user, password });
            } };
            window->delegate()->offerToSavePassword(offer);
            return;
        }
    });
}

const std::vector<std::string>& Passwords::accounts(const Tab& tab) const
{
    static const std::vector<std::string> none;
    auto it = fForms.find(&tab);
    return it == fForms.end() ? none : it->second.accounts;
}

std::string Passwords::site(const Tab& tab) const
{
    auto it = fForms.find(&tab);
    return it == fForms.end() ? std::string() : it->second.host;
}

void Passwords::fill(Tab& tab, const std::string& user)
{
    auto it = fForms.find(&tab);
    if (it == fForms.end() || !it->second.pending)
        return;
    const uint64_t tabId = tab.id();
    const std::string token = it->second.token, origin = it->second.origin;
    LookUpFormLogins(origin, [this, tabId, token, origin, user](std::vector<FormLogin> logins, bool) {
        auto login = std::find_if(logins.begin(), logins.end(), [&](const FormLogin& saved) { return saved.user == user; });
        if (login == logins.end())
            return;
        for (auto& window : fBrowser.windows()) {
            Tab* tab = window->find(tabId);
            auto it = tab ? fForms.find(tab) : fForms.end();
            // Only to the frame whose form it was, while it still waits.
            if (it == fForms.end() || it->second.token != token || it->second.origin != origin || !it->second.pending)
                continue;
            auto& form = it->second;
            std::vector<HelperField> helperFields;
            for (const auto& field : form.fields)
                helperFields.push_back({ field.index, field.type, field.autocomplete });
            const auto fields = FindLoginFields(helperFields);
            nlohmann::json values = nlohmann::json::object();
            if (fields.user >= 0)
                values[std::to_string(fields.user)] = login->user;
            if (fields.password >= 0)
                values[std::to_string(fields.password)] = login->password;
            const std::string text = nlohmann::json { { "gen", form.generation }, { "fill", values } }.dump();
            answer(form.pending, form.pendingValue, text.c_str());
            webkit_script_message_reply_unref(form.pending);
            g_object_unref(form.pendingValue);
            form.pending = nullptr;
            form.pendingValue = nullptr;
            return;
        }
    });
}

void Passwords::pageChanged(Tab& tab)
{
    auto it = fForms.find(&tab);
    if (it == fForms.end())
        return;
    const bool hadAccounts = !it->second.accounts.empty();
    dropPending(it->second);
    fForms.erase(it);
    if (hadAccounts)
        changed(tab);
}

} // namespace summit::desktop
