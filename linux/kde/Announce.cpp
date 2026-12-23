// Summit for KDE: announcements for screen readers. Qt has them since 6.8
// (QAccessibleAnnouncementEvent), but Summit is built with 6.4 for older
// systems, and Qt's AT-SPI bridge drops QAccessible::Alert. So this sends the
// AT-SPI signal itself, over the bridge's own connection: a screen reader
// takes an event only from the application that owns the object.
#include "Announce.h"

#include <QAccessible>
#include <QApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QEvent>
#include <QLabel>
#include <QVariantMap>
#include <QWidget>

namespace summit::kde {

namespace {

class FieldNames final : public QObject, public QAccessible::ActivationObserver {
public:
    FieldNames()
        : QObject(qApp)
    {
        QAccessible::installActivationObserver(this);
        accessibilityActiveChanged(QAccessible::isActive());
    }

    ~FieldNames() override { QAccessible::removeActivationObserver(this); }

    void accessibilityActiveChanged(bool active) override
    {
        qApp->removeEventFilter(this);
        if (active)
            qApp->installEventFilter(this);
    }

    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (event->type() != QEvent::Show)
            return false;
        auto* label = qobject_cast<QLabel*>(object);
        if (auto* field = label ? label->buddy() : nullptr; field && label->accessibleName().isEmpty() && label->text().contains(QLatin1Char('&'))) {
            // As Qt draws it: "&&" is an &.
            QString name;
            const auto text = label->text();
            for (qsizetype i = 0; i < text.size(); ++i) {
                if (text.at(i) == QLatin1Char('&') && ++i == text.size())
                    break;
                name += text.at(i);
            }
            label->setAccessibleName(name); // Orca reads this one first
            if (field->accessibleName().isEmpty())
                field->setAccessibleName(name);
        }
        return false;
    }
};

} // namespace

void nameFieldsByLabels() { new FieldNames; }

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
