#include "ReplaceSession.h"

#include "Browser.h"
#include "WorldScripts.h"

namespace summit::desktop {

namespace replace = summit::findreplace;

void ReplaceSession::start(Tab& tab)
{
    if (!tab.view())
        return;
    fTab = tab.id();
    fCanUndo = fWorking = false;
    run(replace::Action::Start);
}

void ReplaceSession::setOptions(const std::string& find, const std::string& with, bool matchCase, bool wholeWord)
{
    const bool same = find == fOptions.find && matchCase == fOptions.matchCase && wholeWord == fOptions.wholeWord;
    fOptions.find = find.substr(0, replace::kMaximumText);
    fOptions.replace = with.substr(0, replace::kMaximumText);
    fOptions.matchCase = matchCase;
    fOptions.wholeWord = wholeWord;
    fOptions.withoutUndo = false;
    if (fTab && !same) {
        fCanUndo = fWorking = false;
        run(replace::Action::Count);
    }
}

void ReplaceSession::next(bool forward)
{
    if (fTab)
        run(forward ? replace::Action::Next : replace::Action::Previous);
}

void ReplaceSession::replace()
{
    if (!fTab || fWorking)
        return;
    fReplaced = 0;
    fCanUndo = false;
    run(replace::Action::Replace);
}

void ReplaceSession::replaceAll(bool withoutUndo)
{
    if (!fTab)
        return;
    if (!fWorking)
        fReplaced = 0;
    fWorking = true;
    fCanUndo = false;
    fOptions.withoutUndo = withoutUndo;
    run(replace::Action::ReplaceAll);
}

void ReplaceSession::undoAll()
{
    if (!fTab || !fCanUndo)
        return;
    fWorking = true;
    run(replace::Action::UndoAll);
}

void ReplaceSession::stop()
{
    ++*fSerial;
    fWorking = false;
    fCanUndo = fReplaced > 0;
    show(fReplaced ? "Replaced " + std::to_string(fReplaced) : replace::CountText(fLast));
}

void ReplaceSession::end()
{
    if (!fTab)
        return;
    ++*fSerial;
    if (Tab* tab = Browser::shared().findTab(fTab); tab && tab->view())
        EvaluateText(tab->view(), replace::Script(replace::Action::End), replace::kWorldName);
    fTab = 0;
    fWorking = fCanUndo = false;
}

void ReplaceSession::run(replace::Action action)
{
    Tab* tab = Browser::shared().findTab(fTab);
    if (!tab || !tab->view()) {
        answered(action, std::nullopt);
        return;
    }
    const uint64_t serial = ++*fSerial;
    EvaluateText(tab->view(), replace::Script(action, fOptions), replace::kWorldName,
        [this, action, serial, current = std::weak_ptr<uint64_t>(fSerial)](std::optional<std::string> value) {
            if (const auto now = current.lock(); now && *now == serial)
                answered(action, value ? replace::ParseResult(*value) : std::nullopt);
        });
}

void ReplaceSession::answered(replace::Action action, const std::optional<replace::Result>& result)
{
    if (!result) {
        fWorking = false;
        fLast = {};
        show(replace::Message(fLast));
        return;
    }
    fLast = *result;
    fReplaced += result->replaced;
    if (result->state == replace::Result::State::Ok && result->next == replace::Result::Then::Continue) {
        if (action == replace::Action::ReplaceAll)
            show("Replaced " + std::to_string(fReplaced) + "…");
        struct Step {
            ReplaceSession* self;
            std::weak_ptr<uint64_t> current;
            uint64_t serial;
            replace::Action action;
        };
        g_timeout_add_full(G_PRIORITY_DEFAULT, 20, [](gpointer data) -> gboolean {
            auto* step = static_cast<Step*>(data);
            if (const auto now = step->current.lock(); now && *now == step->serial)
                step->self->run(step->action);
            return G_SOURCE_REMOVE;
        }, new Step { this, fSerial, *fSerial, action }, [](gpointer data) { delete static_cast<Step*>(data); });
        return;
    }
    if (result->state == replace::Result::State::Ok && result->next == replace::Result::Then::AskWithoutUndo) {
        if (tooLong)
            tooLong(result->secondsLeft);
        return;
    }
    fWorking = false;
    if (action == replace::Action::Start) {
        if (!result->selection.empty() && selected)
            selected(result->selection);
        if (!fOptions.find.empty() && result->state == replace::Result::State::Ok) {
            run(replace::Action::Count);
            return;
        }
    }
    if (action == replace::Action::ReplaceAll)
        fCanUndo = fReplaced > 0 && !fOptions.withoutUndo;
    if (action == replace::Action::UndoAll)
        fCanUndo = false;
    if (auto why = replace::Message(*result); !why.empty())
        show(why);
    else if (action == replace::Action::ReplaceAll)
        show("Replaced " + std::to_string(fReplaced));
    else
        show(fOptions.find.empty() ? "" : replace::CountText(*result));
}

void ReplaceSession::show(const std::string& text)
{
    if (!changed)
        return;
    Status status;
    status.text = text;
    status.usable = fLast.state == replace::Result::State::Ok || fLast.state == replace::Result::State::Refused || fLast.state == replace::Result::State::TooLong;
    status.canReplace = status.usable && !fWorking && fLast.count > 0;
    status.canUndo = fCanUndo;
    status.working = fWorking;
    changed(status);
}

} // namespace summit::desktop
