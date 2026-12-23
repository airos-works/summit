// Summit for KDE: the Find and Replace bar (#710). What it does is in
// common/ReplaceSession.cpp. docs/linux.md.
#include "BrowserWindow.h"
#include "Announce.h"
#include "WebViewWidget.h"

#include <QCheckBox>
#include <QGridLayout>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStyle>
#include <QToolButton>

namespace summit::kde {

namespace {

// Escape, and Return with Shift, anywhere in the bar.
class ReplaceBar final : public QWidget {
public:
    using QWidget::QWidget;
    std::function<void()> close, previous;

protected:
    bool event(QEvent* event) override
    {
        // Before the window's own Escape.
        if (event->type() == QEvent::ShortcutOverride && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            event->accept();
            return true;
        }
        return QWidget::event(event);
    }
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Escape)
            close();
        else if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && (event->modifiers() & Qt::ShiftModifier))
            previous();
        else
            QWidget::keyPressEvent(event);
    }
};

} // namespace

QWidget* BrowserWindow::buildReplaceBar(QWidget* parent)
{
    auto* bar = new ReplaceBar(parent);
    m_replaceBar = bar;
    auto* grid = new QGridLayout(bar);
    grid->setContentsMargins(6, 3, 6, 3);
    auto entry = [bar](const QString& name) {
        auto* line = new QLineEdit(bar);
        line->setPlaceholderText(name);
        line->setAccessibleName(name);
        line->setMinimumWidth(120);
        return line;
    };
    auto tool = [bar](const QString& icon, QStyle::StandardPixmap standard, const QString& name) {
        auto* button = new QToolButton(bar);
        button->setIcon(QIcon::fromTheme(icon, bar->style()->standardIcon(standard)));
        button->setAutoRaise(true);
        button->setToolTip(name);
        button->setAccessibleName(name);
        return button;
    };
    m_replaceFind = entry(QStringLiteral("Find in the field"));
    m_replaceWith = entry(QStringLiteral("Replace with"));
    auto* previous = tool(QStringLiteral("go-up"), QStyle::SP_ArrowUp, QStringLiteral("Previous Match"));
    auto* next = tool(QStringLiteral("go-down"), QStyle::SP_ArrowDown, QStringLiteral("Next Match"));
    auto* matchCase = new QCheckBox(QStringLiteral("&Match case"), bar);
    auto* words = new QCheckBox(QStringLiteral("Whole &words"), bar);
    auto* one = new QPushButton(QStringLiteral("&Replace"), bar);
    auto* all = new QPushButton(QStringLiteral("Replace &All"), bar);
    auto* undo = new QPushButton(QStringLiteral("&Undo"), bar);
    auto* close = tool(QStringLiteral("dialog-close"), QStyle::SP_TitleBarCloseButton, QStringLiteral("Close"));
    auto* status = new QLabel(bar);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    auto* row = new QHBoxLayout;
    for (QWidget* widget : std::initializer_list<QWidget*> { previous, next, matchCase, words })
        row->addWidget(widget);
    row->addStretch(1);
    row->addWidget(close);
    auto* second = new QHBoxLayout;
    for (QWidget* widget : std::initializer_list<QWidget*> { one, all, undo })
        second->addWidget(widget);
    second->addWidget(status, 1);
    grid->addWidget(m_replaceFind, 0, 0);
    grid->addLayout(row, 0, 1);
    grid->addWidget(m_replaceWith, 1, 0);
    grid->addLayout(second, 1, 1);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 2);
    setTabOrder(m_replaceFind, m_replaceWith);
    undo->hide();
    bar->hide();

    auto options = [this, matchCase, words] {
        m_replace.setOptions(m_replaceFind->text().toStdString(), m_replaceWith->text().toStdString(), matchCase->isChecked(), words->isChecked());
    };
    connect(m_replaceFind, &QLineEdit::textChanged, this, options);
    connect(m_replaceWith, &QLineEdit::textChanged, this, options);
    connect(matchCase, &QCheckBox::toggled, this, options);
    connect(words, &QCheckBox::toggled, this, options);
    connect(m_replaceFind, &QLineEdit::returnPressed, this, [this] {
        m_replace.next(!(QGuiApplication::keyboardModifiers() & Qt::ShiftModifier));
    });
    connect(m_replaceWith, &QLineEdit::returnPressed, this, [this] { m_replace.replace(); });
    connect(previous, &QToolButton::clicked, this, [this] { m_replace.next(false); });
    connect(next, &QToolButton::clicked, this, [this] { m_replace.next(true); });
    connect(one, &QPushButton::clicked, this, [this] { m_replace.replace(); });
    connect(all, &QPushButton::clicked, this, [this] { m_replace.replaceAll(); });
    connect(undo, &QPushButton::clicked, this, [this] { m_replace.undoAll(); });
    connect(close, &QToolButton::clicked, this, [this] { showReplaceBar(false); });
    bar->close = [this] { showReplaceBar(false); };
    bar->previous = [this] { m_replace.next(false); };

    m_replace.selected = [this](const std::string& text) {
        m_replaceFind->setText(QString::fromStdString(text));
        m_replaceFind->selectAll();
    };
    m_replace.changed = [=](const summit::desktop::ReplaceSession::Status& now) {
        status->setText(QString::fromStdString(now.text));
        announce(bar, status->text());
        one->setEnabled(now.canReplace);
        all->setEnabled(now.canReplace);
        previous->setEnabled(now.usable && !now.working);
        next->setEnabled(now.usable && !now.working);
        undo->setVisible(now.canUndo);
    };
    m_replace.tooLong = [this](int seconds) {
        confirmWithOption("Replace without Undo?",
            "The field is so large that replacing everything in a way that can be undone takes about " + std::to_string(seconds) + " seconds.",
            "Without Undo", {}, [this](bool yes, bool) { yes ? m_replace.replaceAll(true) : m_replace.stop(); });
    };
    return bar;
}

void BrowserWindow::showReplaceBar(bool show)
{
    auto* tab = selectedTab();
    if (show && tab && tab->view()) {
        selectionSearch(nullptr);
        if (m_findBar->isVisible())
            showFindBar(false);
        m_replaceBar->show();
        m_replace.start(*tab);
        m_replaceFind->setFocus();
        m_replaceFind->selectAll();
        return;
    }
    if (!m_replaceBar->isVisible())
        return;
    m_replaceBar->hide();
    // The field in the page again.
    if (tab)
        if (auto* page = pageWidget(*tab))
            page->setFocus();
    m_replace.end();
}

} // namespace summit::kde
