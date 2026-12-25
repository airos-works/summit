// Spaces' themes on KDE (#1035): drawing one behind the vertical tabs'
// sidebar, and the dialog that edits it. What of a theme shows, so that text
// stays readable, is src/core/SpaceTheme.h's. docs/spaces.md.
#include "BrowserWindow.h"
#include "core/TabStrip.h"

#include <QBoxLayout>
#include <QColorDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFormLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>

#include <algorithm>

using summit::SpaceTheme;
using summit::desktop::Browser;

namespace summit::kde {
namespace {
// Text and background this far apart are a high contrast colour scheme's
// (black and white have 21, Breeze's have 13 and 15).
constexpr double kHighContrast = 18;

QString qt(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}
uint32_t RGB(const QColor& color) { return color.rgb() & 0xffffff; }

const QImage& Grain()
{
    static const QImage image = [] {
        QImage pixels(summit::kGrainSize, summit::kGrainSize, QImage::Format_ARGB32);
        const auto& tile = summit::GrainTile();
        for (int y = 0; y < summit::kGrainSize; ++y)
            for (int x = 0; x < summit::kGrainSize; ++x) {
                const size_t at = 2 * (size_t(y) * summit::kGrainSize + x);
                pixels.setPixel(x, y, qRgba(tile[at], tile[at], tile[at], tile[at + 1]));
            }
        return pixels.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }();
    return image;
}

void Draw(QPainter& painter, const QRect& area, int angle, const summit::ThemePaint& paint, double ratio)
{
    if (paint.stops.empty())
        return;
    const auto line = summit::ThemeLine(angle, area.width(), area.height());
    QLinearGradient gradient(area.topLeft() + QPointF(line[0], line[1]), area.topLeft() + QPointF(line[2], line[3]));
    for (size_t i = 0; i < paint.stops.size(); ++i)
        gradient.setColorAt(paint.stops.size() > 1 ? double(i) / double(paint.stops.size() - 1) : 0, QColor(QRgb(paint.stops[i])));
    painter.fillRect(area, gradient);
    if (paint.grain <= 0)
        return;
    // One of its pixels for each of the screen's.
    QPixmap grain = QPixmap::fromImage(Grain());
    grain.setDevicePixelRatio(ratio);
    painter.save();
    painter.setOpacity(paint.grain);
    painter.drawTiledPixmap(area, grain);
    painter.restore();
}

summit::ThemeSurface Surface(uint32_t background, uint32_t text, uint32_t faded)
{
    return { background, { { text }, { text, summit::ReadableFade({ text, summit::ThemeFade(text, faded, background) }, background) } } };
}

// One side of the editor's preview: a sidebar in Breeze's light or dark
// colours.
class ThemePreview final : public QWidget {
public:
    ThemePreview(bool dark, QWidget* parent)
        : QWidget(parent)
        , m_dark(dark)
    {
        setMinimumSize(190, 5 * row() + 16);
        setAccessibleName(dark ? QStringLiteral("Preview in dark colours") : QStringLiteral("Preview in light colours"));
    }
    // Whether it is weaker than chosen.
    bool show(const SpaceTheme& theme)
    {
        m_angle = theme.angle;
        m_paint = summit::PaintTheme(theme, Surface(background(), text(), m_dark ? 0x676a6b : 0xa1a1a5));
        update();
        return m_paint.lowered;
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        Draw(painter, rect(), m_angle, m_paint, devicePixelRatioF());
        QColor ink = QColor(QRgb(text()));
        int top = 8;
        auto line = [&](const QString& words, bool selected, bool bold, double alpha) {
            const QRect place(6, top, width() - 12, row());
            if (selected) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(QColor(QRgb(m_dark ? 0x141618 : 0xffffff)));
                painter.setRenderHint(QPainter::Antialiasing);
                painter.drawRoundedRect(place, 4, 4);
            }
            QFont face = font();
            face.setBold(bold);
            painter.setFont(face);
            ink.setAlphaF(alpha);
            painter.setPen(ink);
            painter.drawText(place.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::TextSingleLine, painter.fontMetrics().elidedText(words, Qt::ElideRight, place.width() - 16));
            top += row();
        };
        line(m_dark ? QStringLiteral("Dark") : QStringLiteral("Light"), false, true, 1);
        top += row() / 4;
        line(QStringLiteral("Selected Tab"), true, false, 1);
        line(QStringLiteral("Open Tab"), false, false, 1);
        line(QStringLiteral("Sleeping Tab"), false, false, m_paint.alphas.size() > 1 ? m_paint.alphas[1] : 1);
    }

private:
    int row() const { return fontMetrics().height() + 12; }
    uint32_t background() const { return m_dark ? 0x202326 : 0xeff0f1; }
    uint32_t text() const { return m_dark ? 0xfcfcfc : 0x232629; }
    bool m_dark;
    int m_angle = 180;
    summit::ThemePaint m_paint;
};
}

QColor FadedText(const QPalette& palette, const QColor& background)
{
    QColor color = palette.color(QPalette::WindowText);
    color.setAlphaF(Surface(RGB(background), RGB(color), RGB(palette.color(QPalette::Disabled, QPalette::WindowText))).texts[1].alpha);
    return color;
}

