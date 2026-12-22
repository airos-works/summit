#pragma once
// Find and Replace in the page's text fields (#710, core's FindReplace.h):
// what the bar of either interface does, one per window. docs/linux.md.
#include "core/FindReplace.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace summit::desktop {

class Tab;

class ReplaceSession {
public:
    ~ReplaceSession() { end(); }

    // What the bar shows: the count, or what was done or why nothing can be.
    struct Status {
        std::string text;
        bool usable = false;  // there is a field: the buttons work
        bool canReplace = false;
        bool canUndo = false; // the last Replace All
        bool working = false; // a long Replace All
    };
    std::function<void(const Status&)> changed;
    // The field's selected text, for the find field.
    std::function<void(const std::string&)> selected;
    // The page's editing would take that many seconds: replaceAll(true) goes
    // on without Undo, false as it was, stop() not at all.
    std::function<void(int seconds)> tooLong;

    void start(Tab&);
    bool active() const { return fTab != 0; }
    void setOptions(const std::string& find, const std::string& replace, bool matchCase, bool wholeWord);
    void next(bool forward);
    void replace();
    void replaceAll(bool withoutUndo = false);
    void undoAll();
    // Ends a Replace All between two steps.
    void stop();
    // The focus goes back to the field.
    void end();

private:
    void run(summit::findreplace::Action);
    void answered(summit::findreplace::Action, const std::optional<summit::findreplace::Result>&);
    void show(const std::string& text);

    summit::findreplace::Options fOptions;
    summit::findreplace::Result fLast;
    uint64_t fTab = 0;
    int fReplaced = 0;
    bool fCanUndo = false, fWorking = false;
    // Answers of an earlier start or step are not for this one.
    std::shared_ptr<uint64_t> fSerial = std::make_shared<uint64_t>(0);
};

} // namespace summit::desktop
