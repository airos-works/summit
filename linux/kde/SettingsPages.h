#pragma once

#include <QFontMetrics>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyle>
#include <QVBoxLayout>
#include <algorithm>
#include <string>
#include <string_view>

namespace summit::kde {

// The pages of the settings, listed with their icons at the side as KDE's
// own applications have them (KPageDialog, without its library).
class SettingsPages final : public QWidget {
public:
    explicit SettingsPages(QWidget* parent)
        : QWidget(parent), fList(new QListWidget(this)), fTitle(new QLabel(this)), fStack(new QStackedWidget(this))
    {
        fList->setAccessibleName(QStringLiteral("Pages"));
        fList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        fList->setUniformItemSizes(true);
        auto font = fTitle->font();
        font.setPointSizeF(font.pointSizeF() * 1.3);
        fTitle->setFont(font);
        auto* side = new QVBoxLayout;
        side->addWidget(fTitle);
        side->addWidget(fStack, 1);
        auto* layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(fList);
        layout->addLayout(side, 1);
        connect(fList, &QListWidget::currentRowChanged, this, [this](int row) {
            if (row < 0)
                return;
            fStack->setCurrentIndex(row);
            fTitle->setText(fList->item(row)->text());
        });
    }

    void add(const char* name, const QString& title, const char* icon, QWidget* page)
    {
        fStack->addWidget(page);
        auto* item = new QListWidgetItem(QIcon::fromTheme(QString::fromLatin1(icon)), title);
        item->setData(Qt::UserRole, QString::fromLatin1(name));
        // Some room between the rows.
        const int side = fList->style()->pixelMetric(QStyle::PM_ListViewIconSize, nullptr, fList);
        fList->setIconSize(QSize(side, side));
        const QSize size(side + fList->fontMetrics().horizontalAdvance(title) + 28, std::max(side, fList->fontMetrics().height()) + 14);
        item->setSizeHint(size);
        fList->addItem(item);
        fWidth = std::max(fWidth, size.width());
        fList->setFixedWidth(fWidth + 2 * fList->frameWidth() + fList->verticalScrollBar()->sizeHint().width());
        if (fList->count() == 1)
            fList->setCurrentRow(0);
    }

    // A page of group boxes, which scrolls up and down.
    QVBoxLayout* addScrolled(const char* name, const QString& title, const char* icon)
    {
        auto* scroll = new QScrollArea(fStack);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        // Tab goes to its settings, which it scrolls to, not to itself unseen.
        scroll->setFocusPolicy(Qt::NoFocus);
        auto* page = new QWidget(scroll);
        auto* layout = new QVBoxLayout(page);
        layout->setContentsMargins(0, 0, 0, 0);
        scroll->setWidget(page);
        add(name, title, icon, scroll);
        return layout;
    }

    void show(std::string_view name)
    {
        for (int i = 0; i < fList->count(); ++i)
            if (fList->item(i)->data(Qt::UserRole).toString().toStdString() == name)
                fList->setCurrentRow(i);
    }

    QWidget* current() const { return fStack->currentWidget(); }
    QListWidget* list() const { return fList; }

private:
    QListWidget* const fList;
    QLabel* const fTitle;
    QStackedWidget* const fStack;
    int fWidth = 0;
};

} // namespace summit::kde
