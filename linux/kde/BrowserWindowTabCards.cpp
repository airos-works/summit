// Summit for KDE: the card of the tab under the pointer (#713) and the cards
// of the tabs while Ctrl+Tab is held (#714). What they say is
// common/TabCards.cpp's. docs/browser-ui.md.
#include "BrowserWindow.h"
#include "Announce.h"

#include "common/Look.h"
#include "common/TabCards.h"

#include <QAccessible>
#include <QApplication>
#include <QElapsedTimer>
#include <QGridLayout>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QProxyStyle>
#include <QSlider>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

using summit::desktop::Browser;
using summit::desktop::Tab;
using summit::desktop::TabCard;
using summit::desktop::TabCards;

namespace summit::kde {

namespace {

Browser& browser()
{
    return Browser::shared();
}

QImage ImageOf(const summit::desktop::Icon& icon)
{
    return QImage(icon.pixels.data(), icon.width, icon.height, icon.stride, QImage::Format_ARGB32_Premultiplied).copy();
}

// A page's picture that fills its place with rounded corners, or the site's
// icon in the middle of it.
class PictureView final : public QWidget {
public:
    using QWidget::QWidget;
    void show(QImage picture, QImage icon)
    {
        m_picture = std::move(picture);
        m_icon = std::move(icon);
        update();
    }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        QPainterPath round;
        round.addRoundedRect(QRectF(rect()), 7, 7);
        QColor empty = palette().color(QPalette::WindowText);
        empty.setAlphaF(0.07f);
        painter.fillPath(round, empty);
        if (!m_picture.isNull()) {
            painter.setClipPath(round);
            // As wide as the place, from the page's top.
            const double scale = std::max(double(width()) / m_picture.width(), double(height()) / m_picture.height());
            painter.drawImage(QRectF(0, 0, m_picture.width() * scale, m_picture.height() * scale), m_picture);
            painter.setClipping(false);
            QColor edge = palette().color(QPalette::WindowText);
            edge.setAlphaF(0.2f);
            painter.setPen(edge);
            painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);
        } else if (!m_icon.isNull())
            painter.drawImage(QRectF(width() / 2.0 - 16, height() / 2.0 - 16, 32, 32), m_icon);
    }
private:
    QImage m_picture, m_icon;
};

// A line that ends in "…" where it does not fit.
class ElidedLabel final : public QLabel {
public:
    ElidedLabel(Qt::TextElideMode mode, QWidget* parent) : QLabel(parent), m_mode(mode)
    {
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        const QString shown = fontMetrics().elidedText(text(), m_mode, width());
        painter.setPen(palette().color(foregroundRole()));
        painter.drawText(rect(), int(alignment()) | Qt::TextSingleLine, shown);
    }
private:
    Qt::TextElideMode m_mode;
};

void Dim(QWidget* widget)
{
    QPalette palette = widget->palette();
    QColor color = palette.color(QPalette::WindowText);
    color.setAlphaF(0.65f);
    palette.setColor(QPalette::WindowText, color);
    widget->setPalette(palette);
}

struct JumpingSliderStyle final : QProxyStyle {
    int styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget, QStyleHintReturn* data) const override
    {
        return hint == SH_Slider_AbsoluteSetButtons ? int(Qt::LeftButton) : QProxyStyle::styleHint(hint, option, widget, data);
    }
};

} // namespace

