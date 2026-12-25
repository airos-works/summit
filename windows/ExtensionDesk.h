#pragma once

#include "Browser.h"
#include <map>
#include <nlohmann/json.hpp>

namespace summit::win {
// What extensions use of the desktop (#946): their notifications, whether
// somebody is at the computer (chrome.idle) and the names of its fonts.
class ExtensionDesk {
public:
    using Call = std::function<nlohmann::json(nlohmann::json, std::function<void(const nlohmann::json&)>)>;
    explicit ExtensionDesk(Call);
    ~ExtensionDesk();

    void notify(const nlohmann::json& fields); // the engine's request
    void forget(const std::string& extension); // it runs no more
    // Whether an extension that runs may ask about the person.
    void watchIdle(bool);
    static std::string fonts(); // what fontSettings.getFontList() answers

private:
    static void CALLBACK tick(HWND, UINT, UINT_PTR, DWORD);
    Call fCall;
    std::map<std::pair<std::string, std::string>, uint64_t> fShown; // extension and its notification
    UINT_PTR fTimer = 0;
    DWORD fLastInput = 0;
    bool fLocked = false;
};

// A notification of Windows (WebNotifications.cpp). The calls come on the
// main thread; button -1 is the notification itself. 0: Windows refused it.
struct DeskNotification {
    std::wstring title, text, source;
    std::vector<std::wstring> buttons;
    bool silent = false;
    std::function<void(int button)> clicked;
    std::function<void(bool byPerson)> closed;
};
uint64_t showDeskNotification(DeskNotification);
void hideDeskNotification(uint64_t);
}
