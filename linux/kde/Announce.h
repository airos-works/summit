// Summit for KDE: says something to a screen reader that no focus change
// tells it. docs/linux.md, "Screen readers".
#pragma once

class QString;
class QWidget;

namespace summit::kde {

// Nothing happens while no screen reader runs. `now` interrupts what it says.
void announce(QWidget* from, const QString& text, bool now = false);

} // namespace summit::kde
