#include "ContainerPreferences.h"
#include "FontSize.h"
#include "core/EntryProblems.h"
#include "EntryProblem.h"

#include "Chrome.h"
#include "LossAlert.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "core/ContainerRules.h"
#include <Alert.h>
#include <Button.h>
#include <CheckBox.h>
#include <ControlLook.h>
#include <Invoker.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <StringView.h>
#include <TextControl.h>
#include <interface/ColumnListView.h>
#include <interface/ColumnTypes.h>
#include <algorithm>
#include <cctype>
#include <cstdio>

namespace summit {

namespace {
constexpr uint32 kSelected = 'cpsl', kSave = 'cpsv', kCreate = 'cpcr', kDelete = 'cpdl', kClear = 'cpcl', kAddSite = 'cpas',
    kRemoveSite = 'cprs', kSiteSelected = 'cpss', kSiteEdited = 'cpse', kNewTabs = 'cpnt', kChoice = 'cpch', kDeleteConfirmed = 'cpdc', kClearConfirmed = 'cpcc',
    kHistory = 'cphi', kHistoryEnds = 'cphe';
// Firefox's palette and icons (contextualIdentities), as the engine keeps them.
constexpr const char* kColors[] = { "blue", "turquoise", "green", "yellow", "orange", "red", "pink", "purple", "toolbar" };
constexpr uint32 kColorCodes[] = { 0x37adff, 0x00c79a, 0x51cd00, 0xffcb00, 0xff9f00, 0xff613d, 0xff4bda, 0xaf51f5, 0x7c7c7d };
constexpr const char* kIcons[] = { "fingerprint", "briefcase", "dollar", "cart", "circle", "gift", "vacation", "food", "fruit",
    "pet", "tree", "chill", "fence" };

rgb_color Color(uint32 rgb)
{
    return { uint8(rgb >> 16), uint8(rgb >> 8), uint8(rgb), 255 };
}

std::string Label(const std::string& name)
{
    std::string label = name;
    if (!label.empty()) label[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(label[0])));
    return label;
}

std::string Size(uint64 bytes)
{
    char text[48];
    if (bytes < 1024 * 1024) std::snprintf(text, sizeof(text), "%llu KB", (unsigned long long)((bytes + 1023) / 1024));
    else std::snprintf(text, sizeof(text), "%.1f MB", bytes / (1024.0 * 1024.0));
    return text;
}

const char* Marked(BPopUpMenu* menu)
{
    auto* item = menu->FindMarked();
    return item && item->Message() ? item->Message()->GetString("value", "") : "";
}

void Mark(BPopUpMenu* menu, const std::string& value)
{
    for (int32 i = 0; auto* item = menu->ItemAt(i); ++i)
        item->SetMarked(item->Message() && value == item->Message()->GetString("value", ""));
}
}

