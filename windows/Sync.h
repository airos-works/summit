#pragma once

#include "Browser.h"
#include "core/LocalSignIns.h"

namespace summit::win {

// UI-thread owner. The profile worker and WebKit's authenticator thread
// share only the protected sign-in store.
class WinSync {
public:
    explicit WinSync(Application&);
    ~WinSync();
    void tick();
    void configure(WKPageConfigurationRef);
    void attach(Tab&);
    void detach(Tab&);
    void navigation(Tab&);
    void settings(HWND);
    void signIns(HWND);
    sync::Service& service();
    // Where saved passwords and passkeys are.
    sync::LocalSignIns& store();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

class WindowsHello {
public:
    WindowsHello();
    ~WindowsHello();
    bool available();
    bool verify(HWND, const wchar_t* reason);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

// Dialogs always show the requesting site. A page receives only a single
// chosen entry. Closing the dialog or losing the page rejects the request.
struct ChoiceDialog {
    std::wstring title, site, action;
    std::vector<std::wstring> rows;
    HWND window = nullptr;
    bool canceled = false;
    int run(HWND);
    void cancel();
};
std::string syncDialog(HWND, sync::Service&, WindowsHello&);
// Sealed for this Windows user (DPAPI), without a prompt.
bool protect(bool seal, std::string_view in, std::string& out);
void signInsDialog(HWND, sync::LocalSignIns&, WindowsHello&);
}
