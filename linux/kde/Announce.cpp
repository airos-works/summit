// Summit for KDE: announcements for screen readers. Qt has them since 6.8
// (QAccessibleAnnouncementEvent), but Summit is built with 6.4 for older
// systems, and Qt's AT-SPI bridge drops QAccessible::Alert. So this sends the
// AT-SPI signal itself, over the bridge's own connection: a screen reader
// takes an event only from the application that owns the object.
#include "Announce.h"

#include <QAccessible>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QVariantMap>
#include <QWidget>

namespace summit::kde {

void announce(QWidget* from, const QString& text, bool now)
{
    if (!from || text.isEmpty() || !QAccessible::isActive())
        return;
    auto* object = QAccessible::queryAccessibleInterface(from);
    // The name Qt gives its connection to the accessibility bus.
    QDBusConnection bus(QStringLiteral("a11y"));
    if (!object || !bus.isConnected())
        return;
    auto signal = QDBusMessage::createSignal(
        QStringLiteral("/org/a11y/atspi/accessible/%1").arg(QAccessible::uniqueId(object)),
        QStringLiteral("org.a11y.atspi.Event.Object"), QStringLiteral("Announcement"));
    signal << QString() << (now ? 2 : 1) << 0 << QVariant::fromValue(QDBusVariant(text)) << QVariantMap();
    bus.send(signal);
}

} // namespace summit::kde
