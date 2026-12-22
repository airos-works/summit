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
    // The manager with the question about this package.
    void install(Window&, const fs::path& package);
private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
}
