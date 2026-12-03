// The Translate window (#334, TranslateWindow.h).
#if SUMMIT_MODERN_WEBKIT
#include "TranslateWindow.h"
#include "Messages.h"
#include "PageTranslation.h"
#include "SharedProfile.h"
#include "core/PageLanguage.h"
#include "core/Profile.h"
#include "core/TranslationModels.h"
#include <Button.h>
#include <CheckBox.h>
#include <Clipboard.h>
#include <LayoutBuilder.h>
#include <ListView.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <PopUpMenu.h>
#include <Screen.h>
#include <ScrollView.h>
#include <StringView.h>
#include <TextView.h>
#include <Window.h>
#include <algorithm>
#include <ctime>
#include <functional>
#include <map>
#include <mutex>

namespace summit {
namespace {
constexpr uint32 kFromChosen = 'twfr', kToChosen = 'twto', kSwap = 'twsw', kTranslateNow = 'twgo', kCopy = 'twcp',
    kModified = 'twmd', kDebounce = 'twdb', kHistoryOpen = 'twho', kHistoryCopy = 'twhc', kHistoryDelete = 'twhd',
    kHistoryClear = 'twhx', kHistoryKeep = 'twhk', kHistorySelected = 'twhs', kSetText = 'twst';

// Tells the window each change of the text (typing, paste, drop).
class SourceView final : public BTextView {
public:
    SourceView() : BTextView("translate-source") {}
protected:
    void InsertText(const char* text, int32 length, int32 offset, const text_run_array* runs) override
    {
        BTextView::InsertText(text, length, offset, runs);
        if (Window()) Window()->PostMessage(kModified);
    }
    void DeleteText(int32 from, int32 to) override
    {
        BTextView::DeleteText(from, to);
        if (Window()) Window()->PostMessage(kModified);
    }
};

std::string Shorten(const std::string& text, size_t limit)
{
    std::string line = text.substr(0, text.find('\n'));
    if (line.size() <= limit) return line;
    size_t cut = limit;
    while (cut && (static_cast<unsigned char>(line[cut]) & 0xC0) == 0x80) --cut;
    return line.substr(0, cut) + "…";
}

class TranslateWindow final : public BWindow {
public:
    TranslateWindow(std::shared_ptr<SharedProfile> profile, bool privateBrowsing, bool compact, BPoint where)
        : BWindow(BRect(0, 0, compact ? 440 : 640, compact ? 280 : 560),
              compact ? "Translation" : (privateBrowsing ? "Translate (Private)" : "Translate"),
              B_TITLED_WINDOW_LOOK, compact ? B_FLOATING_APP_WINDOW_FEEL : B_NORMAL_WINDOW_FEEL,
              B_AUTO_UPDATE_SIZE_LIMITS | B_ASYNCHRONOUS_CONTROLS | (compact ? B_CLOSE_ON_ESCAPE | B_NOT_ZOOMABLE : 0)),
          fProfile(std::move(profile)), fPrivate(privateBrowsing), fCompact(compact)
    {
        fTranslator = std::make_unique<PageTranslator>(*this);
        // The models (tens of MB each way) go when the window has nothing to do.
        fTranslator->SetIdleRelease(120);
        fTo = TranslationTarget(*fProfile);
        if (fTo.empty()) fTo = "en";
        auto* fromMenu = new BPopUpMenu("from");
        auto* detect = new BMessage(kFromChosen);
        detect->AddString("code", "");
        fromMenu->AddItem(new BMenuItem("Detect Language", detect));
        fromMenu->AddSeparatorItem();
        auto* toMenu = new BPopUpMenu("to");
        for (const auto& code : TranslationLanguages()) {
            const auto name = TranslationLanguageName(code);
            auto* from = new BMessage(kFromChosen);
            from->AddString("code", code.c_str());
            fromMenu->AddItem(new BMenuItem(name.c_str(), from));
            auto* to = new BMessage(kToChosen);
            to->AddString("code", code.c_str());
            auto* item = new BMenuItem(name.c_str(), to);
            item->SetMarked(code == fTo);
            toMenu->AddItem(item);
        }
        fromMenu->ItemAt(0)->SetMarked(true);
        fFromField = new BMenuField("translate-from", "From:", fromMenu);
        fToField = new BMenuField("translate-to", "To:", toMenu);
        fSource = new SourceView();
        fSource->SetStylable(false);
        fSource->SetWordWrap(true);
        fResult = new BTextView("translate-result");
        fResult->MakeEditable(false);
        fResult->SetWordWrap(true);
        fResult->SetViewUIColor(B_DOCUMENT_BACKGROUND_COLOR, B_DARKEN_1_TINT);
        auto* sourceScroll = new BScrollView("translate-source-scroll", fSource, 0, false, true);
        auto* resultScroll = new BScrollView("translate-result-scroll", fResult, 0, false, true);
        sourceScroll->SetExplicitMinSize(BSize(300, compact ? 50 : 110));
        resultScroll->SetExplicitMinSize(BSize(300, compact ? 90 : 140));
        fStatus = new BStringView("translate-status", "Runs on this computer: the text never leaves it.");
        fStatus->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
        fStatus->SetExplicitMinSize(BSize(150, B_SIZE_UNSET));
        fStatus->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
        auto* translate = new BButton("translate-now", "Translate", new BMessage(kTranslateNow));
        auto top = BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_SMALL_SPACING)
            .SetInsets(B_USE_WINDOW_SPACING)
            .AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING)
                .Add(fFromField)
                .Add(new BButton("translate-swap", "⇄", new BMessage(kSwap)))
                .Add(fToField)
                .AddGlue()
            .End()
            .Add(sourceScroll, 1)
            .Add(resultScroll, 2)
            .AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING)
                .Add(fStatus, 1)
                .Add(new BButton("translate-copy", "Copy", new BMessage(kCopy)))
                .Add(translate)
            .End();
        translate->MakeDefault(!compact);
        if (!compact && !fPrivate) {
            fKeep = new BCheckBox("translate-keep", "Keep a history of translations", new BMessage(kHistoryKeep));
            fHistory = new BListView("translate-history");
            fHistory->SetSelectionMessage(new BMessage(kHistorySelected));
            fHistory->SetInvocationMessage(new BMessage(kHistoryOpen));
            auto* historyScroll = new BScrollView("translate-history-scroll", fHistory, 0, false, true);
            historyScroll->SetExplicitMinSize(BSize(300, 110));
            fOpen = new BButton("history-open", "Open", new BMessage(kHistoryOpen));
            fCopyItem = new BButton("history-copy", "Copy", new BMessage(kHistoryCopy));
            fDelete = new BButton("history-delete", "Delete", new BMessage(kHistoryDelete));
            fClear = new BButton("history-clear", "Clear All", new BMessage(kHistoryClear));
            auto* title = new BStringView("history-title", "History");
            title->SetFont(be_bold_font);
            top.AddStrut(4)
                .AddGroup(B_HORIZONTAL)
                    .Add(title)
                    .AddGlue()
                    .Add(fKeep)
                .End()
                .Add(historyScroll, 1)
                .AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING)
                    .Add(fOpen)
                    .Add(fCopyItem)
                    .Add(fDelete)
                    .AddGlue()
                    .Add(fClear)
                .End();
            fProfile->AddListener(BMessenger(this));
            ShowHistory();
        } else if (fPrivate && !compact)
            fStatus->SetText("Private: runs on this computer, and no history is kept.");
        if (compact && where.x >= 0) {
            // Below the selection, inside the screen.
            BRect screen = BScreen(this).Frame();
            BRect frame = Frame();
            BPoint at(where.x - frame.Width() / 2, where.y + 16);
            at.x = std::clamp(at.x, screen.left + 8, screen.right - frame.Width() - 8);
            if (at.y + frame.Height() > screen.bottom - 8) at.y = where.y - frame.Height() - 32;
            MoveTo(at);
        } else CenterOnScreen();
        fSource->MakeFocus(true);
    }
    ~TranslateWindow() override
    {
        if (fHistory) {
            fProfile->RemoveListener(BMessenger(this));
            for (int32 i = fHistory->CountItems() - 1; i >= 0; --i) delete fHistory->RemoveItem(i);
        }
    }
    bool QuitRequested() override
    {
        Forget();
        return true;
    }
    void SetText(const std::string& text)
    {
        fSettingText = true;
        fSource->SetText(text.c_str());
        fSettingText = false;
        fResult->SetText("");
        Translate(true);
    }
    void MessageReceived(BMessage* message) override
    {
        switch (message->what) {
        case kSetText:
            if (const std::string text = message->GetString("text", ""); !text.empty()) SetText(text);
            Activate();
            break;
        case kFromChosen:
            fFrom = message->GetString("code", "");
            Translate(true);
            break;
        case kToChosen:
            fTo = message->GetString("code", "en");
            Translate(true);
            break;
        case kSwap: {
            const std::string from = fFrom.empty() ? fDetected : fFrom;
            if (from.empty()) break;
            const std::string result = fResult->Text();
            fFrom = fTo;
            fTo = from;
            MarkMenus();
            if (!result.empty()) {
                fSettingText = true;
                fSource->SetText(result.c_str());
                fSettingText = false;
            }
            Translate(true);
            break;
        }
        case kTranslateNow: Translate(true); break;
        case kModified:
            if (fSettingText) break;
            fDebounce.reset();
            {
                BMessage debounce(kDebounce);
                fDebounce = std::make_unique<BMessageRunner>(BMessenger(this), &debounce, 700000, 1);
            }
            break;
        case kDebounce: fDebounce.reset(); Translate(false); break;
        case kCopy: Copy(fResult->Text()); break;
        case kTranslationStatus: Status(*message); break;
        case kHistorySelected: UpdateHistoryButtons(); break;
        case kHistoryOpen: case kHistoryCopy: case kHistoryDelete: {
            const auto index = fHistory ? fHistory->CurrentSelection() : -1;
            if (index < 0 || static_cast<size_t>(index) >= fHistoryItems.size()) break;
            const auto item = fHistoryItems[index];
            if (message->what == kHistoryCopy) Copy(item.result);
            else if (message->what == kHistoryOpen) {
                fFrom = item.from;
                fTo = item.to;
                MarkMenus();
                fSettingText = true;
                fSource->SetText(item.text.c_str());
                fSettingText = false;
                fResult->SetText(item.result.c_str());
                fLastText = item.text;
                fLastKey = item.from + ">" + item.to;
            } else ChangeHistory([&](std::vector<TranslationHistoryItem>& history) {
                auto found = std::find(history.begin(), history.end(), item);
                if (found == history.end()) return false;
                history.erase(found);
                return true;
            });
            break;
        }
        case kHistoryClear:
            ChangeHistory([](std::vector<TranslationHistoryItem>& history) {
                if (history.empty()) return false;
                history.clear();
                return true;
            });
            break;
        case kHistoryKeep: {
            const bool keep = fKeep->Value() == B_CONTROL_ON;
            fProfile->Change([keep](Profile& profile) -> uint32 {
                if (profile.translation.keepHistory == keep) return 0;
                profile.translation.keepHistory = keep;
                // Off: nothing is kept, the past entries included.
                if (!keep) profile.translation.history.clear();
                return SharedProfile::kSettingsChanged;
            }, BMessenger(this));
            ShowHistory();
            break;
        }
        case kProfileChanged:
            if (message->GetUInt32("changes", 0) & SharedProfile::kSettingsChanged) ShowHistory();
            break;
        default: BWindow::MessageReceived(message);
        }
    }

