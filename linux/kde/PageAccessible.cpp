// Summit for KDE: web pages for screen readers (#773).
//
// Qt's AT-SPI bridge cannot name an object of another process as a child. It
// answers for all of its objects with one QDBusVirtualObject, which D-Bus lets
// no other object answer beside. So PageTree takes that object's place on the
// bridge's connection: it answers what a screen reader asks about the children
// of a page's widget, and hands every other call to Qt's object.
//
// The other direction is AT-SPI's own: the page's root is told its parent
// (org.a11y.atspi.Socket.Embedded), and takes the sender for the application.
#include "PageAccessible.h"

#include "PageCanvas.h"

#include <QAccessible>
#include <QAccessibleWidget>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusVariant>
#include <QDBusVirtualObject>
#include <QHash>
#include <QPointer>
#include <QTimer>
#include <QVariantMap>
#include <QWidget>

namespace summit::kde {

// An object on the bus: AT-SPI's (so).
struct AccessibleReference {
    QString bus;
    QDBusObjectPath path;
};

QDBusArgument& operator<<(QDBusArgument& argument, const AccessibleReference& reference)
{
    argument.beginStructure();
    argument << reference.bus << reference.path;
    argument.endStructure();
    return argument;
}

const QDBusArgument& operator>>(const QDBusArgument& argument, AccessibleReference& reference)
{
    argument.beginStructure();
    argument >> reference.bus >> reference.path;
    argument.endStructure();
    return argument;
}

} // namespace summit::kde

Q_DECLARE_METATYPE(summit::kde::AccessibleReference)

namespace summit::kde {

namespace {

const QString kObjects = QStringLiteral("/org/a11y/atspi/accessible");
const QString kAccessible = QStringLiteral("org.a11y.atspi.Accessible");
constexpr char kPageWidget[] = "summit::kde::WebViewWidget";
constexpr uint kGrouping = 99; // ATSPI_ROLE_GROUPING, as GTK's page widget

// The name Qt gives its connection to the accessibility bus.
QDBusConnection bus() { return QDBusConnection(QStringLiteral("a11y")); }

QString objectPath(QAccessibleInterface* object)
{
    return kObjects + QLatin1Char('/') + QString::number(QAccessible::uniqueId(object));
}

class PageTree final : public QDBusVirtualObject, public QAccessible::ActivationObserver {
public:
    static PageTree& shared()
    {
        static auto* tree = new PageTree;
        return *tree;
    }

    void set(QWidget* page, const AccessibleReference& root)
    {
        const bool had = m_pages.contains(page);
        if (had)
            tell(page, m_pages.take(page), false);
        if (root.bus.isEmpty()) {
            if (had)
                disconnect(page, &QObject::destroyed, this, nullptr);
            return;
        }
        m_pages.insert(page, root);
        if (!had)
            connect(page, &QObject::destroyed, this, [this, page] { m_pages.remove(page); });
        if (QAccessible::isActive() && install()) {
            embed(page);
            tell(page, root, true);
        }
    }

    bool handleMessage(const QDBusMessage& message, const QDBusConnection& connection) override
    {
        if (QWidget* page = pageAt(message.path())) {
            const bool hasRoot = m_pages.contains(page);
            const auto reply = [&](const QVariant& value) { return connection.send(message.createReply(value)); };
            const auto arguments = message.arguments();
            if (message.interface() == kAccessible) {
                // Qt knows only AT-SPI's panel, and Orca says nothing of a
                // panel that has the focus: after a tab switch, for example. It
                // keeps the first answer, which may come before the page's root.
                if (message.member() == QLatin1String("GetRole"))
                    return reply(kGrouping);
                if (message.member() == QLatin1String("GetRoleName") || message.member() == QLatin1String("GetLocalizedRoleName"))
                    return reply(QStringLiteral("grouping"));
                if (hasRoot && message.member() == QLatin1String("GetChildren"))
                    return reply(QVariant::fromValue(children(page)));
                if (hasRoot && message.member() == QLatin1String("GetChildAtIndex") && arguments.size() == 1) {
                    const auto all = children(page);
                    const int index = arguments.first().toInt();
                    if (index >= 0 && index < all.size())
                        return reply(QVariant::fromValue(all.at(index)));
                }
            } else if (hasRoot && message.interface() == QLatin1String("org.freedesktop.DBus.Properties") && message.member() == QLatin1String("Get")
                && arguments.size() == 2 && arguments.first().toString() == kAccessible && arguments.at(1).toString() == QLatin1String("ChildCount"))
                return reply(QVariant::fromValue(QDBusVariant(int(children(page).size()))));
        }
        return m_qt && m_qt->handleMessage(message, connection);
    }

    QString introspect(const QString& path) const override { return m_qt ? m_qt->introspect(path) : QString(); }

    // Qt makes its object when a screen reader is there, before or after this.
    void accessibilityActiveChanged(bool active) override
    {
        if (active)
            QTimer::singleShot(0, this, [this] { embedAll(20); });
    }

private:
    PageTree()
    {
        qDBusRegisterMetaType<AccessibleReference>();
        qDBusRegisterMetaType<QList<AccessibleReference>>();
        QAccessible::installActivationObserver(this);
    }