void TabSidebar::setTheme(const std::optional<SpaceTheme>& theme)
{
    if (theme == m_theme)
        return;
    m_theme = theme;
    refresh();
}

void TabSidebar::setTint(const QColor& tint)
{
    if (tint == m_tint)
        return;
    m_tint = tint;
    refresh();
}

QColor TabSidebar::background() const
{
    const QColor base = palette().color(QPalette::Window);
    if (!m_tint.isValid())
        return base;
    // A light tint of the space's colour.
    auto part = [](int from, int to) { return static_cast<int>(from + (to - from) * 0.13 + 0.5); };
    return QColor(part(base.red(), m_tint.red()), part(base.green(), m_tint.green()), part(base.blue(), m_tint.blue()));
}

void TabSidebar::refresh()
{
    const uint32_t window = RGB(palette().color(QPalette::Window)), text = RGB(palette().color(QPalette::WindowText));
    const QColor before = m_faded;
    const bool themedBefore = themed();
    m_paint = {};
    // Under high contrast the space has its mark's ring only.
    if (m_theme && summit::ColorContrast(window, text) < kHighContrast) {
        m_paint = summit::PaintTheme(*m_theme, Surface(window, text, RGB(palette().color(QPalette::Disabled, QPalette::WindowText))));
        m_faded = palette().color(QPalette::WindowText);
        m_faded.setAlphaF(m_paint.alphas[1]);
    } else
        m_faded = FadedText(palette(), background());
    update();
    if ((m_faded != before || themed() != themedBefore) && fadedChanged)
        fadedChanged();
}

QColor TabSidebar::fadedText() const
{
    return m_faded.isValid() ? m_faded : FadedText(palette(), background());
}

bool TabSidebar::event(QEvent* event)
{
    const bool done = QWidget::event(event);
    // Another colour scheme, or the colours of a window in the background.
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::WindowActivate || event->type() == QEvent::WindowDeactivate)
        refresh();
    return done;
}

void TabSidebar::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    if (!m_paint.stops.empty())
        Draw(painter, rect(), m_theme->angle, m_paint, devicePixelRatioF());
    else if (m_tint.isValid())
        painter.fillRect(rect(), background());
}

