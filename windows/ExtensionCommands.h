#pragma once

#include "Browser.h"
#include "core/ExtensionBrowserData.h"
#include "core/ExtensionShortcut.h"
#include <nlohmann/json.hpp>

namespace summit::win {
// What extensions ask of the browser (#946): tabs, windows, bookmarks, history,
// search, their items in a page's menu and the keys of their commands. The
// engine's requests are those of Linux (linux/common/Extensions.cpp). Only
// ordinary windows exist for an extension.
class ExtensionCommands {
public:
    using Reply = std::function<void(const nlohmann::json&)>;
    using Call = std::function<nlohmann::json(nlohmann::json, Reply)>;
    // sync tells the engine of the windows' tabs.
    ExtensionCommands(Application&, Call, std::function<void()> sync);

    void run(const nlohmann::json& fields); // a browser command
    void historyVisited(const std::string& url);
    void bookmarksChanged();

    // A page's menu: the items of each extension, as the engine names them.
    nlohmann::json menus();
    void chooseMenuItem(uint64_t token);

    // The keys of commands.
    void refreshKeys(std::function<void()> done = {});
    const std::vector<ExtensionCommandBinding>& keys() const { return fKeys; }
    bool pressed(Window&, const MSG&);
    // Nothing for the extension's own keys; empty: none. error: why not.
    void setKeys(const ExtensionCommandBinding&, const std::optional<std::string>& keys, std::function<void(const std::wstring& error)> done);
    static std::string usedBy(const Application&, const ExtensionShortcutKeys&);

private:
    void respond(const std::string& identifier, const char* status, const std::vector<Tab*>& tabs = {}, const std::string& error = {}, const std::string& data = {});
    void window(int command, const nlohmann::json& fields);
    void data(int command, const nlohmann::json& fields);
    Window* windowNamed(const nlohmann::json& fields, const char* name) const;
    Window* current() const;
    Tab* tabNamed(uint64_t page) const;
    Application& fApp;
    Call fCall;
    std::function<void()> fSync;
    BookmarkChangeReporter fBookmarks;
    std::vector<ExtensionCommandBinding> fKeys;
};
// The keys of a WM_KEYDOWN or WM_SYSKEYDOWN as an extension's.
std::optional<ExtensionShortcutKeys> extensionKeys(const MSG&);
std::wstring extensionKeysText(const ExtensionShortcutKeys&);
}
