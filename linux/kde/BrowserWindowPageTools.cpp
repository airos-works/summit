// Summit for KDE: the controls of common/PageTools.cpp: the Search button
// for selected text (#720), and the View menu's switches of automatic Picture
// in Picture (#719) and dark pages (#739). docs/linux.md.
#include "BrowserWindow.h"
#include "WebViewWidget.h"

#include "common/PageTools.h"

#include <QApplication>
#include <QClipboard>
#include <QImage>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>

using summit::desktop::Browser;

namespace summit::kde {

namespace {

Browser& browser()
{
    return Browser::shared();
}

} // namespace

// Over the page, in the window's own interface: no page sees it or presses
// it. It never has the focus, which would end the selection.
class SelectionSearchButton : public QToolButton {
public:
    explicit SelectionSearchButton(QWidget* parent)
        : QToolButton(parent)
    {
        setFocusPolicy(Qt::NoFocus);
        setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        setIcon(QIcon::fromTheme(QStringLiteral("edit-find")));
        setText(QStringLiteral("Search"));
        setAutoFillBackground(true);
        setCursor(Qt::ArrowCursor);
        hide();
    }

    void show(const std::string& text, QPoint place)
    {
        m_text = text;
        const auto name = QStringLiteral("Search for “%1”").arg(QString::fromStdString(summit::selectionsearch::Shortened(text)));
        setAccessibleName(name);
        setToolTip(name);
        resize(sizeHint());
        move(place);
        raise();
        if (!isVisible())
            qApp->installEventFilter(this);
        setVisible(true);
    }
    void leave()
    {
        m_text.clear();
        if (isHidden())
            return;
        qApp->removeEventFilter(this);
        hide();
    }
    const std::string& selected() const { return m_text; }

protected:
    // A press anywhere else, a menu, the keys that open one and another
    // window take it away.
    bool eventFilter(QObject* object, QEvent* event) override
    {
        switch (event->type()) {
        case QEvent::MouseButtonPress:
            if (object->isWidgetType() && object != this)
                leave();
            break;
        case QEvent::KeyPress: {
            const int key = static_cast<QKeyEvent*>(event)->key();
            if (key == Qt::Key_Escape || key == Qt::Key_Menu || key == Qt::Key_F10)
                leave();
            break;
        }
        case QEvent::Show:
            if (qobject_cast<QMenu*>(object))
                leave();
            break;
        case QEvent::WindowDeactivate:
            if (object == window())
                leave();
            break;
        default:
            break;
        }
        return QToolButton::eventFilter(object, event);
    }

private:
    std::string m_text;
};

// Pictures of the page (#711).
void BrowserWindow::addCaptures(QMenu* file)
{
    using Kind = summit::desktop::PagePictures::Kind;
    auto* captures = file->addMenu(QIcon::fromTheme(QStringLiteral("camera-photo")), QStringLiteral("&Capture"));
    for (const auto& [text, kind] : { std::pair { "Capture &Visible Page", Kind::Visible }, { "Capture &Full Page", Kind::Page }, { "Capture &Area", Kind::Area } })
        captures->addAction(QString::fromUtf8(text), this, [this, kind = kind] {
            if (auto* tab = selectedTab())
                browser().pageTools().pictures().start(*tab, kind);
        });
}

void BrowserWindow::copyPicture(const std::string& png)
{
    // The file itself, and the picture for programs that take others.
    const auto bytes = QByteArray(png.data(), static_cast<qsizetype>(png.size()));
    auto* data = new QMimeData;
    data->setData(QStringLiteral("image/png"), bytes);
    data->setImageData(QImage::fromData(bytes, "PNG"));
    QGuiApplication::clipboard()->setMimeData(data);
}

void BrowserWindow::copyText(const std::string& text)
{
    QGuiApplication::clipboard()->setText(QString::fromStdString(text));
}

void BrowserWindow::installPageTools(QMenu* view, QMenu* siteMenu)
{
    m_selectionSearch = new SelectionSearchButton(m_stack);
    connect(m_selectionSearch, &QToolButton::clicked, this, [this] {
        const std::string text = m_selectionSearch->selected();
        m_selectionSearch->leave();
        if (auto* tab = selectedTab(); tab && !text.empty())
            browser().searchFor(*tab, text);
    });

    auto toggle = [](QMenu* menu, const QString& text) {
        auto* action = menu->addAction(text);
        action->setCheckable(true);
        return action;
    };
    auto* pictures = toggle(siteMenu, QStringLiteral("Automatic Picture in Picture on This Site"));
    auto* dark = toggle(view, QStringLiteral("Dark Pages"));
    auto* site = toggle(siteMenu, QStringLiteral("Dark Page on This Site"));
    connect(pictures, &QAction::triggered, this, [this](bool on) {
        if (auto* tab = selectedTab())
            browser().pageTools().allowPictureInPicture(*tab, on);
    });
    connect(dark, &QAction::triggered, this, [](bool on) {
        browser().profile().darkPages.enabled = on;
        browser().applySettings();
        browser().saveSoon();
    });
    connect(site, &QAction::triggered, this, [this](bool on) {
        if (auto* tab = selectedTab())
            browser().pageTools().setDarkens(*tab, on);
    });
    connect(view, &QMenu::aboutToShow, this, [this, pictures, dark, site] {
        auto* tab = m_model ? selectedTab() : nullptr;
        auto& tools = browser().pageTools();
        const bool web = tab && (tab->url().starts_with("http://") || tab->url().starts_with("https://"));
        const bool moves = web && browser().profile().autoPictureInPicture.enabled;
        pictures->setEnabled(moves);
        pictures->setChecked(moves && tools.pictureInPictureAllowed(*tab));
        dark->setChecked(browser().profile().darkPages.enabled);
        const bool active = web && tools.darkPagesActive(*tab);
        // A private tab's site is not written to the profile.
        site->setEnabled(active && !tab->unrecorded());
        site->setChecked(active && tools.darkens(*tab));
    });
}

void BrowserWindow::selectionSearch(const summit::selectionsearch::Selection* selection)
{
    if (!m_selectionSearch)
        return;
    auto* tab = selection ? selectedTab() : nullptr;
    auto* page = tab ? pageWidget(*tab) : nullptr;
    if (!page || !page->isVisible() || !isActiveWindow()) {
        m_selectionSearch->leave();
        return;
    }
    const QSize size = m_selectionSearch->sizeHint();
    const auto place = summit::selectionsearch::Place(*selection, page->width(), page->height(), size.width(), size.height());
    if (!place) {
        m_selectionSearch->leave();
        return;
    }
    m_selectionSearch->show(selection->text, page->mapTo(m_selectionSearch->parentWidget(), QPoint(int(place->x), int(place->y))));
}

} // namespace summit::kde