// The theme of a space: one to three colours, how they run and how strong
// they are, with what comes of it in light and dark colours.
void BrowserWindow::editSpaceTheme(const std::string& id)
{
    static const QString kOrdinals[] = { QStringLiteral("First colour"), QStringLiteral("Second colour"), QStringLiteral("Third colour") };
    const auto entry = summit::ResolveSpace(Browser::shared().spaces(), id);
    SpaceTheme theme;
    if (entry.space.theme)
        theme = *entry.space.theme;
    else
        theme.colors = { summit::FindGroupColor(entry.space.color.empty() ? "blue" : entry.space.color).rgb };

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Theme of “%1”").arg(qt(entry.space.name)));
    auto* layout = new QVBoxLayout(&dialog);
    auto* previews = new QHBoxLayout;
    previews->setSpacing(0);
    auto* light = new ThemePreview(false, &dialog);
    auto* dark = new ThemePreview(true, &dialog);
    previews->addWidget(light);
    previews->addWidget(dark);
    layout->addLayout(previews);
    // Its place stays when it is empty, so that nothing jumps.
    auto* note = new QLabel(&dialog);
    note->setWordWrap(true);
    note->setMinimumHeight(2 * note->fontMetrics().lineSpacing());
    note->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    layout->addWidget(note);

    auto* form = new QFormLayout;
    layout->addLayout(form);
    auto* colors = new QWidget(&dialog);
    auto* list = new QVBoxLayout(colors);
    list->setContentsMargins(0, 0, 0, 0);
    QPushButton* buttons[summit::kMaxThemeColors];
    QToolButton* removes[summit::kMaxThemeColors];
    for (size_t i = 0; i < summit::kMaxThemeColors; ++i) {
        auto* row = new QHBoxLayout;
        buttons[i] = new QPushButton(colors);
        buttons[i]->setAutoDefault(false);
        removes[i] = new QToolButton(colors);
        removes[i]->setIcon(QIcon::fromTheme(QStringLiteral("list-remove"), style()->standardIcon(QStyle::SP_TitleBarCloseButton)));
        removes[i]->setAutoRaise(true);
        removes[i]->setFocusPolicy(Qt::StrongFocus);
        removes[i]->setToolTip(QStringLiteral("Remove %1").arg(kOrdinals[i].toLower()));
        removes[i]->setAccessibleName(removes[i]->toolTip());
        row->addWidget(buttons[i], 1);
        row->addWidget(removes[i]);
        list->addLayout(row);
    }
    auto* add = new QPushButton(QIcon::fromTheme(QStringLiteral("list-add")), QStringLiteral("&Add Colour"), colors);
    add->setAutoDefault(false);
    list->addWidget(add, 0, Qt::AlignLeft);
    form->addRow(QStringLiteral("Colours:"), colors);
    auto* angle = new QSpinBox(&dialog);
    angle->setRange(0, 359);
    angle->setSingleStep(15);
    angle->setWrapping(true);
    angle->setSuffix(QStringLiteral("°"));
    angle->setToolTip(QStringLiteral("0° runs up, 90° to the right, 180° down"));
    angle->setValue(theme.angle);
    form->addRow(QStringLiteral("A&ngle:"), angle);
    auto slider = [&](const QString& label, int value) {
        auto* box = new QWidget(&dialog);
        auto* row = new QHBoxLayout(box);
        row->setContentsMargins(0, 0, 0, 0);
        auto* bar = new QSlider(Qt::Horizontal, box);
        bar->setRange(0, 100);
        bar->setSingleStep(5);
        bar->setPageStep(20);
        bar->setValue(value);
        auto* number = new QLabel(box);
        number->setMinimumWidth(number->fontMetrics().horizontalAdvance(QStringLiteral("100 %")));
        number->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        auto say = [number](int value) { number->setText(QStringLiteral("%1 %").arg(value)); };
        say(value);
        connect(bar, &QSlider::valueChanged, number, say);
        row->addWidget(bar, 1);
        row->addWidget(number);
        auto* title = new QLabel(label, &dialog);
        title->setBuddy(bar);
        form->addRow(title, box);
        return bar;
    };
    auto* strength = slider(QStringLiteral("&Strength:"), theme.strength);
    auto* grain = slider(QStringLiteral("&Grain:"), theme.grain);

    auto show = [&] {
        for (size_t i = 0; i < summit::kMaxThemeColors; ++i) {
            const bool used = i < theme.colors.size();
            buttons[i]->setVisible(used);
            removes[i]->setVisible(used && theme.colors.size() > 1);
            if (!used)
                continue;
            QPixmap swatch(buttons[i]->iconSize());
            swatch.fill(QColor(QRgb(theme.colors[i])));
            // The colour by its name, for whoever cannot see it.
            const QString name = QString::fromUtf8(summit::FindGroupColor(summit::NearestSpaceColor(theme.colors[i])).label);
            buttons[i]->setIcon(swatch);
            buttons[i]->setText(name + QStringLiteral(", ") + qt(summit::ThemeColorText(theme.colors[i])));
            buttons[i]->setAccessibleName(kOrdinals[i] + QStringLiteral(": ") + buttons[i]->text());
        }
        add->setEnabled(theme.colors.size() < summit::kMaxThemeColors);
        angle->setEnabled(theme.colors.size() > 1);
        const bool less = light->show(theme), lessDark = dark->show(theme);
        note->setText(less && lessDark ? QStringLiteral("Shown weaker than chosen, so that text stays readable.")
                : less ? QStringLiteral("Shown weaker than chosen in light colours, so that text stays readable.")
                : lessDark ? QStringLiteral("Shown weaker than chosen in dark colours, so that text stays readable.") : QString());
    };
    for (size_t i = 0; i < summit::kMaxThemeColors; ++i) {
        connect(buttons[i], &QPushButton::clicked, &dialog, [&, i] {
            const QColor chosen = QColorDialog::getColor(QColor(QRgb(theme.colors[i])), &dialog, kOrdinals[i]);
            if (!chosen.isValid())
                return;
            theme.colors[i] = RGB(chosen);
            show();
        });
        connect(removes[i], &QToolButton::clicked, &dialog, [&, i] {
            theme.colors.erase(theme.colors.begin() + i);
            show();
            buttons[std::min(i, theme.colors.size() - 1)]->setFocus();
        });
    }
    connect(add, &QPushButton::clicked, &dialog, [&] {
        // Not one that is there already.
        for (const char* name : { "pink", "yellow", "cyan", "blue" }) {
            const uint32_t rgb = summit::FindGroupColor(name).rgb;
            if (std::find(theme.colors.begin(), theme.colors.end(), rgb) != theme.colors.end())
                continue;
            theme.colors.push_back(rgb);
            break;
        }
        show();
        buttons[theme.colors.size() - 1]->setFocus();
    });
    connect(angle, &QSpinBox::valueChanged, &dialog, [&](int value) { theme.angle = value; show(); });
    connect(strength, &QSlider::valueChanged, &dialog, [&](int value) { theme.strength = value; show(); });
    connect(grain, &QSlider::valueChanged, &dialog, [&](int value) { theme.grain = value; show(); });

    auto* choices = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    choices->button(QDialogButtonBox::Ok)->setDefault(true);
    if (entry.space.theme) {
        auto* none = choices->addButton(QStringLiteral("No &Theme"), QDialogButtonBox::ResetRole);
        none->setAutoDefault(false);
        none->setToolTip(QStringLiteral("The space keeps the nearest colour"));
        connect(none, &QPushButton::clicked, &dialog, [&] {
            theme.colors.clear();
            dialog.accept();
        });
    }
    connect(choices, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(choices, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(choices);
    show();
    buttons[0]->setFocus();
    if (dialog.exec() == QDialog::Accepted && m_model)
        Browser::shared().setSpaceTheme(entry.id, theme);
}

} // namespace summit::kde