private:
    void Forget();
    void MarkMenus()
    {
        auto mark = [](BMenuField* field, const std::string& code) {
            BMenu* menu = field->Menu();
            for (int32 i = 0; i < menu->CountItems(); ++i) {
                BMenuItem* item = menu->ItemAt(i);
                const char* value = nullptr;
                if (item->Message() && item->Message()->FindString("code", &value) == B_OK) item->SetMarked(code == value);
            }
        };
        mark(fFromField, fFrom);
        mark(fToField, fTo);
    }
    void Copy(const std::string& text)
    {
        if (text.empty() || !be_clipboard->Lock()) return;
        be_clipboard->Clear();
        if (BMessage* clip = be_clipboard->Data()) clip->AddData("text/plain", B_MIME_TYPE, text.data(), text.size());
        be_clipboard->Commit();
        be_clipboard->Unlock();
    }
    // Translates the text unless it was just translated the same way
    // (force: again anyway).
    void Translate(bool force)
    {
        const std::string text = fSource->Text();
        if (text.find_first_not_of(" \t\r\n") == std::string::npos) {
            fResult->SetText("");
            fLastText.clear();
            return;
        }
        if (text.size() > 20000) { fStatus->SetText("The text is too long: translate up to 20,000 characters at a time."); return; }
        std::string from = fFrom;
        if (from.empty()) {
            const auto detected = DetectPageLanguage(text);
            from = detected.code;
            fDetected = from;
            const auto models = AvailableTranslationModels();
            const bool known = std::any_of(models.begin(), models.end(), [&](const auto& m) { return m.from == from || m.to == from; });
            if (from.empty() || !known) { fStatus->SetText("Choose the language of the text."); return; }
        }
        if (PageLanguageKey(from) == PageLanguageKey(fTo)) {
            fStatus->SetText(("The text is already in " + TranslationLanguageName(fTo) + ".").c_str());
            fResult->SetText(text.c_str());
            return;
        }
        const std::string key = from + ">" + fTo;
        if (!force && text == fLastText && key == fLastKey) return;
        const auto route = TranslationRoute(AvailableTranslationModels(), from, fTo);
        if (route.empty()) {
            fStatus->SetText(("Translation from " + TranslationLanguageName(from) + " to " + TranslationLanguageName(fTo)
                + " is not available.").c_str());
            return;
        }
        fWantedText = text;
        fWantedKey = key;
        fWantedFrom = from;
        if (fTranslator->Busy() && fPreparedKey == key) { fPending = true; return; }
        if (!fTranslator->Ready() || fPreparedKey != key) {
            fPreparedKey = key;
            fPending = true;
            fTranslator->Prepare(route, TranslationCache(*fProfile));
            return;
        }
        Send();
    }
    void Send()
    {
        fPending = false;
        fSentText = fWantedText;
        fSentKey = fWantedKey;
        fSentFrom = fWantedFrom;
        fStatus->SetText(("Translating from " + TranslationLanguageName(fSentFrom)
            + (fFrom.empty() ? " (detected)" : "") + "…").c_str());
        fTranslator->TranslateText(fSentText);
    }
    void Status(const BMessage& message)
    {
        if (message.GetUInt64("job", 0) != fTranslator->Job()) return;
        const std::string state = message.GetString("state", "");
        const std::string text = message.GetString("text", "");
        if (state == "downloading") fStatus->SetText(text.c_str());
        else if (state == "ready") {
            if (fPending) Send();
            else fStatus->SetText("");
        } else if (state == "text") {
            fResult->SetText(text.c_str());
            fLastText = fSentText;
            fLastKey = fSentKey;
            fStatus->SetText(("From " + TranslationLanguageName(fSentFrom) + (fFrom.empty() ? " (detected)" : "")
                + " · on this computer").c_str());
            Remember(fSentFrom, fSentKey.substr(fSentKey.find('>') + 1), fSentText, text);
            if (fPending && (fWantedText != fSentText || fWantedKey != fSentKey)) Translate(true);
            else fPending = false;
        } else if (state == "error") {
            fPreparedKey.clear();
            fPending = false;
            fStatus->SetText(text.c_str());
        } else if (state == "released") fPreparedKey.clear();
    }
    // Adds to the history; text typed on in the same window within a
    // minute replaces its previous entry instead of adding one per pause.
    void Remember(const std::string& from, const std::string& to, const std::string& text, const std::string& result)
    {
        if (fPrivate) return;
        if (text.size() > TranslationPreferences::kHistoryTextLimit) return;
        const int64 now = std::time(nullptr);
        const bool replace = fRemembered.time && now - fRemembered.time < 60 && fRemembered.from == from && fRemembered.to == to;
        const auto previous = fRemembered;
        TranslationHistoryItem item {from, to, text, result.substr(0, 4 * TranslationPreferences::kHistoryTextLimit), now};
        fRemembered = item;
        fProfile->Change([&](Profile& profile) -> uint32 {
            auto& preferences = profile.translation;
            if (!preferences.keepHistory) return 0;
            auto& history = preferences.history;
            if (replace)
                if (auto found = std::find(history.begin(), history.end(), previous); found != history.end()) history.erase(found);
            history.erase(std::remove_if(history.begin(), history.end(), [&](const auto& other) {
                return other.from == item.from && other.to == item.to && other.text == item.text;
            }), history.end());
            history.insert(history.begin(), item);
            if (history.size() > TranslationPreferences::kHistoryLimit) history.resize(TranslationPreferences::kHistoryLimit);
            return SharedProfile::kSettingsChanged;
        });
    }
    void ChangeHistory(const std::function<bool(std::vector<TranslationHistoryItem>&)>& change)
    {
        fProfile->Change([&](Profile& profile) -> uint32 {
            return change(profile.translation.history) ? SharedProfile::kSettingsChanged : 0;
        });
    }
    void ShowHistory()
    {
        if (!fHistory) return;
        auto [keep, history] = fProfile->Read([](const Profile& profile) {
            return std::pair(profile.translation.keepHistory, profile.translation.history);
        });
        fKeep->SetValue(keep ? B_CONTROL_ON : B_CONTROL_OFF);
        if (history == fHistoryItems) { UpdateHistoryButtons(); return; }
        fHistoryItems = std::move(history);
        for (int32 i = fHistory->CountItems() - 1; i >= 0; --i) delete fHistory->RemoveItem(i);
        for (const auto& item : fHistoryItems)
            fHistory->AddItem(new BStringItem((TranslationLanguageName(item.from) + " → " + TranslationLanguageName(item.to)
                + ":  " + Shorten(item.text, 60) + "  →  " + Shorten(item.result, 60)).c_str()));
        UpdateHistoryButtons();
    }
    void UpdateHistoryButtons()
    {
        if (!fHistory) return;
        const bool selected = fHistory->CurrentSelection() >= 0;
        fOpen->SetEnabled(selected);
        fCopyItem->SetEnabled(selected);
        fDelete->SetEnabled(selected);
        fClear->SetEnabled(!fHistoryItems.empty());
    }

    std::shared_ptr<SharedProfile> fProfile;
    bool fPrivate, fCompact;
    std::unique_ptr<PageTranslator> fTranslator;
    std::unique_ptr<BMessageRunner> fDebounce;
    BMenuField* fFromField;
    BMenuField* fToField;
    BTextView* fSource;
    BTextView* fResult;
    BStringView* fStatus;
    BCheckBox* fKeep = nullptr;
    BListView* fHistory = nullptr;
    BButton* fOpen = nullptr;
    BButton* fCopyItem = nullptr;
    BButton* fDelete = nullptr;
    BButton* fClear = nullptr;
    std::vector<TranslationHistoryItem> fHistoryItems;
    TranslationHistoryItem fRemembered;
    // From empty: detected (fDetected the last guess).
    std::string fFrom, fTo, fDetected;
    // The route the translator has (or is loading), what is wanted, what
    // was sent and what the result shows.
    std::string fPreparedKey, fWantedText, fWantedKey, fWantedFrom, fSentText, fSentKey, fSentFrom, fLastText, fLastKey;
    bool fPending = false, fSettingText = false;
};

// The full windows, normal and private.
std::mutex windowsLock;
BMessenger fullWindows[2];

void TranslateWindow::Forget()
{
    std::lock_guard lock(windowsLock);
    for (auto& messenger : fullWindows)
        if (messenger == BMessenger(this)) messenger = BMessenger();
}
}

void ShowTranslateWindow(std::shared_ptr<SharedProfile> profile, bool privateBrowsing, const std::string& text,
    bool compact, BPoint where)
{
    if (!profile) return;
    if (!compact) {
        std::lock_guard lock(windowsLock);
        auto& existing = fullWindows[privateBrowsing ? 1 : 0];
        if (existing.IsValid()) {
            BMessage show(kSetText);
            show.AddString("text", text.c_str());
            existing.SendMessage(&show);
            return;
        }
    }
    auto* window = new TranslateWindow(std::move(profile), privateBrowsing, compact, where);
    if (!compact) {
        std::lock_guard lock(windowsLock);
        fullWindows[privateBrowsing ? 1 : 0] = BMessenger(window);
    }
    window->Show();
    if (!text.empty()) {
        BMessage set(kSetText);
        set.AddString("text", text.c_str());
        window->PostMessage(&set);
    }
}
}
#endif
