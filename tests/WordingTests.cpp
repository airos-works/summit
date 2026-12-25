#include "core/Commands.h"
#include "core/Wording.h"
#include <iostream>
#include <string>

int main()
{
    int failures = 0;
    const auto expect = [&](std::string_view name, const std::string& wanted) {
        const auto got = summit::SentenceCase(name);
        if (got == wanted) return;
        ++failures;
        std::cerr << "\"" << name << "\": \"" << got << "\", not \"" << wanted << "\"\n";
    };
    expect("Close Other Tabs", "Close other tabs");
    expect("Copy Link with Highlight", "Copy link with highlight");
    expect("Save as PDF", "Save as PDF");
    expect("New Private Window with Tor", "New private window with Tor");
    expect("Open Pop-up Windows as Tabs", "Open pop-up windows as tabs");
    expect("Zoom with Ctrl and the Mouse Wheel", "Zoom with Ctrl and the mouse wheel");
    expect("AutoFill Settings", "AutoFill settings");
    expect("Copy as Markdown", "Copy as Markdown");
    expect("E-mail Page Address", "E-mail page address");
    expect("File \xE2\x80\xBA Install as App\xE2\x80\xA6", "File \xE2\x80\xBA Install as app\xE2\x80\xA6");
    expect("Settings", "Settings");
    expect("", "");
    // Once is enough, and no command loses more than capitals.
    for (const auto& command : summit::commands::All()) {
        const auto once = summit::SentenceCase(command.label);
        expect(once, once);
        if (once.size() != command.label.size() || once.front() != command.label.front()) {
            ++failures;
            std::cerr << "command " << command.id << ": \"" << once << "\"\n";
        }
    }
    if (!failures) std::cout << "wording: names in sentence case\n";
    return failures ? 1 : 0;
}
