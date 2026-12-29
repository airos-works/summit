// What is wrong with an entry (#839): a sentence below its field, which a
// screen reader says too, again at each try. Hidden while there is nothing.
#pragma once
#include <Button.h>
#include <Looper.h>
#include <StringView.h>
#include <TextControl.h>
#include <dlfcn.h>
#include <string>

namespace summit {

// Has the screen reader say text, where the system has one.
inline void AnnounceText(const std::string& text)
{
    // Not in every system Summit runs on.
    static const auto announce = reinterpret_cast<void (*)(const char*, bool)>(dlsym(RTLD_DEFAULT, "_ZN11BAccessible8AnnounceEPKcb"));
    if (announce && !text.empty()) announce(text.c_str(), false);
}

class EntryProblem final : public BStringView {
public:
    explicit EntryProblem(const char* name) : BStringView(name, "")
    {
        SetFont(be_bold_font);
        SetHighUIColor(B_PANEL_TEXT_COLOR);
        Hide();
    }
    // True when the entry is refused: why is not empty. The field keeps the
    // keyboard, or gets it back from a button that was pressed; whoever went
    // on to another control is not called back.
    bool Refuse(BTextControl* field, const std::string& why)
    {
        Show(why);
        if (field) field->MarkAsInvalid(!why.empty());
        if (why.empty()) return false;
        void* source = nullptr;
        auto* message = Looper() ? Looper()->CurrentMessage() : nullptr;
        if (field && message && message->FindPointer("source", &source) == B_OK && dynamic_cast<BButton*>(static_cast<BHandler*>(source)))
            field->MakeFocus();
        return true;
    }
    void Show(const std::string& why)
    {
        SetText(why.c_str());
        if (why.empty() != IsHidden(this)) {
            if (why.empty()) Hide();
            else BStringView::Show();
        }
        AnnounceText(why);
    }
    // Typing goes on.
    void Clear(BTextControl* field)
    {
        if (!IsHidden(this)) Refuse(field, {});
    }

private:
    using BStringView::Show;
};

} // namespace summit
