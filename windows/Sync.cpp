#include "Sync.h"
#include "Bookmarks.h"
#include "DialogLook.h"
#include "Containers.h"
#include "FieldList.h"
#include "MainThread.h"
#include "Passwords.h"
#include "Preferences.h"

#include "DeviceTabs.h"
#include "PageTools.h"
#include "PasskeysWin.h"
#include "SinceLastVisit.h"
#include "core/Protocol.h"
#include "core/SavedDetails.h"
#include "core/SyncRecords.h"
#include "core/SyncVault.h"
#include "ui/PageScripts.h"
#include <WebKit/WKFrameInfoRef.h>
#include <WebKit/WKPageConfigurationRef.h>
#include <WebKit/WKPageFullScreenClient.h>
#include <WebKit/WKScriptMessageRef.h>
#include <WebKit/WKString.h>
#include <WebKit/WKURL.h>
#include <WebKit/WKUserContentControllerRef.h>
#include <wincrypt.h>
#include <utility>

namespace summit::win {
bool protect(bool seal, std::string_view in, std::string& out)
{
    if (in.empty() || in.size() > MAXDWORD) return false;
    DATA_BLOB source { static_cast<DWORD>(in.size()), reinterpret_cast<BYTE*>(const_cast<char*>(in.data())) };
    DATA_BLOB result {};
    // Current user only. Do not fall back to machine-wide protection, or
    // continue with an empty store after a failed DPAPI operation.
    BOOL ok = seal ? CryptProtectData(&source, L"Summit sign-ins", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &result)
                   : CryptUnprotectData(&source, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &result);
    if (!ok) return false;
    if (result.pbData) {
        out.assign(reinterpret_cast<char*>(result.pbData), result.cbData);
        SecureZeroMemory(result.pbData, result.cbData);
        LocalFree(result.pbData);
    }
    return result.cbData > 0;
}

namespace {

bool list(void* context, WinEmitPasskey emit, void* target)
{
    std::vector<sync::LocalPasskey> items;
    if (!static_cast<sync::LocalSignIns*>(context)->List(items)) return false;
    auto bytes = [](const std::string& value) { return WinPasskeyBytes {value.data(), value.size()}; };
    bool ok = true;
    for (auto& item : items) {
        auto& p = item.data;
        WinPasskey value { bytes(p.id), bytes(p.handle), bytes(p.key), bytes(p.prf), bytes(p.blob),
            p.user.c_str(), p.display.c_str(), p.created, p.hidden, item.eligible, item.backedUp };
        if (ok) ok = emit(target, p.site.c_str(), sync::Hex(p.id).c_str(), &value);
        sync::Erase(p.key);
        sync::Erase(p.prf);
        sync::Erase(p.blob);
    }
    return ok;
}

bool add(void* context, const char* site, const char* id, const WinPasskey* value)
{
    if (!site || !id || !value) return false;
    auto copy = [](WinPasskeyBytes data) { return std::string(data.data, data.size); };
    sync::LocalPasskey item { { site, copy(value->id), copy(value->handle), value->user, value->display, copy(value->key),
        copy(value->prf), copy(value->blob), value->created, value->hidden }, value->eligible, value->backedUp };
    bool ok = id == sync::Hex(item.data.id) && static_cast<sync::LocalSignIns*>(context)->Put(item);
    sync::Erase(item.data.key);
    sync::Erase(item.data.prf);
    sync::Erase(item.data.blob);
    return ok;
}

bool removeKey(void* context, const char* site, const char* id)
{
    if (!site || !id || !sync::IsHex(id, 32)) return false;
    auto nibble = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    std::string binary;
    for (size_t i = 0; i < 32; i += 2)
        binary.push_back(static_cast<char>(nibble(id[i]) * 16 + nibble(id[i + 1])));
    return static_cast<sync::LocalSignIns*>(context)->Remove(site, binary);
}

struct Engine {
    template<typename T> static T symbol(const char* name)
    {
        return reinterpret_cast<T>(GetProcAddress(GetModuleHandleW(L"WebKit2.dll"), name));
    }
    using Install = void (*)(WKUserContentControllerRef, WKStringRef, WKStringRef, WKScriptMessageHandlerCallback, const void*);
    Install install = symbol<Install>("WKSummitAddDetailsScript");
    bool (*secure)(WKPageRef) = symbol<decltype(secure)>("WKSummitHasSecureContent");
    void (*store)(const WinPasskeyStore*) = symbol<decltype(store)>("WKSummitSetPasskeyStore");
    void (*bind)(WKPageRef, WinPasskeyPrompt, void*, bool) = symbol<decltype(bind)>("WKSummitBindPasskeys");
    void (*answer)(uint64_t, int32_t, bool) = symbol<decltype(answer)>("WKSummitAnswerPasskey");
    void (*backup)(int) = symbol<decltype(backup)>("webkit_summit_passkeys_set_backup_enabled");
    bool details() const { return install && secure; }
    bool passkeys() const { return store && bind && answer && backup; }
};

std::string committed(WKPageRef page)
{
    return urlString(adopt(WKPageCopyCommittedURL(page)).get());
}

void reply(WKCompletionListenerRef listener, const std::string& response = {})
{
    if (listener) WKCompletionListenerComplete(listener, adopt(WKStringCreateWithUTF8CString(response.c_str())).get());
}

struct Pending {
    WKPageRef page = nullptr;
    ChoiceDialog dialog;
    sync::DetailOffer offer;
    Owned<WKCompletionListenerRef> listener;
    uint64_t request = 0;
    std::string origin;
    // A list's: what is typed, the entries it leaves, and the field's name.
    bool passwords = false;
    std::string text, field;
    std::vector<size_t> shown;
    ~Pending()
    {
        if (listener) reply(listener.get());
        sync::Erase(offer.login.password);
        sync::Erase(offer.card.number);
    }
};
}

struct WinSync::Impl {
    Application& app;
    Engine engine;
    WindowsHello hello;
    sync::LocalSignIns store;
    LocalCards cards;
    FormHistory forms;
    Owned<WKUserContentControllerRef> scripts;
    std::unique_ptr<sync::Service> service;
    std::shared_ptr<Pending> pending;
    // The list under a field (#968), and what it offers.
    std::shared_ptr<Pending> listed;
    FieldList fieldList;
    // The suggested passwords that were taken: saved without a question when
    // their form is sent (#953).
    std::vector<sync::Login> taken;
    std::vector<uint64_t> rejected;
    bool prompting = false;
    bool settingsOpen = false;
    uint32_t installed = 0;

