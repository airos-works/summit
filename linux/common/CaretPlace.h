#pragma once
// Where the caret of a page's text field is in the page's view, for the list
// an input method shows beside it (#932). The engine gives the caret's place
// in its own document: not counting how far the page is scrolled, nor where
// the frame is that holds the field.
#include <wpe/webkit.h>

namespace summit::desktop {

// Asks the page what to add to the engine's place, in the view's pixels, and
// gives it to answer with context, which is kept until then. No answer when
// the page gives none.
void AskCaretOffset(WebKitWebView*, GObject* context, void (*answer)(GObject* context, int x, int y));

} // namespace summit::desktop