struct BrowserWindow::CardWidgets final : QObject {
    explicit CardWidgets(BrowserWindow* window) : QObject(window), window(window)
    {
        for (auto* timer : { &open, &leave })
            timer->setSingleShot(true);
        open.setInterval(TabCards::kHoverDelay);
        leave.setInterval(TabCards::kLeaveDelay);
        connect(&open, &QTimer::timeout, this, [this] { this->window->showTabCard(hovered, false); });
        connect(&leave, &QTimer::timeout, this, [this] { this->window->closeTabCard(false); });
    }
    bool wanted() const
    {
        return window->m_model && browser().profile().tabPreferences.hoverCards && window->m_model->type() == "normal";
    }
    // The pointer is on a tab (0: on none).
    void hover(uint64_t tab)
    {
        if (focused)
            return;
        if (!tab || !wanted() || QApplication::mouseButtons() != Qt::NoButton || !window->isActiveWindow()) {
            left();
            return;
        }
        if (tab == shown)
            leave.stop();
        if (tab == hovered)
            return;
        hovered = tab;
        leave.stop();
        // From card to card at once.
        if (shown)
            window->showTabCard(tab, false);
        else
            open.start();
    }
    void left()
    {
        if (focused)
            return;
        hovered = 0;
        open.stop();
        if (shown && !leave.isActive())
            leave.start(); // time to reach the card
    }
    // The strip, the sidebar's tiles and the card itself.
    bool eventFilter(QObject* object, QEvent* event) override
    {
        const auto type = event->type();
        if (object == card) {
            if (type == QEvent::Enter)
                leave.stop();
            else if (type == QEvent::Leave)
                left();
            else if (type == QEvent::ShortcutOverride && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
                event->accept(); // the card's, not Stop's
                return true;
            } else if (type == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
                window->closeTabCard(false);
                return true;
            }
            return false;
        }
        switch (type) {
        case QEvent::Enter:
        case QEvent::MouseMove:
        case QEvent::HoverMove:
            if (object == bar) {
                const QPoint at = type == QEvent::MouseMove ? static_cast<QMouseEvent*>(event)->position().toPoint()
                    : type == QEvent::HoverMove              ? static_cast<QHoverEvent*>(event)->position().toPoint()
                                                             : bar->mapFromGlobal(QCursor::pos());
                // (A group's header is a part of its first tab.)
                const int index = bar->tabAt(at);
                hover(index >= 0 && window->tabRow(index).contains(at) ? bar->tabData(index).toULongLong() : 0);
            } else if (window->isPinTree(object)) {
                const auto* tree = static_cast<QWidget*>(object);
                hover(window->loadedPinAt(type == QEvent::MouseMove ? static_cast<QMouseEvent*>(event)->position().toPoint() : tree->mapFromGlobal(QCursor::pos())));
            } else
                hover(object->property("summitTab").toULongLong());
            break;
        case QEvent::Leave:
            left();
            break;
        case QEvent::MouseButtonPress:
        case QEvent::Wheel:
            // A press is for the tab: its card goes, and stays away until the
            // pointer is on another one.
            window->closeTabCard(true);
            break;
        case QEvent::ToolTip:
            // The card says what the tab's tooltip would. (A pin that is not
            // loaded has no card.)
            return wanted() && (object == bar || (window->isPinTree(object) ? window->loadedPinAt(static_cast<QHelpEvent*>(event)->pos())
                                                                            : object->property("summitTab").toULongLong()));
        default:
            break;
        }
        return false;
    }

    BrowserWindow* window;
    QTabBar* bar = nullptr;
    QFrame* card = nullptr;
    PictureView* picture = nullptr;
    QLabel *title = nullptr, *address = nullptr, *state = nullptr;
    QPushButton *pin = nullptr, *mute = nullptr;
    QWidget* media = nullptr;
    QToolButton* play = nullptr;
    QSlider* position = nullptr;
    QLabel* played = nullptr;
    QElapsedTimer moved; // since the person moved the position
    uint64_t hovered = 0, shown = 0;
    bool focused = false; // opened with Show Tab Details
    QTimer open, leave;
    QFrame* switcher = nullptr;
    int columns = 1;
    uint64_t said = 0;
};

void BrowserWindow::installTabCards(QTabBar* bar)
{
    m_cards = new CardWidgets(this);
    m_cards->bar = bar;
    bar->setMouseTracking(true);
    bar->installEventFilter(m_cards);
    if (auto* pins = pinTreeView())
        pins->installEventFilter(m_cards);
    // The card opened for the keyboard goes with its focus.
    connect(qApp, &QApplication::focusChanged, m_cards, [this](QWidget*, QWidget* now) {
        if (m_cards->focused && (!now || !m_cards->card->isAncestorOf(now)))
            closeTabCard(false);
    });
}

// A pinned tab's tile in the sidebar.
void BrowserWindow::watchTabTile(QWidget* tile, uint64_t tab)
{
    tile->setProperty("summitTab", QVariant::fromValue<qulonglong>(tab));
    tile->installEventFilter(m_cards);
}

void BrowserWindow::closeTabCard(bool keepHovered)
{
    if (!m_cards)
        return;
    m_cards->open.stop();
    m_cards->leave.stop();
    if (!keepHovered)
        m_cards->hovered = 0;
    if (!m_cards->shown)
        return;
    const bool focused = std::exchange(m_cards->focused, false);
    const bool within = m_cards->card->isAncestorOf(QApplication::focusWidget());
    m_cards->shown = 0;
    m_cards->card->hide();
    browser().tabCards().watch(0);
    if (focused && within && m_model)
        focusPage();
}