    explicit Impl(Application& application)
        : app(application)
        , store(app.path.parent_path() / L"sign-ins.bin", protect)
        , cards(app.path.parent_path() / L"cards.bin", protect)
        , forms(app.path.parent_path() / L"form-history.json", true)
        , scripts(adopt(WKUserContentControllerCreate()))
    {
        installPageScripts(scripts.get(), PageKind::Ordinary);
        sync::Stores stores;
        if (engine.details()) {
            stores.forms = &forms;
            stores.available = sync::Logins;
        }
        if (engine.passkeys()) {
            stores.available |= sync::Passkeys;
            stores.enablePasskeyBackup = [this](bool on) { engine.backup(on); };
        }
        stores.read = [this](uint32_t groups, sync::Secrets& out) { return store.Read(groups, out); };
        stores.save = [this](uint32_t groups, const sync::Secrets& before, const sync::Secrets& after) {
            return store.Replace(groups, before, after);
        };
        stores.startedAgain = [this] { return store.StartedAgain(); };
        stores.merged = [this] { store.Merged(); };
        wchar_t path[32768];
        auto size = GetModuleFileNameW(nullptr, path, std::size(path));
        auto helper = fs::path(std::wstring(path, size)).replace_filename(L"summit-rclone.exe");
        // An unlock lasts until Lock or Disconnect: DPAPI keeps the vault
        // keys for this Windows user.
        stores.protect = protect;
        stores.openTabs = [this] { return tabsForSync(app); };
        stores.deviceName = "Windows computer";
        stores.platform = "windows";
        service = std::make_unique<sync::Service>(app.path.parent_path(), helper, std::move(stores));
        service->Resume();
        if (app.sinceLastVisit) app.sinceLastVisit->install(scripts.get(), engine.install);
        if (engine.passkeys()) {
            const WinPasskeyStore hooks {list, add, removeKey, &store};
            engine.store(&hooks);
        }
        // Without Sync nothing calls tick() at the start.
        refreshScripts();
    }
    ~Impl()
    {
        if (engine.passkeys()) engine.store(nullptr);
        if (scripts) WKUserContentControllerRemoveAllUserMessageHandlers(scripts.get());
        fieldList.close();
        pending.reset();
        for (auto& login : taken) sync::Erase(login.password);
        service.reset();
    }

