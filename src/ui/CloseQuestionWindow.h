#pragma once
// The question before closing a window with several tabs, a tab group or
// quitting while files download (#729; core/CloseQuestions.h has the words).
#include "core/CloseQuestions.h"
#include <Message.h>
#include <Messenger.h>

class BWindow;

namespace summit {

// Shown over the window it is about, if any. `reply` goes to `target` once,
// with "which" (1: go on; 0: Cancel, Escape or the window closed) and "stop"
// (Don't Ask Again was checked and the person went on). Returns the question's
// window, to close it when its subject goes away.
BMessenger AskCloseQuestion(const CloseQuestion&, const BMessenger& target, const BMessage& reply, BWindow* over = nullptr);

} // namespace summit