// focus: Show Tab Details, for the keyboard: the card has the focus and
// Escape closes it.
void BrowserWindow::showTabCard(uint64_t id, bool focus)
{
    Tab* tab = m_model ? m_model->find(id) : nullptr;
    if (!tab || QApplication::activePopupWidget()) {
        closeTabCard(false);
        return;
    }
    auto* cards = m_cards;
    if (!cards->card) {
        auto* card = new QFrame(this);
        card->setObjectName(QStringLiteral("tabCard"));
        card->setStyleSheet(QStringLiteral("QFrame#tabCard { background: palette(window); border: 1px solid palette(mid); border-radius: 9px; }"));
        card->setFixedWidth(TabCards::kPictureWidth * 9 / 10 + 22);
        card->installEventFilter(cards);
        auto* layout = new QVBoxLayout(card);
        layout->setContentsMargins(10, 10, 10, 10);
        layout->setSpacing(4);
        cards->picture = new PictureView(card);
        cards->picture->setFixedHeight(TabCards::kPictureHeight * 9 / 10);
        cards->title = new ElidedLabel(Qt::ElideRight, card);
        QFont bold = cards->title->font();
        bold.setBold(true);
        cards->title->setFont(bold);
        cards->address = new ElidedLabel(Qt::ElideMiddle, card);
        Dim(cards->address);
        cards->state = new QLabel(card);
        cards->state->setTextFormat(Qt::PlainText);
        cards->state->setWordWrap(true);
        auto* buttons = new QHBoxLayout;
        buttons->setContentsMargins(0, 4, 0, 0);
        cards->pin = new QPushButton(card);
        cards->mute = new QPushButton(card);
        for (auto* button : { cards->pin, cards->mute })
            buttons->addWidget(button, 1);
        connect(cards->pin, &QPushButton::clicked, this, [this] {
            if (Tab* tab = m_model ? m_model->find(m_cards->shown) : nullptr) {
                browser().setPinned(*tab, !tab->pinned());
                // The tab is elsewhere in the strip now.
                closeTabCard(false);
            }
        });
        connect(cards->mute, &QPushButton::clicked, this, [this] {
            if (Tab* tab = m_model ? m_model->find(m_cards->shown) : nullptr) {
                browser().setMuted(*tab, !tab->muted());
                updateTabCard();
            }
        });
        for (QWidget* part : { static_cast<QWidget*>(cards->picture), static_cast<QWidget*>(cards->title), static_cast<QWidget*>(cards->address),
                 static_cast<QWidget*>(cards->state) })
            layout->addWidget(part);
        // What the page plays (#1367).
        cards->media = new QWidget(card);
        auto* media = new QHBoxLayout(cards->media);
        media->setContentsMargins(0, 2, 0, 0);
        cards->play = new QToolButton(cards->media);
        cards->play->setAutoRaise(true);
        cards->play->setFocusPolicy(Qt::StrongFocus);
        cards->position = new QSlider(Qt::Horizontal, cards->media);
        cards->position->setAccessibleName(QStringLiteral("Position"));
        cards->position->setSingleStep(5);
        cards->position->setPageStep(15);
        // A click goes to that place, not one step towards it.
        auto* jumps = new JumpingSliderStyle;
        jumps->setParent(cards->position);
        cards->position->setStyle(jumps);
        cards->played = new QLabel(cards->media);
        cards->played->setTextFormat(Qt::PlainText);
        media->addWidget(cards->play);
        media->addWidget(cards->position, 1);
        media->addWidget(cards->played);
        connect(cards->play, &QToolButton::clicked, this, [this] {
            if (Tab* tab = m_model ? m_model->find(m_cards->shown) : nullptr) {
                browser().look().mediaCommand(*tab, "toggle");
                updateTabCard();
            }
        });
        connect(cards->position, &QSlider::valueChanged, this, [this](int seconds) {
            if (Tab* tab = m_model ? m_model->find(m_cards->shown) : nullptr) {
                m_cards->moved.start();
                browser().look().seek(*tab, seconds);
                updateTabCard();
            }
        });
        layout->addWidget(cards->media);
        layout->addLayout(buttons);
        cards->card = card;
    }
    // The pointer went over a tab on its way to the menu: its card is not to
    // come instead of this one.
    cards->open.stop();
    cards->leave.stop();
    if (focus)
        cards->hovered = 0;
    cards->shown = id;
    updateTabCard();
    // A page on the screen needs no picture.
    browser().tabCards().refresh(*tab, !m_model->onScreen(*tab), true);
    browser().tabCards().watch(id);
    cards->card->show();
    cards->card->raise();
    if (focus) {
        (cards->pin->isEnabled() ? cards->pin : cards->mute)->setFocus(Qt::OtherFocusReason);
        cards->focused = true;
    }
}