    Window* active(WKPageRef page)
    {
        if (!page) return nullptr;
        for (const auto& window : app.windows) {
            if (window->privateMode || window->closing || window->minimized || window->hwnd != GetForegroundWindow()) continue;
            auto* tab = window->tab();
            if (tab && tab->page == page && !tab->failed) return window.get();
        }
        return nullptr;
    }

    Tab* tabOf(WKPageRef page) const
    {
        for (const auto& window : app.windows)
            for (const auto& each : window->tabs) if (page && each->page == page) return each.get();
        return nullptr;
    }

    uint32_t enabled() const
    {
        // Passwords, addresses and cards need no Sync (#935). Lock takes
        // them away with it.
        auto state = service->GetStatus();
        return state.connected && state.locked ? 0 : sync::Logins | sync::Forms;
    }

    void refreshScripts()
    {
        uint32_t groups = enabled();
        if (!engine.details() || groups == installed) return;
        installed = groups;
        WKUserContentControllerRemoveAllUserScripts(scripts.get());
        WKUserContentControllerRemoveAllUserMessageHandlers(scripts.get());
        installPageScripts(scripts.get(), PageKind::Ordinary);
        // Since Last Visit's, which is not Sync's, goes back.
        if (app.sinceLastVisit) app.sinceLastVisit->install(scripts.get(), engine.install);
        auto install = [&](bool passwords, WKScriptMessageHandlerCallback callback) {
            auto script = adopt(WKStringCreateWithUTF8CString(SavedDetailsScript(passwords, true, true).c_str()));
            auto name = wkString(passwords ? L"summitPasswords" : L"summitAutoFill");
            engine.install(scripts.get(), name.get(), script.get(), callback, this);
        };
        if (groups & sync::Logins) install(true, message<true>);
        if (groups & sync::Forms) install(false, message<false>);
    }

    template<bool passwords> static void message(WKScriptMessageRef message, WKCompletionListenerRef listener, const void* ctx)
    {
        auto& self = *static_cast<Impl*>(const_cast<void*>(ctx));
        auto frame = WKScriptMessageGetFrameInfo(message);
        auto page = frame && WKFrameInfoGetIsMainFrame(frame) ? WKFrameInfoGetPage(frame) : nullptr;
        auto body = WKScriptMessageGetBody(message);
        auto groups = self.enabled();
        if (!page || !self.active(page) || !(groups & (passwords ? sync::Logins : sync::Forms))
            || !body || WKGetTypeID(body) != WKStringGetTypeID()) return reply(listener);
        auto text = static_cast<WKStringRef>(body);
        if (WKStringGetLength(text) > 131072) return reply(listener);
        auto json = sync::Json::parse(utf8(string(text)), nullptr, false);
        if (!json.is_object()) return reply(listener);
        const auto type = json.value("type", sync::Json());
        if (type == "leave" || type == "filter") {
            if (self.listed && self.listed->page == page && self.listed->passwords == passwords) {
                if (type == "leave") self.fieldList.close();
                else if (const auto text = json.value("text", sync::Json()); text.is_string()) self.filter(text.get<std::string>());
            }
            return reply(listener);
        }
        if (self.pending || self.prompting) return reply(listener);
        auto task = std::make_shared<Pending>();
        task->page = page;
        task->passwords = passwords;
        task->offer = sync::Details(self.app.profile, *self.app.formsOf(self.tabOf(page)), groups, committed(page), self.engine.secure(page), passwords, json, true, &self.cards);
        if (task->offer.kind == sync::DetailOffer::None) return reply(listener);
        if (!task->offer.Saving()) {
            if (task->offer.SignIn() && !sync::PopulateSignIns(task->offer, self.store)) return reply(listener);
            WKRetain(listener);
            task->listener.reset(listener);
            return self.offerList(std::move(task), json);
        }
        if (self.saveSuggested(task->offer)) return reply(listener);
        self.fieldList.close();
        self.pending = std::move(task);
        self.app.setSyncTimer(USER_TIMER_MINIMUM);
        reply(listener);
    }

