#if SUMMIT_MODERN_WEBKIT
#include "PageWatchPreferences.h"
#include "FeatureMessages.h"
#include "FontSize.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "core/PageWatch.h"
#include "core/Profile.h"
#include <Application.h>
#include <Button.h>
#include <DateTimeFormat.h>
#include <LayoutBuilder.h>
#include <StringView.h>
#include <interface/ColumnListView.h>
#include <interface/ColumnTypes.h>

namespace summit {
namespace {
constexpr uint32 kSelected = 'pwsl', kStop = 'pwsp';
}

PageWatchPreferences::PageWatchPreferences(std::shared_ptr<SharedProfile> profile)
    : BGroupView("watched-pages", B_VERTICAL, 6), fProfile(std::move(profile))
{
    fList = new BColumnListView("page-watches", B_NAVIGABLE, B_FANCY_BORDER, true);
    fList->AddColumn(new BStringColumn("Page", Scaled(210), Scaled(80), Scaled(800), B_TRUNCATE_MIDDLE), 0);
    fList->AddColumn(new BStringColumn("Notify me", Scaled(150), Scaled(60), Scaled(500), B_TRUNCATE_END), 1);
    fList->AddColumn(new BStringColumn("Check", Scaled(90), Scaled(50), Scaled(200), B_TRUNCATE_END), 2);
    fList->AddColumn(new BStringColumn("Last check", Scaled(120), Scaled(60), Scaled(300), B_TRUNCATE_END), 3);
    fList->AddColumn(new BStringColumn("Result", Scaled(130), Scaled(60), Scaled(400), B_TRUNCATE_END), 4);
    fList->SetSelectionMessage(new BMessage(kSelected));
    fList->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    fList->SetSortingEnabled(false);
    fList->SetExplicitMinSize(ScaledListSize(470, 90));
    fStop = new BButton("page-watch-stop", "Stop watching", new BMessage(kStop));
    fStop->SetEnabled(false);
    auto* hint = new BStringView("page-watches-hint", "Right-click a page and choose “Notify me when this page changes…”.");
    hint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    BLayoutBuilder::Group<>(this)
        .Add(fList)
        .AddGroup(B_HORIZONTAL, 8)
            .Add(hint)
            .AddGlue()
            .Add(fStop)
        .End();
}

void PageWatchPreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    fList->SetTarget(this);
    fStop->SetTarget(this);
    if (fProfile) fProfile->AddListener(BMessenger(this));
    List();
}

void PageWatchPreferences::DetachedFromWindow()
{
    if (fProfile) fProfile->RemoveListener(BMessenger(this));
    BGroupView::DetachedFromWindow();
}

void PageWatchPreferences::WindowActivated(bool active)
{
    BGroupView::WindowActivated(active);
    if (active) List();
}

void PageWatchPreferences::List()
{
    if (!fProfile) return;
    auto* row = fList->CurrentSelection();
    const int32 selected = row ? fList->IndexOf(row) : -1;
    const std::string key = selected >= 0 && size_t(selected) < fKeys.size() ? fKeys[selected] : std::string();
    auto watches = pagewatch::Watches(fProfile->SinceLastVisit()).List();
    fProfile->Read([&](const Profile& profile) {
        return std::erase_if(watches, [&](const auto& watch) { return !pagewatch::MayShow(profile, watch); });
    });
    fList->Clear();
    fKeys.clear();
    for (const auto& watch : watches) {
        BString checked;
        if (!watch.result.empty()) BDateTimeFormat().Format(checked, time_t(watch.checked), B_SHORT_DATE_FORMAT, B_SHORT_TIME_FORMAT);
        auto* entry = new BRow();
        entry->SetField(new BStringField(watch.Address().c_str()), 0);
        entry->SetField(new BStringField(pagewatch::ConditionLabel(watch.condition).c_str()), 1);
        entry->SetField(new BStringField(pagewatch::HoursLabel(watch.hours).c_str()), 2);
        entry->SetField(new BStringField(checked.String()), 3);
        entry->SetField(new BStringField(pagewatch::ResultText(watch).c_str()), 4);
        fList->AddRow(entry);
        fKeys.push_back(watch.key);
        if (watch.key == key) fList->AddToSelection(entry);
    }
    fStop->SetEnabled(fList->CurrentSelection());
}

void PageWatchPreferences::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kSelected:
        fStop->SetEnabled(fList->CurrentSelection());
        break;
    case kStop: {
        auto* row = fList->CurrentSelection();
        const int32 index = row ? fList->IndexOf(row) : -1;
        if (index < 0 || size_t(index) >= fKeys.size()) break;
        pagewatch::Watches(fProfile->SinceLastVisit()).Stop(fKeys[index]);
        List();
        be_app->PostMessage(kPageWatch);
        break;
    }
    case kProfileChanged:
        if (message->GetUInt32("changes", 0) & (SharedProfile::kSettingsChanged | SharedProfile::kHistoryCleared)) List();
        break;
    default:
        BGroupView::MessageReceived(message);
    }
}
}
#endif
