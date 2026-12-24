// Summit for KDE: the WPE Platform for Qt 6 (WPEDisplayQt.cpp), as the page
// widget (WebViewWidget) uses it.
#pragma once

#include <QString>
#include <QVariant>

#include <wpe/wpe-platform.h>

class QInputMethodEvent;
class QWidget;

namespace summit::kde {

class WebViewWidget;

WPEDisplay* wpeDisplayQt();
// The widget that shows the view (null when it goes). It gets the view's input
// method context, and the widget before it loses it.
void attachWidget(WPEView*, WebViewWidget*);
// The widget attached to a view (none: nullptr).
WebViewWidget* attachedWidget(WPEView*);
// The view's toplevel follows window (the widget's window).
void bindToplevel(WPEView*, QWidget* window);
// The page's title becomes the title of the view's window (a view in a window
// of its own: the Web Inspector's).
void toplevelTitlesWindow(WPEView*);
// What Qt's input method did (QInputMethodEvent), for the page.
void inputMethodEvent(WPEInputMethodContext*, const QInputMethodEvent&);
QVariant inputMethodQuery(WPEInputMethodContext*, Qt::InputMethodQuery);

} // namespace summit::kde