    bool saveSuggested(sync::DetailOffer& offer)
    {
        if (offer.kind != sync::DetailOffer::SavePassword) return false;
        const auto found = std::ranges::find_if(taken, [&](const auto& login) { return login.origin == offer.origin && login.password == offer.login.password; });
        if (found == taken.end()) return false;
        // Known already, with this name: nothing to do.
        if (!sync::PopulateSignIns(offer, store)) return true;
        if (!store.Save(offer.login)) return false;
        for (const auto& window : app.windows)
            if (!window->privateMode && !window->closing && window->hwnd == GetForegroundWindow())
                window->showToast(L"Saved the new password" + (offer.login.user.empty() ? std::wstring() : L" for " + wide(DisplayText(offer.login.user, 100))),
                    L"Saved sign-ins", [] { if (auto* app = Application::shared) showSignIns(GetActiveWindow(), *app); });
        return true;
    }

    // The entries under the field (#968); one that is chosen is filled.
    void offerList(std::shared_ptr<Pending> task, const sync::Json& message)
    {
        auto number = [&](const char* key) {
            const auto it = message.find(key);
            return it != message.end() && it->is_number() ? it->get<double>() : 0.;
        };
        auto* tab = tabOf(task->page);
        if (!tab) return;
        fieldList.close();
        const auto text = message.value("text", sync::Json());
        task->text = text.is_string() ? text.get<std::string>() : std::string();
        const auto& offer = task->offer;
        const auto rows = rowsOf(*task);
        if (rows.empty()) return;
        listed = task;
        FieldList::Actions actions;
        actions.closed = [this] { listed.reset(); };
        actions.choose = [this](size_t row) {
            auto chosen = std::exchange(listed, {});
            // Not from inside the window's message: Windows Hello may ask.
            if (chosen && row < chosen->shown.size()) onMain([task = chosen, choice = chosen->shown[row]] {
                if (auto* app = Application::shared; app && app->sync) app->sync->impl->fill(*task, int(choice));
            });
        };
        if (offer.kind == sync::DetailOffer::HistoryValue) actions.remove = [this](size_t row) {
            if (!listed || row >= listed->shown.size()) return;
            const auto entry = listed->shown[row];
            app.formsOf(tabOf(listed->page))->Remove(listed->field, listed->offer.entries[entry].match);
            listed->offer.entries.erase(listed->offer.entries.begin() + entry);
            if (listed->offer.entries.empty()) fieldList.close();
            else fieldList.update(rowsOf(*listed));
        };
        const auto field = message.value("history", sync::Json());
        task->field = field.is_string() ? field.get<std::string>() : std::string();
        fieldList.open(*tab, { number("left"), number("top"), number("right"), number("bottom") }, number("width"), rows,
            offer.kind == sync::DetailOffer::NewPassword ? L"suggestion" : offer.SignIn() ? L"saved sign-in" : offer.OfCard() ? L"saved card" : offer.kind == sync::DetailOffer::Address ? L"saved address" : L"earlier entry",
            offer.kind == sync::DetailOffer::NewPassword ? L"suggestions" : offer.SignIn() ? L"saved sign-ins" : offer.OfCard() ? L"saved cards" : offer.kind == sync::DetailOffer::Address ? L"saved addresses" : L"earlier entries",
            std::move(actions));
        if (!fieldList.isOpen()) listed.reset();
    }

    static std::vector<FieldList::Row> rowsOf(Pending& task)
    {
        task.shown = autofill::Filtered(task.offer.entries, task.text, task.offer.kind == sync::DetailOffer::HistoryValue);
        std::vector<FieldList::Row> rows;
        for (auto index : task.shown) {
            const auto& entry = task.offer.entries[index];
            rows.push_back({ entry.label.empty() ? L"Account without a username" : wide(DisplayText(entry.label, 240)), wide(DisplayText(entry.detail, 240)) });
        }
        return rows;
    }

    void filter(const std::string& text)
    {
        listed->text = text;
        fieldList.update(rowsOf(*listed));
    }

