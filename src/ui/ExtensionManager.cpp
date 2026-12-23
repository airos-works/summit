#include "ExtensionManager.h"
#if SUMMIT_MODERN_WEBKIT
#include "ExtensionInstaller.h"
#include "Messages.h"
#include "core/ExtensionManagement.h"
#include "core/ExtensionPackage.h"
#include <nlohmann/json.hpp>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <WebKit/WebKitContext.h>
#include <WebKit/WebKitView.h>
#include <CardLayout.h>
#include <CardView.h>
#include <Alert.h>
#include <Bitmap.h>
#include <Button.h>
#include <DataIO.h>
#include <TranslationUtils.h>
#include <CheckBox.h>
#include <FilePanel.h>
#include <GroupView.h>
#include <Invoker.h>
#include <LayoutBuilder.h>
#include <ListItem.h>
#include <ListView.h>
#include <Message.h>
#include <ScrollView.h>
#include <String.h>
#include <StringView.h>
#include <TextView.h>
#include <TextControl.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <ctime>

namespace summit {
namespace {
constexpr uint32 choosePackage = 'exfp', selectEntry = 'exse', pinnedToggled = 'expt', privateToggled = 'exvt',
    autoUpdateToggled = 'exat', removeConfirmed = 'exrc', siteModeChosen = 'exsm', siteAllow = 'exsw', siteRemove = 'exsx',
    userScriptsToggled = 'exus', siteSelected = 'exsz', backFromOptions = 'exob';
std::string field(const BMessage& message, const char* name)
{
    const char* value = nullptr;
    return message.FindString(name, &value) == B_OK && value ? value : "";
}
float Scale() { return std::max(1.0f, be_plain_font->Size() / 12.0f); }
rgb_color Mix(rgb_color a, rgb_color b, float amount)
{
    auto channel = [&](uint8 x, uint8 y) { return static_cast<uint8>(x + (y - x) * amount); };
    return make_color(channel(a.red, b.red), channel(a.green, b.green), channel(a.blue, b.blue));
}
// An extension in the list: its icon and its name, dimmed while it is off.
class Item final : public BListItem {
public:
    explicit Item(const BMessage& entry)
        : identifier(field(entry, "identifier")), name(field(entry, "name")), version(field(entry, "version"))
        , error(field(entry, "error")), notice(field(entry, "notice")), package(field(entry, "package"))
        , source(field(entry, "source")), updateNote(field(entry, "update_note")), optionsURL(field(entry, "options_url")), baseURL(field(entry, "base_url"))
        , blockReason(field(entry, "block_reason"))
    {
        entry.FindBool("block_overridden", &blockOverridden);
        entry.FindBool("enabled", &enabled);
        entry.FindBool("loaded", &loaded);
        entry.FindBool("installed", &installed);
        entry.FindBool("pinned", &pinned);
        entry.FindBool("private", &privateBrowsing);
        entry.FindBool("private_restricted", &privateNotAllowed);
        entry.FindBool("auto_update", &autoUpdate);
        entry.FindBool("update_waiting", &updateWaiting);
        entry.FindInt64("updated", &updated);
    }
    void Update(BView* owner, const BFont* font) override
    {
        BListItem::Update(owner, font);
        font_height height;
        font->GetHeight(&height);
        SetHeight(std::ceil(std::max(IconSize(), height.ascent + height.descent) + 10 * Scale()));
    }
    void DrawItem(BView* owner, BRect frame, bool) override
    {
        const rgb_color background = ui_color(IsSelected() ? B_LIST_SELECTED_BACKGROUND_COLOR : B_LIST_BACKGROUND_COLOR);
        const rgb_color text = ui_color(IsSelected() ? B_LIST_SELECTED_ITEM_TEXT_COLOR : B_LIST_ITEM_TEXT_COLOR);
        owner->SetHighColor(background);
        owner->FillRect(frame);
        const float s = Scale(), size = IconSize();
        const BRect iconFrame(frame.left + std::round(6 * s), frame.top + std::floor((frame.Height() + 1 - size) / 2),
            frame.left + std::round(6 * s) + size - 1, frame.top + std::floor((frame.Height() + 1 - size) / 2) + size - 1);
        const bool on = loaded || enabled;
        owner->SetDrawingMode(B_OP_ALPHA);
        if (icon) {
            owner->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
            if (!on) {
                owner->SetHighColor(0, 0, 0, 110);
                owner->SetBlendingMode(B_CONSTANT_ALPHA, B_ALPHA_OVERLAY);
            }
            owner->DrawBitmap(icon.get(), icon->Bounds(), iconFrame, B_FILTER_BITMAP_BILINEAR);
        } else {
            // No icon Summit can read: the name's first letter on a tile.
            owner->SetHighColor(Mix(background, text, on ? 0.22f : 0.12f));
            owner->FillRoundRect(iconFrame, 4 * s, 4 * s);
            BFont font(be_bold_font);
            font.SetSize(size * 0.55f);
            owner->SetFont(&font);
            owner->SetHighColor(Mix(background, text, on ? 0.85f : 0.5f));
            const std::string letter = name.empty() ? "?" : std::string(1, char(std::toupper(static_cast<unsigned char>(name[0]))));
            font_height height;
            font.GetHeight(&height);
            owner->DrawString(letter.c_str(), BPoint(iconFrame.left + std::floor((size - font.StringWidth(letter.c_str())) / 2),
                iconFrame.top + std::floor((size + height.ascent - height.descent) / 2)));
            owner->SetFont(be_plain_font);
        }
        owner->SetDrawingMode(B_OP_COPY);
        font_height height;
        be_plain_font->GetHeight(&height);
        owner->SetHighColor(on ? text : Mix(background, text, 0.55f));
        BString label(ExtensionDisplayText(name).c_str());
        const float left = iconFrame.right + std::round(8 * s);
        owner->TruncateString(&label, B_TRUNCATE_END, std::max(0.0f, frame.right - left - 4));
        owner->DrawString(label.String(), BPoint(left, frame.top + std::floor((frame.Height() + 1 + height.ascent - height.descent) / 2)));
    }
    static float IconSize() { return std::round(24 * Scale()); }
    std::string identifier, name, version, error, notice, package, source, updateNote, optionsURL, baseURL, blockReason;
    bool blockOverridden = false;
    bool enabled = false, loaded = false, installed = true, pinned = true, privateBrowsing = false;
    bool autoUpdate = true, updateWaiting = false, privateNotAllowed = false;
    int64 updated = 0;
    std::shared_ptr<BBitmap> icon;
};
// The extension's own icon from its package, at the screen's density.
std::shared_ptr<BBitmap> LoadIcon(const std::string& package)
{
    if (package.empty()) return nullptr;
    const int pixels = int(std::ceil(Item::IconSize() * std::max(1.0f, BWebKitDisplayScale())));
    const auto data = ExtensionIconData(package, pixels);
    if (data.empty()) return nullptr;
    BMemoryIO input(data.data(), data.size());
    std::shared_ptr<BBitmap> icon(BTranslationUtils::GetBitmap(&input));
    if (!icon || icon->InitCheck() != B_OK) return nullptr;
    return icon;
}
}
ExtensionManager::ExtensionManager(BMessenger owner, std::shared_ptr<std::atomic<unsigned>> windows)
    : BWindow(BRect(130, 90, 930, 690), "Extensions — Summit", B_TITLED_WINDOW,
        B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE)
    , fOwner(owner), fWindows(std::move(windows))
{
    ++*fWindows;
    auto* title = new BStringView("extensions-title", "Extensions");
    title->SetFont(be_bold_font);
    fAdd = new BButton("extension-add", "Add extension…", new BMessage(choosePackage));
    fShortcuts = new BButton("extension-shortcuts", "Keyboard Shortcuts…", new BMessage(kShowExtensionShortcuts));
    fShortcuts->SetToolTip("See and change the keys of the extensions' commands.");
    fCheckUpdates = new BButton("extension-check-updates", "Check for Updates", new BMessage(kExtensionCheckUpdates));
    fCheckUpdates->SetToolTip("Look for new versions of the extensions from the Chrome Web Store and Firefox Add-ons now. "
        "Summit also looks when it starts and once a day.");
    auto storeButton = [](const char* label, const char* url) {
        auto* message = new BMessage(kBrowseExtensionStore);
        message->AddString("url", url);
        return new BButton(label, label, message);
    };
    fStoreURL = new BTextControl("extension-store-url", "Store link:", "", new BMessage(kExtensionStoreInstall));
    fStoreURL->SetToolTip("Paste an extension's detail-page link from either store.");
    fStoreInstall = new BButton("extension-store-install", "Review extension…", new BMessage(kExtensionStoreInstall));
    fList = new BListView("extension-list");
    fList->SetSelectionMessage(new BMessage(selectEntry));
    auto* list = new BScrollView("extension-list-scroll", fList, 0, false, true);
    list->SetExplicitMinSize(BSize(220, 120));
    fHeading = new BStringView("extension-heading", "No extension selected");
    fHeading->SetFont(be_bold_font);
    fDetails = new BTextView("extension-details");
    fDetails->MakeEditable(false);
    fDetails->MakeSelectable(true);
    fDetails->SetWordWrap(true);
    fDetails->SetInsets(12, 12, 12, 12);
    fDetails->SetViewColor(ui_color(B_DOCUMENT_BACKGROUND_COLOR));
    fDetails->SetLowColor(fDetails->ViewColor());
    auto color = ui_color(B_DOCUMENT_TEXT_COLOR);
    fDetails->SetFontAndColor(be_plain_font, B_FONT_ALL, &color);
    auto* details = new BScrollView("extension-details-scroll", fDetails, 0, false, true);
    // All of the window fits a screen 768 pixels high.
    details->SetExplicitMinSize(BSize(420, 90));
    // It takes what the controls below leave, all of it during a review.
    details->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
    fToggle = new BButton("extension-toggle", "Enable", new BMessage(kExtensionEnable));
    fRemove = new BButton("extension-remove", "Remove", new BMessage(kExtensionRemove));
    // Open the settings in the location requested by the manifest.
    fOptions = new BButton("extension-options", "Options", new BMessage(kOpenExtensionOptions));
    fUpdate = new BButton("extension-update", "Update", new BMessage(kExtensionApproveUpdate));
    fUpdate->SetToolTip("Install the new version, with the access it asks for.");
    fAutoUpdate = new BCheckBox("extension-auto-update", "Update automatically", new BMessage(autoUpdateToggled));
    fAutoUpdate->SetToolTip("Install new versions from its store as they come out. Versions that ask for more access wait for you.");
    fPinned = new BCheckBox("extension-pinned", "Show on the toolbar", new BMessage(pinnedToggled));
    fPinned->SetToolTip("Without a toolbar button, the extension is in the menu of the toolbar's extensions button.");
    fPrivate = new BCheckBox("extension-private", "Allow in private windows", new BMessage(privateToggled));
    fPrivate->SetToolTip("The extension can then see and change the pages of private windows, "
        "and knows what you do there. Its own data is the same as in other windows.");
    // Site access (#446): Chrome's three choices; Safari's "for one day".
    auto* modes = new BPopUpMenu("site-access");
    for (auto [label, mode] : { std::pair { "When you click the extension", "click" }, std::pair { "On specific sites", "sites" },
             std::pair { "On all sites it asks for", "all" } }) {
        auto* choose = new BMessage(siteModeChosen);
        choose->AddString("mode", mode);
        modes->AddItem(new BMenuItem(label, choose));
    }
    fSiteMode = new BMenuField("extension-site-access", "Can read and change sites:", modes);
    fSites = new BListView("extension-sites");
    fSites->SetSelectionMessage(new BMessage(siteSelected));
    auto* sites = new BScrollView("extension-sites-scroll", fSites, 0, false, true);
    sites->SetExplicitMinSize(BSize(200, 64));
    sites->SetExplicitPreferredSize(BSize(B_SIZE_UNSET, 80));
    sites->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, 120));
    fSiteHost = new BTextControl("extension-site-host", "Site:", "", new BMessage(siteAllow));
    fSiteHost->SetToolTip("A site's name, like example.com");
    fSiteOneDay = new BCheckBox("extension-site-day", "For one day", new BMessage());
    fSiteAllow = new BButton("extension-site-allow", "Allow", new BMessage(siteAllow));
    fSiteRemove = new BButton("extension-site-remove", "Remove site", new BMessage(siteRemove));
    fUserScripts = new BCheckBox("extension-user-scripts", "Allow user scripts", new BMessage(userScriptsToggled));
    fUserScripts->SetToolTip("Lets it run scripts you add to it (userScripts), as Chrome's and Firefox's switch does. "
        "They can read and change the sites it has access to.");
    fSiteNote = new BStringView("extension-site-note", "");
    fSiteNote->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fSiteNote->SetTruncation(B_TRUNCATE_END);
    fSiteNote->SetExplicitMinSize(BSize(0, B_SIZE_UNSET));
    // Two lines: a long message must not make the window wider than the screen.
    fStatus = new BTextView("extension-status", B_WILL_DRAW);
    fStatus->MakeEditable(false);
    fStatus->SetWordWrap(true);
    fStatus->SetInsets(0, 0, 0, 0);
    fStatus->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
    fStatus->SetLowUIColor(B_PANEL_BACKGROUND_COLOR);
    font_height line;
    be_plain_font->GetHeight(&line);
    const float lines = 2 * std::ceil(line.ascent + line.descent + line.leading) + 2;
    fStatus->SetExplicitMinSize(BSize(100, lines));
    fStatus->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, lines));
    fFiles = new BCheckBox("extension-files", "Allow access to local files", new BMessage());
    fInstall = new BButton("extension-install", "Install", new BMessage(kExtensionApprove));
    fCancel = new BButton("extension-cancel", "Cancel installation", new BMessage(kExtensionCancel));
    fApproval = new BGroupView(B_VERTICAL, 8);
    BLayoutBuilder::Group<>(fApproval)
        .Add(fFiles)
        .AddGroup(B_HORIZONTAL, 8).AddGlue().Add(fCancel).Add(fInstall).End();
    fCards = new BCardView("extensions-pages");
    auto* listCard = new BGroupView(B_VERTICAL, 12);
    fOptionsCard = new BGroupView(B_VERTICAL, 8);
    fOptionsTitle = new BStringView("options-heading", "");
    BLayoutBuilder::Group<>(this, B_VERTICAL, 0).Add(fCards);
    fCards->CardLayout()->AddView(listCard);
    fCards->CardLayout()->AddView(fOptionsCard);
    // The window is no taller than the lowest limit of its pages, also those not
    // shown: an empty options page would keep it at its least height.
    for (auto* card : { listCard, fOptionsCard }) card->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
    BLayoutBuilder::Group<>(fOptionsCard)
        .SetInsets(12)
        .AddGroup(B_HORIZONTAL, 12)
            .Add(new BButton("back-to-extensions", "Back to Extensions", new BMessage(backFromOptions)))
            .Add(fOptionsTitle).AddGlue().End();
    fManage = new BGroupView(B_VERTICAL, 8);
    BLayoutBuilder::Group<>(fManage)
        .AddGroup(B_HORIZONTAL, 8).Add(fToggle).Add(fRemove).Add(fUpdate).AddGlue().Add(fOptions).End()
        .Add(fPinned)
        .Add(fPrivate)
        .Add(fAutoUpdate)
        .Add(fUserScripts)
        .Add(fSiteMode)
        .Add(sites)
        .AddGroup(B_HORIZONTAL, 8).Add(fSiteHost).Add(fSiteOneDay).Add(fSiteAllow).Add(fSiteRemove).End()
        .Add(fSiteNote);
    BLayoutBuilder::Group<>(listCard)
        .SetInsets(16)
        .AddGroup(B_HORIZONTAL).Add(title).AddGlue().Add(fShortcuts).Add(fCheckUpdates).Add(fAdd).End()
        .AddGroup(B_HORIZONTAL, 8)
            .Add(storeButton("Chrome Web Store", kChromeExtensionStore))
            .Add(storeButton("Firefox Add-ons", kFirefoxExtensionStore)).AddGlue().End()
        .AddGroup(B_HORIZONTAL, 8).Add(fStoreURL).Add(fStoreInstall).End()
        .AddSplit(B_HORIZONTAL, 10)
            .Add(list, 1)
            .AddGroup(B_VERTICAL, 8, 3)
                .Add(fHeading).Add(details)
                .Add(fManage)
                .Add(fApproval)
            .End()
        .End()
        .Add(fStatus);
    fApproval->Hide();
    fUpdate->Hide();
    Render();
}
bool ExtensionManager::ShowOptions(BWebKitContext& context, const std::string& identifier, const std::string& name, const std::string& url)
{
    if (!fOptionsPage || identifier != fOptionsIdentifier || url != fOptionsURL) {
        auto* page = context.CreateExtensionView(BRect(0, 0, 479, 319), "extension-options-page", identifier.c_str(), BMessenger(this));
        if (!page || page->InitCheck() != B_OK) {
            delete page;
            return false;
        }
        CloseOptions();
        fOptionsPage = page;
        fOptionsIdentifier = identifier;
        fOptionsURL = url;
        fOptionsTitle->SetText(name.c_str());
        page->SetExplicitMinSize(BSize(160, 100));
        page->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
        fOptionsCard->GetLayout()->AddView(page);
        page->LoadURL(url.c_str());
    }
    fCards->CardLayout()->SetVisibleItem(1);
    Activate();
    return true;
}

