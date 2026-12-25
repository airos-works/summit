#pragma once

#include "Browser.h"
#include <map>
#include <nlohmann/json.hpp>

namespace summit::win {
// The side panel of extensions (#1086): Firefox's sidebar_action and Chrome's
// side_panel, as on GNOME and KDE (docs/webextensions-sidebar.md). An ordinary
// window shows one at a time, between its vertical tabs and the page. Private,
// Tor and small windows have none.
class ExtensionSidebars {
public:
    using Call = std::function<nlohmann::json(nlohmann::json)>;
    ExtensionSidebars(Application&, Call);
    ~ExtensionSidebars();

    // The engine's answer to a load, which names the panel; an extension that
    // runs no more takes its panels along.
    void loaded(const std::string& extension, const std::string& name, const nlohmann::json& reply);
    void unloaded(const std::string& extension);

    // Lays the window's panel out from left and says how much room it takes; 0 for none.
    int place(Window&, int left, int top, int bottom);
    void closed(Window&);
    // F6 and Shift+F6 go through it; Tab and Escape on its Close button.
    bool key(Window&, const MSG&);

    struct Choice { std::string extension; std::wstring title; bool shown = false; };
    std::vector<Choice> choices(const Window&) const; // for the menu
    void toggle(Window&, const std::string& extension);

    // What a window's session keeps, and the panel it had: shown once its extension runs.
    std::string session(const Window&) const;
    void restore(Window&, const std::string& extension);

    // sidebarAction and sidePanel. data is JSON.
    struct Answer { const char* status = "B_OK"; std::string error, data; };
    Answer command(Window*, const std::string& extension, const std::string& method, const std::string& arguments);

    // The panel with this page went to an address of the web: a tab opens it (true).
    bool leave(const std::string& page, const std::string& url);

private:
    struct Panel;
    struct State {
        std::unique_ptr<Panel> panel;
        std::string restore;
        // What setPanel and setTitle gave the window (panel, title), and the
        // panel of the tab that is shown.
        std::map<std::string, std::pair<std::string, std::string>> given;
        std::map<std::string, std::string> tabPanels;
    };
    struct Declared { std::string url, title; };

    bool allowed(const Window&) const;
    std::pair<std::string, std::string> page(const Window&, const std::string& extension, bool withTab = true) const;
    bool open(Window&, const std::string& extension);
    void close(Window&);
    void tell(Window&, const std::string& extension, const char* event, const std::string& url);
    Panel* panel(const Window&) const;

    Application& fApp;
    Call fCall;
    std::map<std::string, Declared> fDeclared; // of the extensions that run
    std::map<HWND, State> fStates;
};
}
