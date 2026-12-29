#include "Passwords.h"
#include "FileWork.h"

#include "Browser.h"
#include "Protections.h"
#include "Secrets.h"
#include "core/OwnConnections.h"
#include "core/TestingSwitches.h"
#include "ui/PageScripts.h"
#include "core/ExtensionPrivacy.h"
#include "core/NetworkSettings.h"
#include "core/OwnRequest.h"
#include "core/PasswordHealth.h"
#include "core/PasswordSuggestion.h"

#include <curl/curl.h>
#include <fcntl.h>
#include <nlohmann/json.hpp>
#include <openssl/crypto.h>
#include <openssl/sha.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <fstream>
#include <map>
#include <sstream>
#include <thread>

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
    // It starts with the person (#614), as on air/OS.
    const std::string script = summit::WhenUserStarts({ BuiltInResource("autofill/summit-autofill.js") });
    if (script.empty() || !webkit_user_content_manager_register_script_message_handler_with_reply(manager, kHandler, kWorld))
        return;
    g_signal_connect(manager, "script-message-with-reply-received::summitAutofill", G_CALLBACK(message), this);
    auto* userScript = webkit_user_script_new_for_world(script.c_str(), WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_END, kWorld, nullptr, nullptr);
    if (summit::testing::PageScriptEnabled("passwords"))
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
        else if (type == "hide")
            self->pageChanged(*tab);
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
    int focusedField = -1;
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
        field.name = item.value("name", "");
        field.id = item.value("id", "");
        field.rules = item.value("rules", "");
        field.minLength = item.value("min", 0);
        field.maxLength = item.value("max", 0);
        if (item.value("focused", false))
            focusedField = field.index;
        fields.push_back(std::move(field));
    }
    form.fields = std::move(fields);
    if (!sameForm) {
        form.suggestion.clear();
        form.taken = form.keyring = false;
    }
    const bool offerChanged = suggest(tab, form, focusedField);
    if (sameForm || !focus.entered) {
        if (offerChanged)
            changed(tab);
        return;
    }
    const bool hadAccounts = !form.accounts.empty();
    form.accounts.clear();
    if (hadAccounts || offerChanged)
        changed(tab);
    const uint64_t tabId = tab.id();
    const std::string token = form.token, origin = form.origin;
    LookUpFormLogins(origin, [this, tabId, token, origin](std::vector<FormLogin> logins, bool available) {
        for (auto& window : fBrowser.windows()) {
            Tab* tab = window->find(tabId);
            auto it = tab ? fForms.find(tab) : fForms.end();
            if (it == fForms.end() || it->second.token != token || it->second.origin != origin)
                continue;
            it->second.accounts.clear();
            for (auto& login : logins)
                it->second.accounts.push_back(login.user);
            it->second.keyring = available;
            if (!it->second.accounts.empty() || !it->second.newFields.empty())
                changed(*tab);
        }
    });
}

bool Passwords::suggest(const Tab& tab, Form& form, int focusedField)
{
    const bool had = !form.newFields.empty();
    form.newFields.clear();
    const auto& profile = fBrowser.profile();
    // Not where it could not be kept: the person would never see it again.
    if (!tab.unrecorded() && profile.suggestPasswords && summit::SavePasswordsInForce(profile, false) && !profile.passwordNever.contains(form.origin)) {
        std::vector<summit::passwords::FormField> fields;
        for (const auto& field : form.fields)
            fields.push_back({ field.index, field.type, field.autocomplete, field.name, field.id, field.rules, field.minLength, field.maxLength });
        form.newFields = summit::passwords::NewPasswordFields(fields, focusedField);
        // The same one in the field for the repetition.
        if (!form.newFields.empty() && form.suggestion.empty())
            form.suggestion = summit::passwords::SuggestPassword(fields, form.newFields);
        if (form.suggestion.empty())
            form.newFields.clear();
    }
    return had != !form.newFields.empty();
}

std::string Passwords::suggestion(const Tab& tab) const
{
    auto it = fForms.find(&tab);
    return it == fForms.end() || !it->second.keyring || it->second.newFields.empty() ? std::string() : it->second.suggestion;
}

