#pragma once
#include <Alert.h>
#include <Button.h>
#include <InterfaceDefs.h>

namespace summit {
// The question before something goes that nothing brings back (#806). Cancel is
// the default button, so Return, like Escape, removes nothing. Its answers are
// BAlert's: 0 for Cancel, then the buttons given. What is quickly made again
// (a search engine, a filter list) can ask with a plain BAlert.
inline BAlert* LossAlert(const char* title, const char* text, const char* button, const char* last = nullptr)
{
    auto* alert = new BAlert(title, text, "Cancel", button, last, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
    alert->SetShortcut(0, B_ESCAPE);
    alert->SetDefaultButton(alert->ButtonAt(0));
    return alert;
}
}