void ExtensionManager::CloseOptions()
{
    fCards->CardLayout()->SetVisibleItem(int32(0));
    if (!fOptionsPage) return;
    fOptionsPage->RemoveSelf();
    delete fOptionsPage;
    fOptionsPage = nullptr;
    fOptionsIdentifier.clear();
    fOptionsURL.clear();
}

ExtensionManager::~ExtensionManager()
{
    fPanel.reset();
    while (auto* item = fList->RemoveItem(int32(0))) delete item;
    --*fWindows;
}
void ExtensionManager::Send(BMessage& message)
{
    message.AddMessenger("window", BMessenger(this));
    if (fOwner.SendMessage(&message, static_cast<BHandler*>(nullptr), 0) != B_OK)
        fStatus->SetText("Could not send the extension action. Please try again.");
}
bool ExtensionManager::QuitRequested()
{
    BMessage closed(kExtensionManagerClosed);
    closed.AddUInt64("generation", fGeneration);
    Send(closed);
    return true;
}
void ExtensionManager::Apply(const BMessage& state)
{
    auto* selected = dynamic_cast<Item*>(fList->ItemAt(fList->CurrentSelection()));
    const auto identifier = selected ? selected->identifier : std::string();
    while (auto* item = fList->RemoveItem(int32(0))) delete item;
    BMessage entry;
    int32 selection = -1;
    std::map<std::string, std::shared_ptr<BBitmap>> icons;
    for (int32 i = 0; state.FindMessage("entry", i, &entry) == B_OK; ++i) {
        auto* item = new Item(entry);
        // Icons are read from the package once (until it is replaced).
        const auto key = item->identifier + '\n' + item->package;
        auto known = fIcons.find(key);
        item->icon = known != fIcons.end() ? known->second : LoadIcon(item->package);
        icons[key] = item->icon;
        fList->AddItem(item);
        if (item->identifier == identifier) selection = i;
    }
    if (fOptionsPage) {
        bool loaded = false;
        for (int32 i = 0; i < fList->CountItems(); ++i) {
            auto* item = static_cast<Item*>(fList->ItemAt(i));
            if (item->identifier == fOptionsIdentifier && item->loaded && item->optionsURL == fOptionsURL) {
                loaded = true;
                break;
            }
        }
        if (!loaded) CloseOptions();
    }
    fIcons = std::move(icons);
    // Manage Extension on a store page asked for this one.
    bool chosen = false;
    if (!fSelect.empty())
        for (int32 i = 0; i < fList->CountItems(); ++i)
            if (static_cast<Item*>(fList->ItemAt(i))->identifier == fSelect) {
                selection = i;
                chosen = true;
                fSelect.clear();
            }
    if (selection < 0 && fList->CountItems()) selection = 0;
    if (selection >= 0) fList->Select(selection);
    if (chosen) {
        fList->ScrollToSelection();
        fList->MakeFocus();
    }
    state.FindBool("ready", &fReady);
    state.FindBool("import_busy", &fBusy);
    state.FindBool("approval_ready", &fApprovalReady);
    uint64 generation = 0;
    state.FindUInt64("generation", &generation);
    if (generation != fGeneration) fFiles->SetValue(B_CONTROL_OFF);
    fGeneration = generation;
    fDraftName = field(state, "draft_name");
    fDraftBody = field(state, "draft_body");
    fStatusText = field(state, "import_status");
    // An update or a removal is newer news than an earlier installation's.
    if (!field(state, "update_status").empty() && !fBusy) fStatusText = field(state, "update_status");
    if (!field(state, "removal_error").empty() && !fBusy) fStatusText = field(state, "removal_error");
    if (!field(state, "catalog_error").empty()) fStatusText = field(state, "catalog_error");
    state.FindBool("checking", &fChecking);
    Render();
}
void ExtensionManager::Render()
{
    auto* item = dynamic_cast<Item*>(fList->ItemAt(fList->CurrentSelection()));
    fAdd->SetEnabled(fReady && !fBusy);
    fStoreURL->SetEnabled(fReady && !fBusy);
    fStoreInstall->SetEnabled(fReady && !fBusy);
    fToggle->SetEnabled(fReady && !fBusy && item && item->installed);
    fRemove->SetEnabled(fReady && !fBusy && item);
    fOptions->SetEnabled(item && item->loaded && !item->optionsURL.empty());
    fToggle->SetLabel(item && (item->loaded || item->enabled) ? "Disable" : "Enable");
    fPinned->SetEnabled(fReady && !fBusy && item);
    fPinned->SetValue(item && item->pinned ? B_CONTROL_ON : B_CONTROL_OFF);
    fPrivate->SetEnabled(fReady && !fBusy && item && item->installed && !item->privateNotAllowed);
    fPrivate->SetValue(item && item->privateBrowsing && !item->privateNotAllowed ? B_CONTROL_ON : B_CONTROL_OFF);
    fAutoUpdate->SetEnabled(fReady && !fBusy && item && item->installed && !item->source.empty());
    fAutoUpdate->SetValue(item && item->autoUpdate && !item->source.empty() ? B_CONTROL_ON : B_CONTROL_OFF);
    fCheckUpdates->SetEnabled(fReady && !fBusy && !fChecking);
    fShortcuts->SetEnabled(fReady);
    const bool waiting = item && item->updateWaiting;
    // IsHidden(itself): the window's own hiding (before Show) does not count.
    if (waiting && fUpdate->IsHidden(fUpdate)) fUpdate->Show();
    else if (!waiting && !fUpdate->IsHidden(fUpdate)) fUpdate->Hide();
    fUpdate->SetEnabled(waiting && fReady && !fBusy);
    fInstall->SetEnabled(fApprovalReady);
    fFiles->SetEnabled(fApprovalReady);
    fCancel->SetEnabled(fBusy);
    if (fBusy && fApproval->IsHidden()) fApproval->Show();
    else if (!fBusy && !fApproval->IsHidden()) fApproval->Hide();
    if (fBusy && !fManage->IsHidden(fManage)) fManage->Hide();
    else if (!fBusy && fManage->IsHidden(fManage)) fManage->Show();
    if (fBusy) {
        fHeading->SetText(fDraftName.empty() ? "Add extension" : ("Install " + fDraftName + "?").c_str());
        fDetails->SetText(fDraftBody.empty() ? fStatusText.c_str() : fDraftBody.c_str());
    } else if (item) {
        fHeading->SetText(ExtensionDisplayText(item->name).c_str());
        std::string body = "Version " + ExtensionDisplayText(item->version);
        if (item->updated > 0) {
            const time_t when = item->updated;
            struct tm local {};
            char date[64] = "";
            if (localtime_r(&when, &local) && std::strftime(date, sizeof(date), "%e %B %Y", &local))
                body += std::string(", updated on ") + (date[0] == ' ' ? date + 1 : date);
        }
        body += std::string("\n") + (item->loaded ? "Running" : item->enabled ? "Enabled, but not running" : "Disabled")
            + (item->privateBrowsing ? ", also in private windows" : "");
        if (item->source == "chrome") body += "\nFrom the Chrome Web Store";
        else if (item->source == "firefox") body += "\nFrom Firefox Add-ons";
        body += "\nIdentifier: " + ExtensionDisplayText(item->identifier);
        if (!item->installed) body += "\nThis temporary runtime could not be saved as an installation.";
        if (!item->blockReason.empty())
            body += "\n\n" + ExtensionDisplayText(item->blockReason)
                + (item->blockOverridden ? "\nYou turned it on again." : "");
        if (!item->error.empty()) body += "\n\n" + ExtensionDisplayText(item->error);
        if (!item->notice.empty()) body += "\n\n" + ExtensionDisplayText(item->notice);
        if (!item->updateNote.empty()) body += "\n\n" + item->updateNote;
        // A Chrome extension installed before Summit gave Chrome IDs
        // chrome-extension:// addresses keeps the old one, which its saved
        // data belongs to (#380): reinstalling moves it.
        if (item->baseURL.starts_with("webkit-extension://")) {
            const bool chromeID = item->identifier.size() == 32 && std::all_of(item->identifier.begin(), item->identifier.end(),
                [](char c) { return c >= 'a' && c <= 'p'; });
            if (chromeID)
                body += "\n\nThis extension still uses its old address (webkit-extension://). Pages of its own that expect "
                    "chrome-extension:// may not work. To move it, remove it and add it again; its saved data is not kept.";
        }
        // What it may do, in plain words (#446).
        if (auto manifest = ReadExtensionPackageFile(item->package, "manifest.json", 1024 * 1024)) {
            try {
                const auto parsed = nlohmann::json::parse(*manifest);
                const auto warnings = ExtensionPermissionWarnings(parsed);
                if (auto publisher = ExtensionPublisher(parsed); !publisher.empty())
                    body += "\nBy " + ExtensionDisplayText(publisher) + " (as the extension says)";
                body += "\n\nIt can:";
                for (const auto& warning : warnings) body += "\n  • " + ExtensionDisplayText(warning);
                if (warnings.empty()) body += "\n  Nothing that needs your permission.";
                body += "\nWhich sites it may read and change is set below.";
            } catch (const std::exception&) { }
        }
        body += "\n\nRemoving it deletes it with its settings and the data it saved. Disabling it keeps them.";
        fDetails->SetText(body.c_str());
    } else {
        fHeading->SetText("No extensions installed");
        fDetails->SetText("Add a CRX3, ZIP or XPI package, or an unpacked extension folder. You can review its requested access before installing it.");
    }
    fStatus->SetText(ExtensionDisplayText(fStatusText).c_str());
    const rgb_color ink = ui_color(B_PANEL_TEXT_COLOR);
    fStatus->SetFontAndColor(be_plain_font, B_FONT_ALL, &ink);
    fStatus->SetToolTip(fStatusText.c_str());
    // The engine knows a running extension's sites: ask when another is shown.
    const std::string shown = item && item->loaded && !fBusy ? item->identifier : std::string();
    if (shown != fSiteFor) {
        fSiteFor = shown;
        fSiteRequested.clear();
        fSiteGranted.clear();
        fSiteExpires.clear();
        fSitePermissions.clear();
        fSiteError.clear();
        fSiteUserScriptsRequested = false;
        if (item && !shown.empty()) {
            if (auto manifest = ReadExtensionPackageFile(item->package, "manifest.json", 1024 * 1024)) {
                try {
                    const auto parsed = nlohmann::json::parse(*manifest);
                    for (const char* key : { "permissions", "optional_permissions" })
                        if (auto list = parsed.find(key); list != parsed.end() && list->is_array())
                            for (const auto& name : *list)
                                if (name == "userScripts") fSiteUserScriptsRequested = true;
                } catch (const std::exception&) { }
            }
            RequestSiteAccess("{}");
        }
    }
    RenderSiteAccess();
}
void ExtensionManager::RequestSiteAccess(const std::string& changes)
{
    if (fSiteFor.empty()) return;
    BMessage request(kExtensionSiteAccess);
    request.AddString("extension_identifier", fSiteFor.c_str());
    request.AddString("changes", changes.c_str());
    Send(request);
}
void ExtensionManager::ApplySiteAccess(const BMessage& message)
{
    if (field(message, "extension_identifier") != fSiteFor) return;
    const int32 error = message.GetInt32("error", B_ERROR);
    if (error == B_NOT_ALLOWED) fSiteError = "It does not ask for that site.";
    else if (error != B_OK) fSiteError = "Its sites could not be changed or read.";
    else fSiteError.clear();
    if (error == B_OK) {
        try {
            const auto state = nlohmann::json::parse(field(message, "json"));
            fSiteRequested = state.value("requested", std::vector<std::string>());
            fSitePermissions = state.value("permissions", std::vector<std::string>());
            fSiteUserScriptsRequested = state.value("userScriptsRequested", fSiteUserScriptsRequested);
            fSiteGranted.clear();
            fSiteExpires.clear();
            for (const auto& granted : state.value("granted", nlohmann::json::array())) {
                fSiteGranted.push_back(granted.value("origin", std::string()));
                fSiteExpires.push_back(granted.value("expires", 0.0));
            }
        } catch (const std::exception&) {
            fSiteError = "Its sites could not be read.";
        }
    }
    RenderSiteAccess();
}
void ExtensionManager::RenderSiteAccess()
{
    const bool known = !fSiteFor.empty() && !fSiteRequested.empty();
    const auto mode = ExtensionSiteAccessMode(fSiteRequested, fSiteGranted);
    fSiteMode->SetEnabled(known && fReady);
    if (auto* menu = fSiteMode->Menu()) {
        for (int32 i = 0; i < menu->CountItems(); ++i) {
            auto* entry = menu->ItemAt(i);
            entry->SetMarked(known && entry->Message() && entry->Message()->GetString("mode", "") == mode);
        }
        if (!known) fSiteMode->MenuItem()->SetLabel(fSiteFor.empty() ? "(not running)" : "(asks for no sites)");
    }
    while (auto* entry = fSites->RemoveItem(int32(0))) delete entry;
    const auto now = static_cast<double>(std::time(nullptr)) * 1000;
    for (size_t i = 0; i < fSiteGranted.size(); ++i) {
        std::string label = fSiteGranted[i];
        if (i < fSiteExpires.size() && fSiteExpires[i] > 0) {
            const double hours = std::max(0.0, (fSiteExpires[i] - now) / 3600000);
            label += hours < 1 ? "  (less than an hour left)" : "  (" + std::to_string(int(std::ceil(hours))) + " hours left)";
        }
        fSites->AddItem(new BStringItem(ExtensionDisplayText(label).c_str()));
    }
    fSiteHost->SetEnabled(known && fReady);
    fSiteOneDay->SetEnabled(known && fReady);
    fSiteAllow->SetEnabled(known && fReady);
    fSiteRemove->SetEnabled(known && fReady && fSites->CurrentSelection() >= 0);
    fUserScripts->SetEnabled(!fSiteFor.empty() && fSiteUserScriptsRequested && fReady);
    fUserScripts->SetValue(std::find(fSitePermissions.begin(), fSitePermissions.end(), "userScripts") != fSitePermissions.end()
        ? B_CONTROL_ON : B_CONTROL_OFF);
    std::string note = fSiteError;
    if (note.empty() && known)
        note = mode == "click" ? "It gets a site when you click its button there, until you leave the site."
            : mode == "sites" ? "Only on the sites listed. On others, click its button to let it in."
            : "On every site it asks for.";
    fSiteNote->SetText(note.c_str());
}
void ExtensionManager::MessageReceived(BMessage* message)
{
    if (message->what == kExtensionsState) { Apply(*message); return; }
    if (message->what == backFromOptions) { CloseOptions(); return; }
    if (message->what == kShowExtensions) {
        CloseOptions();
        Activate();
        if (const char* identifier = message->GetString("extension_identifier", nullptr); identifier && *identifier) {
            fSelect = identifier;
            for (int32 i = 0; i < fList->CountItems(); ++i)
                if (static_cast<Item*>(fList->ItemAt(i))->identifier == fSelect) {
                    fList->Select(i);
                    fList->ScrollToSelection();
                    fList->MakeFocus();
                    fSelect.clear();
                    Render();
                    break;
                }
        }
        return;
    }
    if (message->what == kCloseExtensionManager) { Quit(); return; }
    if (message->what == selectEntry) { Render(); return; }
    if (message->what == kBrowseExtensionStore) { BMessage request(*message); Send(request); return; }
    if (message->what == kExtensionStoreInstall) {
        if (fReady && !fBusy) {
            BMessage request(kExtensionStoreInstall);
            request.AddString("url", fStoreURL->Text());
            Send(request);
        }
        return;
    }
    if (message->what == choosePackage) {
        if (!fReady || fBusy) return;
        if (!fPanel) {
            BMessenger target(this);
            BMessage selected(kExtensionSelected);
            fPanel = std::make_unique<BFilePanel>(B_OPEN_PANEL, &target, nullptr,
                B_FILE_NODE | B_DIRECTORY_NODE, false, &selected);
            fPanel->SetButtonLabel(B_DEFAULT_BUTTON, "Review extension");
            fPanel->Window()->SetTitle("Choose extension package — Summit");
        }
        fPanel->Show();
        return;
    }
    if (message->what == kExtensionSelected) {
        if (fReady && !fBusy) {
            BMessage request(*message);
            Send(request);
        }
        return;
    }
    if (message->what == kExtensionApprove || message->what == kExtensionCancel) {
        BMessage request(message->what);
        request.AddUInt64("generation", fGeneration);
        request.AddBool("allow_files", fFiles->Value() == B_CONTROL_ON);
        Send(request);
        return;
    }
    if (message->what == kOpenExtensionOptions) {
        auto* item = dynamic_cast<Item*>(fList->ItemAt(fList->CurrentSelection()));
        if (!item || item->optionsURL.empty()) return;
        BMessage request(kOpenExtensionOptions);
        request.AddString("extension_identifier", item->identifier.c_str());
        Send(request);
        return;
    }
    if (message->what == kShowExtensionShortcuts || message->what == kExtensionCheckUpdates) {
        BMessage request(message->what);
        Send(request);
        return;
    }
    if (message->what == autoUpdateToggled || message->what == kExtensionApproveUpdate) {
        auto* item = dynamic_cast<Item*>(fList->ItemAt(fList->CurrentSelection()));
        if (!item || !fReady || fBusy) { Render(); return; }
        BMessage request(message->what == autoUpdateToggled ? kExtensionSetAutoUpdate : kExtensionApproveUpdate);
        request.AddString("extension_identifier", item->identifier.c_str());
        request.AddBool("enabled", fAutoUpdate->Value() == B_CONTROL_ON);
        Send(request);
        return;
    }
    if (message->what == kExtensionRemove) {
        // Removal deletes its data too: ask first, naming it.
        auto* item = dynamic_cast<Item*>(fList->ItemAt(fList->CurrentSelection()));
        if (!item || !fReady || fBusy) return;
        const auto name = ExtensionDisplayText(item->name.empty() ? item->identifier : item->name);
        auto* alert = new BAlert("Remove extension", ("Remove \u201c" + name + "\u201d?\n\nIts settings and the data it saved "
            "in Summit are deleted. To keep them, disable it instead.").c_str(), "Cancel", "Remove", nullptr,
            B_WIDTH_AS_USUAL, B_WARNING_ALERT);
        alert->SetShortcut(0, B_ESCAPE);
        auto* confirmed = new BMessage(removeConfirmed);
        confirmed->AddString("extension_identifier", item->identifier.c_str());
        alert->Go(new BInvoker(confirmed, this));
        return;
    }
    if (message->what == removeConfirmed) {
        const char* identifier = nullptr;
        if (message->GetInt32("which", 0) != 1 || message->FindString("extension_identifier", &identifier) != B_OK
            || !fReady || fBusy) return;
        BMessage request(kExtensionRemove);
        request.AddString("extension_identifier", identifier);
        Send(request);
        return;
    }
    if (message->what == pinnedToggled || message->what == privateToggled) {
        auto* item = dynamic_cast<Item*>(fList->ItemAt(fList->CurrentSelection()));
        if (!item || !fReady || fBusy) { Render(); return; }
        const bool pinned = message->what == pinnedToggled;
        BMessage request(pinned ? kExtensionSetPinned : kExtensionSetPrivate);
        request.AddString("extension_identifier", item->identifier.c_str());
        request.AddBool(pinned ? "pinned" : "allowed", (pinned ? fPinned : fPrivate)->Value() == B_CONTROL_ON);
        Send(request);
        return;
    }
    if (message->what == kExtensionSiteAccessState) {
        ApplySiteAccess(*message);
        return;
    }
    if (message->what == siteSelected) {
        // Rebuilding the list here would drop the selection.
        fSiteRemove->SetEnabled(!fSiteFor.empty() && !fSiteRequested.empty() && fReady && fSites->CurrentSelection() >= 0);
        return;
    }
    if (message->what == siteModeChosen || message->what == siteAllow || message->what == siteRemove
        || message->what == userScriptsToggled) {
        if (fSiteFor.empty() || !fReady) return;
        nlohmann::json changes = nlohmann::json::object();
        if (message->what == userScriptsToggled)
            changes[fUserScripts->Value() == B_CONTROL_ON ? "grantPermissions" : "revokePermissions"] = { "userScripts" };
        else if (message->what == siteRemove) {
            const int32 index = fSites->CurrentSelection();
            if (index < 0 || index >= int32(fSiteGranted.size())) return;
            changes["revoke"] = { fSiteGranted[index] };
        } else if (message->what == siteAllow) {
            std::string host = fSiteHost->Text();
            if (auto scheme = host.find("://"); scheme != std::string::npos) host = host.substr(scheme + 3);
            host = host.substr(0, host.find_first_of("/:?#"));
            std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return std::tolower(c); });
            const auto patterns = ExtensionSiteGrantPatterns(fSiteRequested, host);
            if (patterns.empty()) {
                fSiteError = host.empty() ? "Enter a site, like example.com." : "It does not ask for " + host + ".";
                RenderSiteAccess();
                return;
            }
            // Leaving "all sites" for a list starts the list.
            if (ExtensionSiteAccessMode(fSiteRequested, fSiteGranted) == "all") changes["revokeAll"] = true;
            const double expires = fSiteOneDay->Value() == B_CONTROL_ON ? (static_cast<double>(std::time(nullptr)) + 86400) * 1000 : 0;
            for (const auto& pattern : patterns) changes["grant"].push_back({ { "origin", pattern }, { "expires", expires } });
            fSiteHost->SetText("");
        } else {
            const std::string mode = message->GetString("mode", "");
            changes["revokeAll"] = true;
            if (mode == "all") {
                for (const auto& pattern : fSiteRequested)
                    if (pattern.rfind("file:", 0) != 0) changes["grant"].push_back({ { "origin", pattern } });
            } else if (mode == "sites")
                fSiteError = "Add the sites it may read and change.";
        }
        RequestSiteAccess(changes.dump());
        return;
    }
    if (message->what == kExtensionEnable) {
        auto* item = dynamic_cast<Item*>(fList->ItemAt(fList->CurrentSelection()));
        if (!item || !fReady || fBusy) return;
        BMessage request(message->what);
        request.AddString("extension_identifier", item->identifier.c_str());
        request.AddBool("enabled", !(item->loaded || item->enabled));
        Send(request);
        return;
    }
    BWindow::MessageReceived(message);
}
}
#endif