ContainerPreferences::ContainerPreferences(BMessenger owner, std::shared_ptr<SharedProfile> profile)
    : BGroupView("Containers", B_VERTICAL, 8)
    , fOwner(owner)
    , fProfile(std::move(profile))
{
    auto* title = new BStringView("containers-title", "Containers");
    title->SetFont(be_bold_font);
    auto* hint = new BStringView("containers-hint",
        "Each container keeps its own cookies and site data. Temporary ones are deleted when their last tab closes.");
    hint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fNewTabsMenu = new BPopUpMenu("new-tabs");
    auto* newTabs = new BMenuField("container-new-tabs", "New tabs open in:", fNewTabsMenu);
    fList = new BColumnListView("container-list", B_NAVIGABLE, B_FANCY_BORDER, true);
    fList->AddColumn(new BStringColumn("Container", Scaled(220), Scaled(80), Scaled(400), B_TRUNCATE_END), 0);
    fList->AddColumn(new BStringColumn("Color", Scaled(90), Scaled(50), Scaled(160), B_TRUNCATE_END), 1);
    fList->AddColumn(new BStringColumn("Sites", Scaled(60), Scaled(40), Scaled(120), B_TRUNCATE_END), 2);
    fList->AddColumn(new BStringColumn("Website data", Scaled(110), Scaled(60), Scaled(200), B_TRUNCATE_END), 3);
    fList->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    fList->SetSortingEnabled(false);
    fList->SetSelectionMessage(new BMessage(kSelected));
    fList->SetExplicitMinSize(ScaledListSize(470, 150));
    fName = new BTextControl("container-name", "Name:", "", nullptr);
    fColors = new BPopUpMenu("colour");
    for (size_t i = 0; i < std::size(kColors); ++i) {
        auto* choice = new BMessage(kChoice);
        choice->AddString("value", kColors[i]);
        fColors->AddItem(NewColorMenuItem(Label(kColors[i] == std::string("toolbar") ? "grey" : kColors[i]).c_str(), choice, Color(kColorCodes[i])));
    }
    fIcons = new BPopUpMenu("icon");
    for (const char* icon : kIcons) {
        auto* choice = new BMessage(kChoice);
        choice->AddString("value", icon);
        fIcons->AddItem(new BMenuItem(Label(icon).c_str(), choice));
    }
    Mark(fColors, "blue");
    Mark(fIcons, "circle");
    fSave = new BButton("container-save", "Save", new BMessage(kSave));
    fCreate = new BButton("container-create", "New container", new BMessage(kCreate));
    fDelete = new BButton("container-delete", "Delete…", new BMessage(kDelete));
    fClear = new BButton("container-clear", "Clear website data…", new BMessage(kClear));
    fData = new BStringView("container-data", "");
    fHistory = new BCheckBox("container-history", "Own history", new BMessage(kHistory));
    fHistoryHint = new BStringView("container-history-hint", " \n ");
    fHistoryHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fSites = new BColumnListView("container-sites", B_NAVIGABLE, B_FANCY_BORDER, true);
    fSites->AddColumn(new BStringColumn("Always opens here", Scaled(400), Scaled(80), Scaled(800), B_TRUNCATE_MIDDLE), 0);
    // Rows stay in the rules' order: Remove goes by the row's index.
    fSites->SetSortingEnabled(false);
    fSites->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    fSites->SetSelectionMessage(new BMessage(kSiteSelected));
    fSites->SetExplicitMinSize(ScaledListSize(470, 90));
    fSite = new BTextControl("container-site", nullptr, "", new BMessage(kAddSite));
    fSite->SetModificationMessage(new BMessage(kSiteEdited));
    fAddSite = new BButton("container-add-site", "Add site", new BMessage(kAddSite));
    fRemoveSite = new BButton("container-remove-site", "Remove", new BMessage(kRemoveSite));
    auto* sitesHint = new BStringView("container-sites-hint",
        "A site listed here (with its subdomains) always opens in this container, also from links in other containers.");
    sitesHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fWaiting = new BStringView("container-waiting", "");
    fWaiting->SetTruncation(B_TRUNCATE_END);
    BLayoutBuilder::Group<>(this)
        .SetInsets(B_USE_WINDOW_SPACING)
        .Add(title)
        .Add(hint)
        .Add(newTabs)
        .Add(fList)
        .AddGroup(B_HORIZONTAL, 8)
            .Add(fName)
            .Add(new BMenuField("container-colour", "Color:", fColors))
            .Add(new BMenuField("container-icon", "Icon:", fIcons))
        .End()
        .AddGroup(B_HORIZONTAL, 8)
            .Add(fCreate)
            .Add(fSave)
            .Add(fDelete)
            .AddGlue()
            .Add(fData)
            .Add(fClear)
        .End()
        .Add(fHistory)
        .AddGroup(B_HORIZONTAL, 0)
            .SetInsets(be_control_look->DefaultLabelSpacing() * 3, 0, 0, 0)
            .Add(fHistoryHint)
        .End()
        .Add(fSites)
        .AddGroup(B_HORIZONTAL, 8)
            .Add(fSite)
            .Add(fAddSite)
            .Add(fRemoveSite)
        .End()
        .Add(fSiteProblem = new EntryProblem("container-site-problem"))
        .Add(sitesHint)
        .Add(fWaiting)
        .AddGlue();
    fWaiting->Hide();
    ShowSelected();
}

void ContainerPreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    for (BMenu* menu : { static_cast<BMenu*>(fColors), static_cast<BMenu*>(fIcons) }) menu->SetTargetForItems(this);
    for (BButton* button : { fSave, fCreate, fDelete, fClear, fAddSite, fRemoveSite }) button->SetTarget(this);
    fList->SetTarget(this);
    fSites->SetTarget(this);
    fSite->SetTarget(this);
    fHistory->SetTarget(this);
}

void ContainerPreferences::Send(const char* action, BMessage&& fields)
{
    fields.what = kManageContainers;
    fields.AddString("action", action);
    fOwner.SendMessage(&fields);
}

const ContainerPreferences::Entry* ContainerPreferences::Selected() const
{
    for (const auto& entry : fEntries) if (entry.id == fSelected) return &entry;
    return nullptr;
}

void ContainerPreferences::ShowState(const BMessage& state)
{
    if (!state.HasMessage("container") && !state.HasInt64("new_tab_container")) return;
    std::vector<uint32> before;
    for (const auto& entry : fEntries) before.push_back(entry.id);
    fEntries.clear();
    BMessage item;
    for (int32 i = 0; state.FindMessage("container", i, &item) == B_OK; ++i) {
        Entry entry;
        entry.id = item.GetUInt32("id", 0);
        entry.name = item.GetString("name", "");
        entry.color = item.GetString("color", "blue");
        entry.icon = item.GetString("icon", "circle");
        entry.rgb = item.GetUInt32("rgb", 0);
        entry.temporary = item.GetBool("temporary", false);
        const char* site = nullptr;
        for (int32 j = 0; item.FindString("site", j, &site) == B_OK; ++j) entry.sites.push_back(site);
        if (entry.id) fEntries.push_back(std::move(entry));
    }
    // Rules from another device for a container this one does not have (#683).
    std::string waiting;
    for (int32 i = 0; state.FindMessage("waiting_rules", i, &item) == B_OK; ++i) {
        std::string sites;
        const char* site = nullptr;
        for (int32 j = 0; item.FindString("site", j, &site) == B_OK; ++j) sites += (sites.empty() ? "" : ", ") + std::string(site);
        waiting += (waiting.empty() ? "" : "\n") + ("Synced rules wait for a container named “" + std::string(item.GetString("name", "")) + "”: " + sites);
    }
    fWaiting->SetText(waiting.c_str());
    if (waiting.empty() != fWaiting->IsHidden(fWaiting)) waiting.empty() ? fWaiting->Hide() : fWaiting->Show();
    fNewTabs = state.GetInt64("new_tab_container", kNewTabsNoContainer);
    if (!Selected()) fSelected = 0;
    ShowList();
    ShowNewTabs();
    ShowSelected();
    // The data each container keeps, measured again when the list changed.
    std::vector<uint32> after;
    for (const auto& entry : fEntries) after.push_back(entry.id);
    if (!fSizesKnown || before != after) MeasureData();
}

void ContainerPreferences::MeasureData()
{
    BMessage sizes;
    sizes.AddMessenger("reply", BMessenger(this));
    Send("sizes", std::move(sizes));
}

void ContainerPreferences::ShowList()
{
    fList->Clear();
    BRow* selected = nullptr;
    for (const auto& entry : fEntries) {
        auto* row = new BRow();
        row->SetField(new BStringField((entry.name + (entry.temporary ? " (temporary)" : "")).c_str()), 0);
        row->SetField(new BStringField(Label(entry.color == "toolbar" ? "grey" : entry.color).c_str()), 1);
        row->SetField(new BStringField(std::to_string(entry.sites.size()).c_str()), 2);
        auto size = fSizes.find(entry.id);
        row->SetField(new BStringField(!fSizesKnown ? "…" : size == fSizes.end() || !size->second ? "None" : Size(size->second).c_str()), 3);
        fList->AddRow(row);
        if (entry.id == fSelected) selected = row;
    }
    if (selected) fList->SetFocusRow(selected, true);
}

