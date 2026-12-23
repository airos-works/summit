// Summit for KDE: web pages for screen readers (#773). A page's accessibility
// tree is in its web process, on the AT-SPI bus. PageAccessible.cpp makes that
// tree's root the child of the widget that shows the page.
#pragma once

#include <QString>

class QWidget;

namespace summit::kde {

// Call once, before the first window.
void preparePageAccessibility();

// The root of the page in page ("bus name:object path", as WebKit gives it to
// wpe_view_accessible_bind()). Empty: the widget shows no page now.
void setPageAccessible(QWidget* page, const QString& root);

} // namespace summit::kde