void BrowserWindow::updateTabCard()
{
    auto* cards = m_cards;
    Tab* tab = m_model && cards && cards->shown ? m_model->find(cards->shown) : nullptr;
    if (!tab)
        return;
    const TabCard card = browser().tabCards().card(*tab);
    const bool picture = card.pictured && !m_model->onScreen(*tab);
    cards->picture->show(picture && card.picture ? ImageOf(*card.picture) : QImage(), { });
    cards->picture->setVisible(picture);
    cards->title->setText(QString::fromStdString(card.title));
    cards->address->setText(QString::fromStdString(card.address));
    cards->address->setVisible(!card.address.empty() && card.address != card.title);
    cards->state->setText(QString::fromStdString(card.state));
    cards->state->setVisible(!card.state.empty());
    cards->pin->setText(card.pinned ? QStringLiteral("Unpin Tab") : QStringLiteral("Pin Tab"));
    cards->pin->setEnabled(card.canPin);
    cards->mute->setText(card.muted ? QStringLiteral("Unmute Tab") : QStringLiteral("Mute Tab"));
    cards->media->setVisible(card.media);
    const QString action = card.paused ? QStringLiteral("Play") : QStringLiteral("Pause");
    cards->play->setIcon(QIcon::fromTheme(card.paused ? QStringLiteral("media-playback-start") : QStringLiteral("media-playback-pause"),
        style()->standardIcon(card.paused ? QStyle::SP_MediaPlay : QStyle::SP_MediaPause)));
    cards->play->setToolTip(action);
    cards->play->setAccessibleName(action);
    cards->position->setEnabled(card.seekable);
    cards->played->setText(QString::fromStdString(card.played));
    // Not while it is being moved.
    if (!cards->position->isSliderDown() && (!cards->moved.isValid() || cards->moved.elapsed() > 1000)) {
        const QSignalBlocker quiet(cards->position);
        cards->position->setRange(0, std::max(1, int(card.duration)));
        cards->position->setValue(int(card.time));
    }
    cards->position->setAccessibleDescription(cards->played->text());
    cards->card->setAccessibleName(cards->title->text());
    cards->card->setAccessibleDescription(cards->state->text());

    // Clear of the whole strip: the card covers no other tab either.
    cards->card->adjustSize();
    const int index = indexOf(*tab);
    const bool vertical = m_tabSidebar->isVisible();
    QWidget* strip = vertical ? m_tabSidebar : static_cast<QWidget*>(cards->bar);
    const QRect whole(strip->mapTo(this, QPoint(0, 0)), strip->size());
    QRect at = whole;
    if (index >= 0 && cards->bar->isTabVisible(index)) {
        const QRect place = tabRow(index);
        at = QRect(cards->bar->mapTo(this, place.topLeft()), place.size());
    } else if (const QRect row = pinRowRect(*tab); row.isValid()) {
        at = row;
    } else {
        for (auto* tile : m_pinnedGrid->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly))
            if (tile->property("summitTab").toULongLong() == cards->shown)
                at = QRect(tile->mapTo(this, QPoint(0, 0)), tile->size());
    }
    QPoint corner = vertical ? QPoint(browser().sidebarOnRight() ? whole.left() - cards->card->width() - 5 : whole.right() + 5, at.top()) : QPoint(at.left(), whole.bottom() + 5);
    corner.setX(std::clamp(corner.x(), 4, std::max(4, width() - cards->card->width() - 4)));
    corner.setY(std::clamp(corner.y(), 4, std::max(4, height() - cards->card->height() - 4)));
    if (!vertical)
        corner.setY(whole.bottom() + 5); // cut off rather than over the tab
    cards->card->move(corner);
}

void BrowserWindow::tabCardRemoved(const Tab& tab)
{
    if (m_cards && m_cards->shown == tab.id())
        closeTabCard(false);
}

void BrowserWindow::tabCardChanged(Tab& tab)
{
    if (!m_cards)
        return;
    if (tab.id() == m_cards->shown)
        updateTabCard();
    if (m_cards->switcher)
        tabSwitcherChanged();
}

