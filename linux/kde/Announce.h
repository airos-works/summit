// Summit for KDE: says something to a screen reader that no focus change
// tells it. docs/linux.md, "Screen readers".
#pragma once

class QString;
class QWidget;

namespace summit::kde {

// Nothing happens while no screen reader runs. `now` interrupts what it says.
void announce(QWidget* from, const QString& text, bool now = false);

// A field takes its name from its label, and Qt reads the label's text as it is
// written, with the & before the letter of its shortcut ("&Test a link"). While
// a screen reader runs, fields without a name of their own get it without the &.
// Call once, before the first window.
void nameFieldsByLabels();

} // namespace summit::kde
