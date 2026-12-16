#pragma once

#include "Browser.h"

namespace summit::win {
constexpr UINT syncExtensionTabs = WM_APP + 3;

class WinExtensions final {
public:
    explicit WinExtensions(Application&);
    ~WinExtensions();
    bool starting() const;
    void changed(Window&);
    void sync(Window&);
    void closed(Window&);
    void menu(Window&);
    void manage(Window&);
private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
}