void Passwords::send(Form& form, const nlohmann::json& values)
{
    const std::string text = nlohmann::json { { "gen", form.generation }, { "fill", values } }.dump();
    answer(form.pending, form.pendingValue, text.c_str());
    webkit_script_message_reply_unref(form.pending);
    g_object_unref(form.pendingValue);
    form.pending = nullptr;
    form.pendingValue = nullptr;
}

void Passwords::fillSuggestion(Tab& tab)
{
    auto it = fForms.find(&tab);
    if (it == fForms.end() || !it->second.pending || it->second.newFields.empty())
        return;
    auto& form = it->second;
    nlohmann::json values = nlohmann::json::object();
    for (int index : form.newFields)
        values[std::to_string(index)] = form.suggestion;
    form.taken = true;
    send(form, values);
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
    // The suggested password was taken: it is the one, wherever it stands.
    const bool taken = form.taken && std::any_of(form.fields.begin(), form.fields.end(), [&](const Field& field) { return field.value == form.suggestion; });
    if (taken)
        password = form.suggestion;
    if (password.empty())
        return;
    // Preferences' "Offer to save passwords" (or an extension's
    // privacy.services.passwordSavingEnabled), and "Never for This Site".
    const auto& profile = fBrowser.profile();
    if (!summit::SavePasswordsInForce(profile, false) || profile.passwordNever.contains(form.origin))
        return;
    const uint64_t tabId = tab.id();
    const std::string origin = form.origin, host = form.host;
    LookUpFormLogins(origin, [this, tabId, origin, host, user, password, taken](std::vector<FormLogin> logins, bool available) {
        // Nowhere to keep it: no offer.
        if (!available)
            return;
        bool update = false;
        for (const auto& saved : logins) {
            if (saved.user == user) {
                // A sign-in with a saved password: the site may add a
                // passkey for the account without asking (Passkeys).
                if (saved.password == password) {
                    fBrowser.passkeys().notePasswordSignIn(origin, user);
                    return;
                }
                update = true;
            }
        }
        // Nobody knows a suggested password by heart: it is saved without a
        // question.
        if (taken) {
            SaveFormLogin(origin, { user, password });
            return;
        }
        for (auto& window : fBrowser.windows()) {
            Tab* tab = window->find(tabId);
            if (!tab || !window->delegate())
                continue;
            PasswordSaveOffer offer { host, user, update, [browser = &fBrowser, origin, user, password](PasswordAnswer answer) {
                if (answer == PasswordAnswer::Save)
                    SaveFormLogin(origin, { user, password });
                else if (answer == PasswordAnswer::Never) {
                    browser->profile().passwordNever.insert(origin);
                    browser->saveSoon();
                }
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
            send(form, values);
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

std::vector<std::vector<std::string>> ParsePasswordsCSV(const std::string& text)
{
    std::vector<std::vector<std::string>> rows(1);
    std::string field;
    bool quoted = false, any = false;
    for (size_t i = 0; i < text.size(); ++i) {
        const char character = text[i];
        if (quoted) {
            if (character == '"' && i + 1 < text.size() && text[i + 1] == '"') {
                field += '"';
                ++i;
            } else if (character == '"')
                quoted = false;
            else
                field += character;
        } else if (character == '"') {
            quoted = true;
            any = true;
        } else if (character == ',') {
            rows.back().push_back(field);
            field.clear();
            any = true;
        } else if (character == '\n' || character == '\r') {
            if (character == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
                ++i;
            if (any || !field.empty())
                rows.back().push_back(field);
            field.clear();
            any = false;
            rows.emplace_back();
        } else {
            field += character;
            any = true;
        }
    }
    if (any || !field.empty())
        rows.back().push_back(field);
    std::erase_if(rows, [](const std::vector<std::string>& row) { return row.empty(); });
    return rows;
}

std::string PasswordOrigin(const std::string& url)
{
    GUri* uri = g_uri_parse(url.c_str(), G_URI_FLAGS_NONE, nullptr);
    if (!uri)
        return { };
    // GUri gives the scheme in lower case.
    const std::string scheme = g_uri_get_scheme(uri) ? g_uri_get_scheme(uri) : "";
    std::string host = g_uri_get_host(uri) ? g_uri_get_host(uri) : "";
    const int port = g_uri_get_port(uri);
    g_uri_unref(uri);
    if ((scheme != "https" && scheme != "http") || host.empty())
        return { };
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return std::tolower(c); });
    if (host.find(':') != std::string::npos && host.front() != '[')
        host = "[" + host + "]";
    std::string origin = scheme + "://" + host;
    if (port > 0 && port != (scheme == "https" ? 443 : 80))
        origin += ":" + std::to_string(port);
    return origin;
}

namespace {

std::string CSVField(const std::string& value)
{
    if (value.find_first_of(",\"\r\n") == std::string::npos)
        return value;
    std::string quoted = "\"";
    for (char character : value) {
        if (character == '"')
            quoted += '"';
        quoted += character;
    }
    return quoted + "\"";
}

void Cleanse(std::vector<SavedFormLogin>& logins)
{
    for (auto& login : logins)
        OPENSSL_cleanse(login.password.data(), login.password.size());
}

// work() in a thread, done(its text) on the main loop.
void ReportInBackground(std::function<std::string()> work, std::function<void(std::string)> done)
{
    struct Job {
        std::function<void(std::string)> done;
        std::string text;
    };
    auto* job = new Job { std::move(done), { } };
    std::thread([work = std::move(work), job] {
        job->text = work();
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<Job> job(static_cast<Job*>(data));
            job->done(std::move(job->text));
        }, job);
    }).detach();
}

std::string Label(const SavedFormLogin& login)
{
    std::string site = login.origin;
    if (site.starts_with("https://"))
        site.erase(0, 8);
    return site + (login.user.empty() ? "" : " (" + login.user + ")");
}

} // namespace

void ExportPasswords(const std::string& path, std::function<void(std::string)> done)
{
    ListFormLogins([path, done = std::move(done)](std::vector<SavedFormLogin> logins, bool available) mutable {
        if (!available) {
            done("Summit could not read the keyring.");
            return;
        }
        WorkOnFile(path, [path, logins = std::move(logins)]() mutable {
            std::string csv = "url,username,password\n";
            for (const auto& login : logins)
                csv += CSVField(login.origin) + ',' + CSVField(login.user) + ',' + CSVField(login.password) + '\n';
            Cleanse(logins);
            // Readable by the user only, before anything is in it.
            const int file = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
            bool written = file >= 0 && fchmod(file, 0600) == 0;
            for (size_t offset = 0; written && offset < csv.size();) {
                const ssize_t wrote = write(file, csv.data() + offset, csv.size() - offset);
                if (wrote <= 0)
                    written = false;
                else
                    offset += static_cast<size_t>(wrote);
            }
            if (file >= 0 && close(file) != 0)
                written = false;
            OPENSSL_cleanse(csv.data(), csv.size());
            if (!written)
                return std::string("The file could not be written.");
            const size_t count = logins.size();
            return "Exported " + std::to_string(count) + (count == 1 ? " account." : " accounts.");
        }, std::move(done));
    });
}

namespace {

// Why there is nothing to import; empty: logins has them.
std::string ReadPasswordsCSV(const std::string& path, std::vector<SavedFormLogin>& logins)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return "The file could not be read.";
    std::stringstream text;
    text << file.rdbuf();
    std::string contents = text.str();
    const auto rows = ParsePasswordsCSV(contents);
    OPENSSL_cleanse(contents.data(), contents.size());
    if (rows.empty())
        return "The file is empty.";
    // Firefox: "url","username","password",...; Chrome: name,url,username,password.
    size_t urlColumn = 0, userColumn = 1, passwordColumn = 2;
    const auto& header = rows.front();
    for (size_t i = 0; i < header.size(); ++i) {
        if (header[i] == "url" || header[i] == "origin")
            urlColumn = i;
        else if (header[i] == "username" || header[i] == "login")
            userColumn = i;
        else if (header[i] == "password")
            passwordColumn = i;
    }
    for (size_t row = 1; row < rows.size(); ++row) {
        const auto& fields = rows[row];
        if (fields.size() <= std::max({ urlColumn, userColumn, passwordColumn }))
            continue;
        const auto origin = PasswordOrigin(fields[urlColumn]);
        if (!origin.empty() && !fields[passwordColumn].empty())
            logins.push_back({ origin, fields[userColumn], fields[passwordColumn] });
    }
    return logins.empty() ? "No accounts were found in the file." : "";
}

} // namespace

void ImportPasswords(const std::string& path, std::function<void(std::string)> done)
{
    auto logins = std::make_shared<std::vector<SavedFormLogin>>();
    WorkOnFile(path, [path, logins] { return ReadPasswordsCSV(path, *logins); }, [logins, done = std::move(done)](std::string problem) {
        if (!problem.empty()) {
            done(problem);
            return;
        }
        SaveFormLogins(std::move(*logins), [done](size_t saved) {
            done(saved ? "Imported " + std::to_string(saved) + (saved == 1 ? " account." : " accounts.")
                       : std::string("Nothing new was found in the file, or the keyring could not be written."));
        });
    });
}

void CheckPasswords(bool breaches, std::function<void(std::string)> done)
{
    ListFormLogins([breaches, done = std::move(done)](std::vector<SavedFormLogin> logins, bool available) mutable {
        if (!available) {
            done("Summit could not read the keyring.");
            return;
        }
        ReportInBackground([breaches, logins = std::move(logins)]() mutable {
            std::map<std::string, std::vector<std::string>> byPassword;
            std::vector<std::string> weak;
            for (const auto& login : logins) {
                if (login.password.empty())
                    continue;
                byPassword[login.password].push_back(Label(login));
                if (summit::WeakPassword(login.password))
                    weak.push_back(Label(login));
            }
            std::vector<std::string> reused, breached;
            std::string error;
            // Summit's own connections (#625): the breach check needs its switch.
            if (breaches && !summit::OwnConnectionAllowed("password-check"))
                error = summit::OwnConnectionOffText("password-check"), error.pop_back();
            for (const auto& [password, labels] : byPassword) {
                if (labels.size() > 1)
                    reused.insert(reused.end(), labels.begin(), labels.end());
                if (!breaches || !error.empty())
                    continue;
                unsigned char digest[SHA_DIGEST_LENGTH];
                SHA1(reinterpret_cast<const unsigned char*>(password.data()), password.size(), digest);
                static constexpr char hex[] = "0123456789ABCDEF";
                std::string sha1;
                for (unsigned char byte : digest) {
                    sha1 += hex[byte >> 4];
                    sha1 += hex[byte & 15];
                }
                const std::string url = "https://api.pwnedpasswords.com/range/" + sha1.substr(0, 5);
                std::string body;
                summit::network::OwnRequest request(url);
                CURL* handle = request.Handle();
                if (!handle) {
                    error = "libcurl did not start";
                    continue;
                }
                request.TimeLimit(std::chrono::seconds(30));
                curl_slist* headers = curl_slist_append(nullptr, "Add-Padding: true");
                curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers);
                request.Body(+[](char* data, size_t size, size_t count, void* out) {
                    auto* text = static_cast<std::string*>(out);
                    if (text->size() < 4 * 1024 * 1024)
                        text->append(data, size * count);
                    return size * count;
                }, &body);
                const CURLcode result = request.Perform();
                const long status = request.Status();
                curl_slist_free_all(headers);
                if (result != CURLE_OK || status != 200) {
                    error = result != CURLE_OK ? request.Error() : "the server answered " + std::to_string(status);
                    continue;
                }
                if (const unsigned long count = summit::BreachCount(body, sha1)) {
                    for (const auto& label : labels)
                        breached.push_back(label + ", seen " + std::to_string(count) + " times");
                }
            }
            Cleanse(logins);
            std::string text;
            auto section = [&](const char* title, const std::vector<std::string>& labels) {
                if (labels.empty())
                    return;
                text += std::string(title) + "\n";
                for (size_t i = 0; i < labels.size() && i < 12; ++i)
                    text += "  \u2022 " + labels[i] + "\n";
                if (labels.size() > 12)
                    text += "  and " + std::to_string(labels.size() - 12) + " more\n";
                text += "\n";
            };
            section("Found in data breaches (change these first):", breached);
            section("Used on more than one site:", reused);
            section("Weak (easy to guess):", weak);
            if (text.empty()) {
                text = logins.empty() ? "No passwords are saved."
                                      : "No weak or reused passwords were found"
                        + std::string(breaches && error.empty() ? ", and none is known from a data breach." : ".");
            }
            if (breaches && !error.empty())
                text += "\nThe breach check did not finish: " + error + ".";
            while (!text.empty() && text.back() == '\n')
                text.pop_back();
            return text;
        }, std::move(done));
    });
}

} // namespace summit::desktop