void ContainerPreferences::ShowNewTabs()
{
    while (fNewTabsMenu->CountItems() > 0) delete fNewTabsMenu->RemoveItem(int32(0));
    auto add = [&](const char* label, int64 value, uint32 rgb = 0, bool colored = false) {
        auto* choice = new BMessage(kNewTabs);
        choice->AddInt64("value", value);
        auto* item = colored ? NewColorMenuItem(label, choice, Color(rgb)) : new BMenuItem(label, choice);
        item->SetMarked(value == fNewTabs);
        item->SetTarget(this);
        fNewTabsMenu->AddItem(item);
    };
    add("No container", kNewTabsNoContainer);
    add("A new temporary container", kNewTabsTemporary);
    bool separated = false;
    for (const auto& entry : fEntries) {
        if (entry.temporary) continue;
        if (!separated) { fNewTabsMenu->AddSeparatorItem(); separated = true; }
        add(entry.name.c_str(), entry.id, entry.rgb, true);
    }
    if (!fNewTabsMenu->FindMarked() && fNewTabsMenu->ItemAt(0)) fNewTabsMenu->ItemAt(0)->SetMarked(true);
}

void ContainerPreferences::ShowSelected()
{
    const auto* entry = Selected();
    fSave->SetEnabled(entry != nullptr);
    fDelete->SetEnabled(entry != nullptr);
    fClear->SetEnabled(entry != nullptr);
    fSites->Clear();
    if (entry) {
        if (std::tuple shown { entry->id, entry->name, entry->color, entry->icon }; fShown != shown) {
            fShown = std::move(shown);
            fName->SetText(entry->name.c_str());
            Mark(fColors, entry->color);
            Mark(fIcons, entry->icon);
        }
        for (const auto& site : entry->sites) {
            auto* row = new BRow();
            row->SetField(new BStringField(site.c_str()), 0);
            fSites->AddRow(row);
        }
        auto size = fSizes.find(entry->id);
        fData->SetText(!fSizesKnown ? "" : size == fSizes.end() || !size->second ? "No website data"
            : ("Website data: " + Size(size->second)).c_str());
    } else fData->SetText("");
    // It would go with its container.
    const bool lasting = entry && !entry->temporary && fProfile;
    fHistory->SetEnabled(lasting);
    fHistory->SetValue(lasting && fProfile->HasOwnHistory(entry->id) ? B_CONTROL_ON : B_CONTROL_OFF);
    fHistoryHint->SetText(lasting ? fProfile->OwnHistoryText(entry->id).c_str() : " \n ");
    fSite->SetEnabled(entry != nullptr);
    fAddSite->SetEnabled(entry != nullptr && *fSite->Text());
    fRemoveSite->SetEnabled(entry != nullptr && fSites->CurrentSelection() != nullptr);
}

// Off, with something in it: what becomes of its pages is asked first.
void ContainerPreferences::HistorySwitched()
{
    const auto* entry = Selected();
    if (!entry || !fProfile) return;
    BMessage fields;
    fields.AddUInt32("container", entry->id);
    if (fHistory->Value() == B_CONTROL_ON) {
        Send("own_history", std::move(fields));
        return;
    }
    const auto question = fProfile->EndOwnHistoryText(entry->id);
    if (question.empty()) {
        Send("end_own_history", std::move(fields));
        return;
    }
    // It stays on until the answer.
    fHistory->SetValue(B_CONTROL_ON);
    const auto text = "Turn off own history for “" + entry->name + "”?\n\n" + question;
    auto* alert = LossAlert("Turn off own history", text.c_str(), "Delete history", "Add to shared history");
    auto* answer = new BMessage(kHistoryEnds);
    answer->AddUInt32("container", entry->id);
    alert->Go(new BInvoker(answer, this));
}