void BrowserWindow::tabSwitcherChanged()
{
    if (!m_cards || !m_model)
        return;
    closeTabCard(false);
    auto* cards = m_cards;
    if (auto* old = std::exchange(cards->switcher, nullptr)) {
        old->hide();
        old->deleteLater();
    }
    constexpr int kCard = 208, kRow = 178, kMargin = 72;
    const int columns = std::max(1, (width() - kMargin) / kCard);
    const int rows = std::clamp((height() - kMargin) / kRow, 1, 3);
    cards->columns = columns;
    size_t current = 0, first = 0, total = 0;
    const auto shown = m_model->switcherCards(static_cast<size_t>(columns) * rows, current, first, total);
    if (shown.empty())
        return;
    auto* panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("tabSwitcher"));
    panel->setStyleSheet(QStringLiteral(
        "QFrame#tabSwitcher { background: palette(window); border: 1px solid palette(mid); border-radius: 12px; }"
        "QFrame#tabSwitcherCard { border: 2px solid transparent; border-radius: 9px; }"
        "QFrame#tabSwitcherCard:hover { border-color: palette(mid); }"
        "QFrame#tabSwitcherCurrent { border: 2px solid palette(highlight); border-radius: 9px; background: palette(base); }"));
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(12, 12, 12, 12);
    auto* grid = new QGridLayout;
    grid->setSpacing(4);
    layout->addLayout(grid);
    for (size_t i = 0; i < shown.size(); ++i) {
        const auto& card = shown[i];
        auto* box = new QFrame(panel);
        box->setObjectName(i == current ? QStringLiteral("tabSwitcherCurrent") : QStringLiteral("tabSwitcherCard"));
        box->setFixedWidth(kCard - 4);
        auto* column = new QVBoxLayout(box);
        column->setContentsMargins(8, 8, 8, 8);
        column->setSpacing(6);
        const Tab* tab = m_model->find(card.tab);
        const QImage icon = tab && !tab->icon().empty() ? ImageOf(tab->icon()) : QImage();
        auto* picture = new PictureView(box);
        picture->setFixedSize(kCard - 24, (kCard - 24) * TabCards::kPictureHeight / TabCards::kPictureWidth);
        picture->show(card.picture ? ImageOf(*card.picture) : QImage(), icon);
        column->addWidget(picture);
        auto* line = new QHBoxLayout;
        line->setSpacing(6);
        if (!icon.isNull()) {
            auto* small = new QLabel(box);
            QPixmap pixmap = QPixmap::fromImage(icon.scaled(QSize(16, 16) * devicePixelRatioF(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
            pixmap.setDevicePixelRatio(devicePixelRatioF());
            small->setPixmap(pixmap);
            line->addWidget(small);
        }
        auto* title = new ElidedLabel(Qt::ElideRight, box);
        title->setText(QString::fromStdString(card.title));
        title->setAlignment(icon.isNull() ? Qt::AlignCenter : Qt::AlignLeft | Qt::AlignVCenter);
        line->addWidget(title, 1);
        column->addLayout(line);
        struct Pick final : QObject {
            Pick(QObject* parent, std::function<void()> run) : QObject(parent), run(std::move(run)) { }
            bool eventFilter(QObject*, QEvent* event) override
            {
                if (event->type() != QEvent::MouseButtonPress)
                    return false;
                run();
                return true;
            }
            std::function<void()> run;
        };
        box->installEventFilter(new Pick(box, [this, id = card.tab] {
            QMetaObject::invokeMethod(this, [this, id] {
                if (m_model)
                    m_model->pickInSwitcher(id);
            }, Qt::QueuedConnection);
        }));
        grid->addWidget(box, static_cast<int>(i) / columns, static_cast<int>(i) % columns);
    }
    if (total > shown.size()) {
        auto* count = new QLabel(QStringLiteral("%1 of %2").arg(first + current + 1).arg(total), panel);
        count->setAlignment(Qt::AlignCenter);
        layout->addWidget(count);
    }
    if (current < shown.size()) {
        panel->setAccessibleName(QString::fromStdString(shown[current].title));
        if (std::exchange(cards->said, shown[current].tab) != shown[current].tab)
            announce(this, panel->accessibleName(), true);
    }
    cards->switcher = panel;
    panel->adjustSize();
    panel->move((width() - panel->width()) / 2, std::max(0, (height() - panel->height()) / 2));
    panel->show();
    panel->raise();
}

// The arrow keys move through the cards too while Ctrl is held.
bool BrowserWindow::switcherKey(int key)
{
    if (!m_cards || !m_cards->switcher)
        return false;
    int steps = 0;
    switch (key) {
    case Qt::Key_Left: steps = -1; break;
    case Qt::Key_Right: steps = 1; break;
    case Qt::Key_Up: steps = -m_cards->columns; break;
    case Qt::Key_Down: steps = m_cards->columns; break;
    default: return false;
    }
    for (int i = 0; i < std::abs(steps); ++i)
        m_model->cycleTab(steps < 0);
    return true;
}

} // namespace summit::kde
