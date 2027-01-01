// How Reader shows articles (#1366, core/ReaderLook.h): a menu in View and at
// the Reader button. One choice for all sites; the settings have it too.
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "FeatureMessages.h"
#include "SharedProfile.h"
#include "core/ReaderLook.h"
#include "core/Wording.h"
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <WebKit/WebKitView.h>

namespace summit {
void BrowserWindow::FillReaderLookMenu(BMenu* menu)
{
    menu->RemoveItems(0, menu->CountItems(), true);
    auto add = [&](const char* label, const char* part, const std::string& value, bool marked) {
        auto* message = new BMessage(kReaderLook);
        message->AddString(part, value.c_str());
        auto* item = new BMenuItem(label, message);
        item->SetMarked(marked);
        menu->AddItem(item);
        return item;
    };
    for (const auto& [id, label] : kReaderThemes) add(SentenceCase(label).c_str(), "theme", id, fReaderLook.theme == id);
    menu->AddSeparatorItem();
    for (const auto& [id, label] : kReaderFonts) add(SentenceCase(label).c_str(), "font", id, fReaderLook.font == id);
    menu->AddSeparatorItem();
    const int larger = ReaderSizeStep(fReaderLook.size, true), smaller = ReaderSizeStep(fReaderLook.size, false);
    add("Larger text", "size", std::to_string(larger), false)->SetEnabled(larger != fReaderLook.size);
    add("Smaller text", "size", std::to_string(smaller), false)->SetEnabled(smaller != fReaderLook.size);
    menu->AddSeparatorItem();
    for (const auto& [id, label] : kReaderWidths)
        add((SentenceCase(label) + " lines").c_str(), "width", id, fReaderLook.width == id);
    menu->SetTargetForItems(this);
}

void BrowserWindow::ReaderLookMessage(const BMessage& message)
{
    if (message.what == kReaderLookMenu) {
        BPoint where;
        if (message.FindPoint("where", &where) != B_OK) return;
        auto* menu = new BPopUpMenu("reader-look", false, false);
        FillReaderLookMenu(menu);
        menu->SetAsyncAutoDestruct(true);
        menu->Go(where, true, true, true);
        return;
    }
    fShared->Change([&](Profile& profile) -> uint32 {
        auto look = profile.readerLook;
        look.theme = message.GetString("theme", look.theme.c_str());
        look.font = message.GetString("font", look.font.c_str());
        look.width = message.GetString("width", look.width.c_str());
        if (const char* size = message.GetString("size", nullptr)) look.size = atoi(size);
        look = CleanReaderLook(look);
        if (look == profile.readerLook) return 0;
        profile.readerLook = look;
        return SharedProfile::kSettingsChanged;
    });
}

// The choice changed here, in another window or by sync: articles that are
// open show it at once.
void BrowserWindow::ReadReaderLook()
{
    const auto look = fShared->Read([](const Profile& profile) { return profile.readerLook; });
    const bool changed = look != fReaderLook;
    fReaderLook = look;
    if (fReaderLookMenu && (changed || !fReaderLookMenu->CountItems())) FillReaderLookMenu(fReaderLookMenu);
    if (!changed) return;
    const auto script = ReaderLookScript(look);
    for (auto& tab : fTabs)
        if (tab.view && tab.readerActive) tab.view->EvaluateJavaScriptIsolated(script.c_str(), BMessenger(), 0, tab.loadGeneration);
}
}
#endif