    void fill(Pending& task, int choice)
    {
        auto& offer = task.offer;
        auto* window = active(task.page);
        auto current = [&] {
            return active(task.page) && (enabled() & (offer.OfPassword() ? sync::Logins : sync::Forms))
                && offer.Matches(committed(task.page), engine.secure(task.page));
        };
        if (!window || !current()) return;
        if ((offer.SignIn() || offer.OfCard()) && hello.available()) {
            const auto before = std::exchange(prompting, true);
            const bool verified = hello.verify(window->hwnd, offer.OfCard() ? L"Fill in a saved payment card" : L"Use saved Summit sign-ins");
            prompting = before;
            if (!verified || !current()) return;
        }
        if (offer.kind == sync::DetailOffer::NewPassword) {
            if (taken.size() > 20) {
                sync::Erase(taken.front().password);
                taken.erase(taken.begin());
            }
            taken.push_back(offer.login);
        }
        auto answer = sync::FillDetail(offer, choice, store, &cards);
        reply(task.listener.get(), answer);
        task.listener.reset();
        sync::Erase(answer);
    }

    static void passkey(void* context, const WinPasskeyRequest* request)
    {
        auto& tab = *static_cast<Tab*>(context);
        auto& self = *tab.window.app.sync->impl;
        const auto id = request->identifier;
        if (request->withdrawn) {
            if (self.pending && self.pending->request == id) self.pending->dialog.cancel();
            return;
        }
        // Defer the answer until the engine has finished posting the request.
        self.app.setSyncTimer(USER_TIMER_MINIMUM);
        if (self.pending || request->conditional || request->exists || !self.active(tab.page)
            || (*request->topOrigin && std::string_view(request->topOrigin) != request->origin)
            || request->origin != ProtocolOrigin(committed(tab.page))
            || (!request->create && !request->accountCount)) {
            self.rejected.push_back(id);
            return;
        }
        auto task = std::make_shared<Pending>();
        task->page = tab.page;
        task->request = id;
        task->origin = request->origin;
        auto& dialog = task->dialog;
        dialog.site = wide(task->origin);
        if (request->create) {
            dialog.title = request->replaces ? L"Replace Summit passkey?" : L"Create a Summit passkey?";
            dialog.action = request->replaces ? L"Replace" : L"Create";
            dialog.rows.push_back(wide(DisplayText(request->user, 120)));
            dialog.site += self.service->GetStatus().BacksUpPasskeys()
                ? L"\nThis passkey can sync through your encrypted vault." : L"\nThis passkey will stay on this device.";
        } else {
            dialog.title = L"Sign in with a Summit passkey";
            dialog.action = L"Sign in";
            for (size_t i = 0; i < request->accountCount; ++i)
                dialog.rows.push_back(wide(DisplayText(request->accounts[i], 120)));
        }
        self.pending = std::move(task);
    }