    bool install()
    {
        auto connection = bus();
        if (!connection.isConnected())
            return false;
        auto* there = connection.objectRegisteredAt(kObjects);
        if (there == this)
            return m_qt;
        auto* qt = dynamic_cast<QDBusVirtualObject*>(there);
        if (!qt)
            return false;
        connection.unregisterObject(kObjects);
        if (!connection.registerVirtualObject(kObjects, this, QDBusConnection::SubPath)) {
            connection.registerVirtualObject(kObjects, qt, QDBusConnection::SubPath);
            return false;
        }
        m_qt = qt;
        return true;
    }

    void embedAll(int tries)
    {
        if (!install()) {
            if (tries)
                QTimer::singleShot(250, this, [this, tries] { embedAll(tries - 1); });
            return;
        }
        for (auto page = m_pages.keyBegin(); page != m_pages.keyEnd(); ++page) {
            embed(*page);
            tell(*page, m_pages.value(*page), true);
        }
    }

    // Tells the page's root its parent.
    void embed(QWidget* page)
    {
        const auto root = m_pages.value(page);
        auto call = QDBusMessage::createMethodCall(root.bus, root.path.path(), QStringLiteral("org.a11y.atspi.Socket"), QStringLiteral("Embedded"));
        call << objectPath(QAccessible::queryAccessibleInterface(page));
        call.setAutoStartService(false);
        bus().send(call);
    }

    // A screen reader keeps the children it asked for until it hears of others.
    void tell(QWidget* page, const AccessibleReference& root, bool added)
    {
        auto* object = m_qt && QAccessible::isActive() ? QAccessible::queryAccessibleInterface(page) : nullptr;
        if (!object)
            return;
        auto signal = QDBusMessage::createSignal(objectPath(object), QStringLiteral("org.a11y.atspi.Event.Object"), QStringLiteral("ChildrenChanged"));
        signal << (added ? QStringLiteral("add") : QStringLiteral("remove")) << 0 << 0
               << QVariant::fromValue(QDBusVariant(QVariant::fromValue(root))) << QVariantMap();
        bus().send(signal);
    }

    QWidget* pageAt(const QString& path) const
    {
        bool number = false;
        const auto id = path.mid(kObjects.size() + 1).toUInt(&number);
        if (!number)
            return nullptr;
        auto* object = QAccessible::accessibleInterface(id);
        auto* widget = object && object->isValid() ? qobject_cast<QWidget*>(object->object()) : nullptr;
        return widget && widget->inherits(kPageWidget) ? widget : nullptr;
    }

    // The page first, then what Qt has inside the widget.
    QList<AccessibleReference> children(QWidget* page) const
    {
        QList<AccessibleReference> all { m_pages.value(page) };
        auto* object = QAccessible::queryAccessibleInterface(page);
        for (int i = 0, count = object ? object->childCount() : 0; i < count; ++i) {
            if (auto* child = object->child(i))
                all.append({ bus().baseService(), QDBusObjectPath(objectPath(child)) });
        }
        return all;
    }

    QPointer<QDBusVirtualObject> m_qt;
    QHash<QWidget*, AccessibleReference> m_pages;
};

// The page's widget without its canvas (PageCanvas), which is only a picture.
class PageObject final : public QAccessibleWidget {
public:
    using QAccessibleWidget::QAccessibleWidget;

    int childCount() const override { return int(shown().size()); }
    QAccessibleInterface* child(int index) const override { return shown().value(index); }
    int indexOfChild(const QAccessibleInterface* child) const override
    {
        return child ? int(shown().indexOf(const_cast<QAccessibleInterface*>(child))) : -1;
    }

private:
    QList<QAccessibleInterface*> shown() const
    {
        QList<QAccessibleInterface*> all;
        for (int i = 0, count = QAccessibleWidget::childCount(); i < count; ++i) {
            auto* child = QAccessibleWidget::child(i);
            if (child && !qobject_cast<PageCanvas*>(child->object()))
                all.append(child);
        }
        return all;
    }
};

} // namespace

void preparePageAccessibility()
{
    QAccessible::installFactory([](const QString& type, QObject* object) -> QAccessibleInterface* {
        if (type == QLatin1String(kPageWidget))
            return new PageObject(static_cast<QWidget*>(object), QAccessible::Grouping);
        // The layout around the page. Orca says "layered pane 0 items" for the
        // one each time the focus comes to the page, and for the other leaves
        // the page's name out.
        if (type == QLatin1String("QStackedWidget") || type == QLatin1String("QSplitter"))
            return new QAccessibleWidget(static_cast<QWidget*>(object), QAccessible::Client);
        return nullptr;
    });
    PageTree::shared();
}

void setPageAccessible(QWidget* page, const QString& root)
{
    AccessibleReference reference;
    // The unique bus name may come without its ':'.
    const auto slash = root.indexOf(QLatin1Char('/'));
    if (slash > 1 && root.at(slash - 1) == QLatin1Char(':')) {
        reference.bus = root.left(slash - 1);
        if (reference.bus.at(0).isDigit())
            reference.bus.prepend(QLatin1Char(':'));
        reference.path = QDBusObjectPath(root.mid(slash));
    }
    PageTree::shared().set(page, reference);
}

} // namespace summit::kde
