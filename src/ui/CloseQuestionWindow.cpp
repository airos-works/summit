#include "CloseQuestionWindow.h"

#include <Button.h>
#include <CheckBox.h>
#include <LayoutBuilder.h>
#include <StringView.h>
#include <Window.h>
#include <algorithm>

namespace summit {
namespace {
constexpr uint32 kGoOn = 'cqgo', kCancel = 'cqcn';

class CloseQuestionWindow final : public BWindow {
public:
    CloseQuestionWindow(const CloseQuestion& question, const BMessenger& target, const BMessage& reply)
        : BWindow(BRect(0, 0, 100, 60), "Summit", B_TITLED_WINDOW_LOOK, B_MODAL_APP_WINDOW_FEEL,
            B_NOT_RESIZABLE | B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE)
        , fTarget(target), fReply(reply)
    {
        auto* title = new BStringView("question", question.title.c_str());
        title->SetFont(be_bold_font);
        auto* texts = new BGroupView(B_VERTICAL, B_USE_SMALL_SPACING);
        texts->AddChild(title);
        // One view a line: the words come with their line breaks.
        for (size_t start = 0; start <= question.text.size();) {
            const size_t end = std::min(question.text.find('\n', start), question.text.size());
            texts->AddChild(new BStringView("text", question.text.substr(start, end - start).c_str()));
            start = end + 1;
        }
        fStop = new BCheckBox("dont-ask-again", "Don't ask again", nullptr);
        auto* cancel = new BButton("cancel", "Cancel", new BMessage(kCancel));
        auto* go = new BButton("go-on", question.confirm.c_str(), new BMessage(kGoOn));
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
            .SetInsets(B_USE_WINDOW_SPACING)
            .Add(texts)
            .Add(fStop)
            .AddGroup(B_HORIZONTAL)
                .AddGlue()
                .Add(go)
                .Add(cancel)
            .End();
        // Return and Escape are both the safe answer.
        SetDefaultButton(cancel);
        cancel->MakeFocus();
    }
    void MessageReceived(BMessage* message) override
    {
        if (message->what == kGoOn) Answer(true);
        else if (message->what != kCancel) return BWindow::MessageReceived(message);
        Quit();
    }
    bool QuitRequested() override
    {
        Answer(false);
        return true;
    }
    void Quit() override
    {
        Answer(false);
        BWindow::Quit();
    }

private:
    void Answer(bool goOn)
    {
        if (fAnswered) return;
        fAnswered = true;
        fReply.AddInt32("which", goOn ? 1 : 0);
        fReply.AddBool("stop", goOn && fStop->Value() == B_CONTROL_ON);
        fTarget.SendMessage(&fReply);
    }
    BMessenger fTarget;
    BMessage fReply;
    BCheckBox* fStop;
    bool fAnswered = false;
};
}

BMessenger AskCloseQuestion(const CloseQuestion& question, const BMessenger& target, const BMessage& reply, BWindow* over)
{
    auto* window = new CloseQuestionWindow(question, target, reply);
    if (over) window->CenterIn(over->Frame());
    else window->CenterOnScreen();
    BMessenger messenger(window);
    window->Show();
    return messenger;
}

} // namespace summit