    void ask(Pending& task, HWND owner)
    {
        auto& dialog = task.dialog;
        if (task.request) {
            int choice = dialog.run(owner);
            bool useHello = hello.available();
            bool verified = choice >= 0 && useHello && hello.verify(owner, L"Use this Summit passkey");
            if (dialog.canceled || (useHello && !verified) || !active(task.page)
                || task.origin != ProtocolOrigin(committed(task.page))) choice = -1;
            engine.answer(task.request, choice, verified && choice >= 0);
            return;
        }
        // A form that was sent: its details may be new.
        auto& offer = task.offer;
        auto current = [&] {
            return !dialog.canceled && active(task.page) && (enabled() & (offer.SignIn() ? sync::Logins : sync::Forms));
        };
        if (!current() || (offer.SignIn() && !sync::PopulateSignIns(offer, store))) return;
        dialog.site = wide(offer.origin);
        dialog.title = offer.SignIn() ? (offer.update ? L"Update saved password?" : L"Save password?")
            : offer.OfCard() ? (offer.update ? L"Update saved card?" : L"Save card? The security code is never saved.") : L"Save address?";
        dialog.action = offer.update ? L"Update" : L"Save";
        if (offer.SignIn()) dialog.other = L"Never for this site";
        dialog.rows.push_back(offer.summary.empty() ? L"Account without a username" : wide(DisplayText(offer.summary, 240)));
        int choice = dialog.run(owner);
        if (dialog.otherChosen) {
            app.profile.passwordNever.insert(offer.origin);
            app.schedule();
            refreshPreferences();
            return;
        }
        // Without Windows Hello: a password to save was typed just now.
        if (choice < 0 || !current()) return;
        bool ok = offer.SignIn() ? store.Save(offer.login) : offer.OfCard() ? cards.Save(offer.card) : sync::SaveAddress(offer, app.profile);
        if (ok && offer.kind == sync::DetailOffer::SaveAddress) app.schedule();
        if (!ok) showMessage(owner, L"Couldn’t save these details.", L"Summit", MB_ICONWARNING);
    }
};

WinSync::WinSync(Application& app) : impl(std::make_unique<Impl>(app)) { }
WinSync::~WinSync() { forgetCopiedSecret(); }

void WinSync::configure(WKPageConfigurationRef config)
{
    WKPageConfigurationSetUserContentController(config, impl->scripts.get());
}

void WinSync::attach(Tab& tab)
{
    if (impl->engine.passkeys()) impl->engine.bind(tab.page, Impl::passkey, &tab, impl->hello.available());
}

void WinSync::navigation(Tab& tab)
{
    if (impl->pending && impl->pending->page == tab.page && !impl->pending->offer.Saving())
        impl->pending->dialog.cancel();
    if (impl->fieldList.tabID() == tab.id) impl->fieldList.close();
}

bool WinSync::handle(const MSG& message) { return impl->fieldList.handle(message); }

void WinSync::detach(Tab& tab)
{
    if (impl->fieldList.tabID() == tab.id) impl->fieldList.close();
    if (impl->pending && impl->pending->page == tab.page) impl->pending->dialog.cancel();
    if (impl->engine.passkeys()) impl->engine.bind(tab.page, nullptr, nullptr, false);
}

void WinSync::settings(HWND owner)
{
    impl->settingsOpen = true;
    impl->app.setSyncTimer(250);
    auto url = syncDialog(owner, *impl->service, impl->hello);
    impl->settingsOpen = false;
    impl->app.setSyncTimer(USER_TIMER_MINIMUM);
    impl->refreshScripts();
    if (url.empty()) return;
    for (auto& window : impl->app.windows) {
        if (window->hwnd == owner && !window->privateMode && !window->closing) {
            window->open({ std::move(url) });
            return;
        }
    }
    impl->service->Cancel();
}

sync::Service& WinSync::service() { return *impl->service; }
sync::LocalSignIns& WinSync::store() { return impl->store; }
WindowsHello& WinSync::hello() { return impl->hello; }
LocalCards& WinSync::cards() { return impl->cards; }
FormHistory& WinSync::forms() { return impl->forms; }

void WinSync::tick()
{
    auto& app = impl->app;
    if (app.restoring) return;
    auto changed = impl->service->Process(app.profile, app.writer, app.path);
    // Keep polling only while the dialog or worker needs the UI thread.
    // Otherwise sleep until the next sync, user action or site prompt.
    auto delay = impl->service->NextPulseDelay();
    app.setSyncTimer(impl->settingsOpen ? 250 : !delay ? 0
        : static_cast<UINT>(std::clamp<int64_t>(delay->count(), 250, USER_TIMER_MAXIMUM)));
    if (changed & sync::Preferences) {
        app.profile.ApplySearchSettings();
        app.setBlocker();
    }
    if (changed & sync::Preferences) app.tools->changed();
    if (changed & (sync::Preferences | sync::History)) app.applyHardened();
    // Its rules for sites name their containers.
    if ((changed & sync::Preferences) && app.containers) app.containers->resolveRules();
    if (changed & sync::Bookmarks) app.bookmarksChanged();
    if (changed & sync::ReadingList) app.bookmarkPages->reload(kReadingListPage);
    if (changed & sync::kProfileData) app.refreshSpaces();
    if (changed & sync::kProfileData) {
        for (auto& window : app.windows) {
            if (changed & sync::Preferences)
                for (auto& tab : window->tabs) if (tab->page) tab->applyUserAgent();
            window->dismiss();
            window->invalidate();
        }
    }
    impl->refreshScripts();
    takeSentTabs(app);
    for (auto id : std::exchange(impl->rejected, {})) impl->engine.answer(id, -1, false);
    if (impl->prompting || !impl->pending) return;
    impl->prompting = true;
    auto& task = *impl->pending;
    auto* window = impl->active(task.page);
    if (window && !task.dialog.canceled) impl->ask(task, window->hwnd);
    else if (task.request) impl->engine.answer(task.request, -1, false);
    impl->pending.reset();
    impl->prompting = false;
}
}