void ContainerPreferences::MessageReceived(BMessage* message)
{
    switch (message->what) {
        case kHistory: HistorySwitched(); break;
        case kHistoryEnds: {
            const int32 which = message->GetInt32("which", 0);
            if (which != 1 && which != 2) break;
            BMessage fields;
            fields.AddUInt32("container", message->GetUInt32("container", 0));
            fields.AddBool("merge", which == 2);
            Send("end_own_history", std::move(fields));
            break;
        }
        case kSelected: {
            auto* row = fList->CurrentSelection();
            const int32 index = row ? fList->IndexOf(row) : -1;
            fSelected = index >= 0 && size_t(index) < fEntries.size() ? fEntries[index].id : 0;
            ShowSelected();
            break;
        }
        case kChoice: break;
        case kCreate: {
            // A new container with what the fields say. The name is made
            // up when there is none, or when the field still shows the
            // selected container's name.
            BMessage fields;
            std::string name = fName->Text();
            const auto* selected = Selected();
            if (name.empty() || (selected && name == selected->name)) name = "Container " + std::to_string(fEntries.size() + 1);
            fields.AddString("name", name.c_str());
            fields.AddString("color", Marked(fColors));
            fields.AddString("icon", Marked(fIcons));
            Send("create", std::move(fields));
            break;
        }
        case kSave: {
            const auto* entry = Selected();
            if (!entry || !*fName->Text()) break;
            BMessage fields;
            fields.AddUInt32("container", entry->id);
            fields.AddString("name", fName->Text());
            fields.AddString("color", Marked(fColors));
            fields.AddString("icon", Marked(fIcons));
            Send("update", std::move(fields));
            break;
        }
        case kDelete: {
            // Asked first: its tabs close and its data goes.
            if (const auto* entry = Selected()) {
                const auto text = "Delete the container “" + entry->name + "”? " + fProfile->DeleteContainerText(entry->id);
                auto* alert = LossAlert("Delete container", text.c_str(), "Delete");
                auto* answer = new BMessage(kDeleteConfirmed);
                answer->AddUInt32("container", entry->id);
                alert->Go(new BInvoker(answer, this));
            }
            break;
        }
        case kDeleteConfirmed:
            if (message->GetInt32("which", 0) == 1) {
                BMessage fields;
                fields.AddUInt32("container", message->GetUInt32("container", 0));
                Send("remove", std::move(fields));
            }
            break;
        case kClear: {
            if (const auto* entry = Selected()) {
                const auto text = "Clear the website data of the container “" + entry->name
                    + "”?\n\nIts cookies and the data websites keep in it are deleted. You will be signed out of the sites you use in it.";
                auto* alert = LossAlert("Clear website data", text.c_str(), "Clear");
                auto* answer = new BMessage(kClearConfirmed);
                answer->AddUInt32("container", entry->id);
                alert->Go(new BInvoker(answer, this));
            }
            break;
        }
        case kClearConfirmed: {
            if (message->GetInt32("which", 0) != 1) break;
            BMessage fields;
            fields.AddUInt32("container", message->GetUInt32("container", 0));
            fields.AddMessenger("reply", BMessenger(this));
            Send("clear_data", std::move(fields));
            break;
        }
        case kSiteEdited: fSiteProblem->Clear(fSite); ShowSelected(); break;
        case kSiteSelected: fRemoveSite->SetEnabled(Selected() && fSites->CurrentSelection()); break;
        case kAddSite: {
            const auto* entry = Selected();
            const auto host = ContainerRuleHost(fSite->Text());
            if (!entry || (*fSite->Text() && fSiteProblem->Refuse(fSite, desktop::ContainerSiteProblem(fSite->Text()))) || host.empty()) break;
            BMessage fields;
            fields.AddString("host", host.c_str());
            fields.AddUInt32("container", entry->id);
            Send("rule", std::move(fields));
            fSite->SetText("");
            break;
        }
        case kRemoveSite: {
            const auto* entry = Selected();
            auto* row = fSites->CurrentSelection();
            const int32 index = row ? fSites->IndexOf(row) : -1;
            if (!entry || index < 0 || size_t(index) >= entry->sites.size()) break;
            BMessage fields;
            fields.AddString("host", entry->sites[index].c_str());
            fields.AddUInt32("container", 0);
            Send("rule", std::move(fields));
            break;
        }
        case kNewTabs: {
            BMessage fields;
            fields.AddInt64("value", message->GetInt64("value", kNewTabsNoContainer));
            Send("new_tabs", std::move(fields));
            break;
        }
        case kContainerDataSizes: {
            fSizes.clear();
            fSizesKnown = true;
            uint32 id = 0;
            for (int32 i = 0; message->FindUInt32("container", i, &id) == B_OK; ++i) fSizes[id] = message->GetUInt64("size", i, 0);
            ShowList();
            ShowSelected();
            break;
        }
        default: BGroupView::MessageReceived(message);
    }
}

} // namespace summit
