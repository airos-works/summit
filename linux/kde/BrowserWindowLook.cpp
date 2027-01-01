// Summit for KDE: website colours (#643), Page Tweaks (#637) and the media
// and call cards (#646) of a browser window, as air/OS's
// (src/ui/BrowserWindowWebsiteColors.cpp, BrowserWindowPageTweaks.cpp,
// PageTweaksPanel.cpp, BrowserWindowMediaCards.cpp); the shared part is
// linux/common/Look.cpp.
#include "BrowserWindow.h"
#include "NavigationIcon.h"

#include <QCheckBox>
#include <QScrollArea>
#include <QScreen>
#include <QComboBox>
#include <QFontDatabase>
#include <QFrame>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QSlider>
#include <QGridLayout>
#include <QColorDialog>
#include <QListWidget>
#include <QMenu>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <string>
#include <vector>

using summit::desktop::Browser;
using summit::desktop::MediaCard;
using summit::desktop::Tab;

namespace summit::kde {

std::vector<std::string> FontFamilies()
{
    std::vector<std::string> names;
    for (const QString& family : QFontDatabase::families()) {
        if (QFontDatabase::isPrivateFamily(family))
            continue;
        // A family of several foundries is "Nimbus Sans [urw]" to Qt; pages
        // and extensions know it as "Nimbus Sans".
        const auto foundry = family.endsWith(QLatin1Char(']')) ? family.lastIndexOf(QStringLiteral(" [")) : -1;
        names.push_back((foundry > 0 ? family.left(foundry) : family).toStdString());
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

namespace {

Browser& browser()
{
    return Browser::shared();
}

QString qt(const std::string& text)
{
    return QString::fromStdString(text);
}

constexpr int kTextSizes[] = { 80, 90, 100, 110, 125, 150, 175, 200 };

QPixmap CardPicture(const MediaCard& card, const Tab* tab)
{
    QImage image;
    if (!card.artwork.empty())
        image.loadFromData(reinterpret_cast<const uchar*>(card.artwork.data()), static_cast<int>(card.artwork.size()), "PNG");
    else if (tab && !tab->icon().empty())
        image = QImage(tab->icon().pixels.data(), tab->icon().width, tab->icon().height, tab->icon().stride,
            QImage::Format_ARGB32_Premultiplied).copy();
    if (image.isNull())
        return QIcon::fromTheme(card.call ? QStringLiteral("call-start") : QStringLiteral("audio-x-generic")).pixmap(40, 40);
    return QPixmap::fromImage(image.scaled(40, 40, Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

std::string CardShape(const MediaCard& card)
{
    return std::to_string(card.tab) + (card.call ? "c" : "m") + (card.session ? "s" : "") + (card.video ? "v" : "")
        + (card.camera ? "k" : "") + (card.microphone ? "u" : "");
}

} // namespace

// ---------------------------------------------------------------- website colours

void BrowserWindow::websiteColorChanged()
{
    setExtensionTheme(m_extensionTheme);
}

// ---------------------------------------------------------------- Page Tweaks

void BrowserWindow::buildTweaksButton()
{
    m_tweaksButton = new QToolButton(m_toolbar);
    m_tweaksButton->setAutoRaise(true);
    m_tweaksButton->setIcon(navigationIcon(NavigationIcon::Tweaks));
    m_tweaksButton->setText(QStringLiteral("Tweaks"));
    m_tweaksButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_tweaksButton->setToolTip(QStringLiteral("Page Tweaks: this site's look"));
    connect(m_tweaksButton, &QToolButton::clicked, this, [this] { showTweaksPanel(); });
    m_toolbar->addWidget(m_tweaksButton);
}

void BrowserWindow::showTweaksPanel()
{
    if (m_tweaksPanel) {
        m_tweaksPanel->close();
        return;
    }
    // Under its button, which Compact Mode may have hidden (#686).
    if (m_model->chromeHides() && !m_model->chromeShown().top) {
        withChrome([this] { showTweaksPanel(); });
        return;
    }
    Tab* tab = selectedTab();
    const std::string host = tab ? summit::PageTweakHost(tab->url()) : std::string();
    m_tweaksTab = tab ? tab->id() : 0;
    auto* panel = new QFrame(this, Qt::Popup);
    panel->setAttribute(Qt::WA_DeleteOnClose);
    panel->setFrameShape(QFrame::StyledPanel);
    panel->setMinimumWidth(360);
    auto* frame = new QVBoxLayout(panel);
    auto* scroll = new QScrollArea(panel);
    scroll->setWidgetResizable(true);
    auto* content = new QWidget(scroll);
    scroll->setWidget(content);
    frame->addWidget(scroll);
    auto* layout = new QVBoxLayout(content);
    auto* site = new QLabel(host.empty() ? QStringLiteral("Page Tweaks are for websites (http and https pages).") : qt(host), panel);
    QFont heading = site->font();
    heading.setBold(true);
    heading.setPointSizeF(heading.pointSizeF() * 1.2);
    site->setFont(heading);
    layout->addWidget(site);
    auto show = [&] {
        panel->resize(480, std::min(760, screen()->availableGeometry().height() - 96));
        QWidget* anchor = m_tweaksButton && m_tweaksButton->isVisible() ? static_cast<QWidget*>(m_tweaksButton) : static_cast<QWidget*>(m_toolbar);
        panel->move(anchor->mapToGlobal(QPoint(anchor->width() - panel->width(), anchor->height())));
        panel->show();
    };
    m_tweaksPanel = panel;
    if (host.empty()) {
        show();
        return;
    }
    const bool saved = !tab->unrecorded();
    const summit::PageTweak tweak = browser().look().tweak(host);
    auto change = [this](std::function<void(summit::PageTweak&)> edit) {
        if (Tab* tab = m_model ? m_model->find(m_tweaksTab) : nullptr)
            browser().look().changeTweak(*tab, edit);
    };
    auto check = [&](const char* label, bool on, std::function<void(summit::PageTweak&, bool)> set) {
        auto* box = new QCheckBox(QString::fromUtf8(label), panel);
        box->setChecked(on);
        box->setEnabled(saved);
        connect(box, &QCheckBox::toggled, panel, [change, set](bool on) { change([&](summit::PageTweak& tweak) { set(tweak, on); }); });
        layout->addWidget(box);
    };
    check("On for this site", !tweak.off, [](summit::PageTweak& tweak, bool on) { tweak.off = !on; });
    check("Dark", tweak.dark, [](summit::PageTweak& tweak, bool on) { tweak.dark = on; });
    auto* fontRow = new QHBoxLayout;
    fontRow->addWidget(new QLabel(QStringLiteral("Font:"), panel));
    auto* font = new QComboBox(panel);
    font->addItem(QStringLiteral("The page's own"));
    const auto families = FontFamilies();
    for (size_t i = 0; i < families.size() && i < 400; ++i)
        font->addItem(qt(families[i]));
    if (!tweak.font.empty())
        font->setCurrentIndex(std::max(0, font->findText(qt(tweak.font))));
    font->setEnabled(saved);
    connect(font, &QComboBox::activated, panel, [change, font](int index) {
        const std::string name = index <= 0 ? std::string() : font->itemText(index).toStdString();
        change([&](summit::PageTweak& tweak) { tweak.font = name; });
    });
    fontRow->addWidget(font, 1);
    layout->addLayout(fontRow);
    auto* sizeRow = new QHBoxLayout;
    sizeRow->addWidget(new QLabel(QStringLiteral("Text size:"), panel));
    auto* size = new QComboBox(panel);
    for (int percent : kTextSizes) {
        size->addItem(QString::number(percent) + QStringLiteral(" %"), percent);
        if (percent == tweak.textSize)
            size->setCurrentIndex(size->count() - 1);
    }
    if (size->findData(tweak.textSize) < 0)
        size->setCurrentIndex(size->findData(100));
    size->setEnabled(saved);
    connect(size, &QComboBox::activated, panel, [change, size](int index) {
        const int percent = size->itemData(index).toInt();
        change([&](summit::PageTweak& tweak) { tweak.textSize = percent; });
    });
    sizeRow->addWidget(size, 1);
    layout->addLayout(sizeRow);
    check("Hide sticky headers", tweak.hideSticky, [](summit::PageTweak& tweak, bool on) { tweak.hideSticky = on; });
    check("Allow copy and paste", tweak.allowCopy, [](summit::PageTweak& tweak, bool on) { tweak.allowCopy = on; });
    auto* caseRow = new QHBoxLayout;
    auto* caseLabel = new QLabel(QStringLiteral("Capitals:"), panel);
    caseRow->addWidget(caseLabel);
    auto* cases = new QComboBox(panel);
    caseLabel->setBuddy(cases);
    for (const auto& [label, value] : desktop::kLetterCases)
        cases->addItem(QString::fromUtf8(label), QString::fromUtf8(value));
    cases->setCurrentIndex(std::max(0, cases->findData(qt(tweak.letterCase))));
    cases->setEnabled(saved);
    connect(cases, &QComboBox::activated, panel, [change, cases](int index) {
        const std::string value = cases->itemData(index).toString().toStdString();
        change([&](summit::PageTweak& tweak) { tweak.letterCase = value; });
    });
    caseRow->addWidget(cases, 1);
    layout->addLayout(caseRow);
    // Colors (#1362): a tint over the page, and filters.
    auto* colors = new QGridLayout;
    auto* tint = new QCheckBox(QStringLiteral("Tint"), panel);
    tint->setChecked(!tweak.tint.empty());
    tint->setEnabled(saved);
    auto* color = new QPushButton(QStringLiteral("Color…"), panel);
    color->setEnabled(saved);
    auto shade = std::make_shared<QColor>(tweak.tint.empty() ? QStringLiteral("#ffc864") : qt(tweak.tint));
    auto paint = [color, shade] {
        QPixmap swatch(16, 16);
        swatch.fill(*shade);
        color->setIcon(QIcon(swatch));
    };
    paint();
    auto shaded = [change, shade, tint] {
        const std::string chosen = tint->isChecked() ? shade->name().toStdString() : std::string();
        change([&](summit::PageTweak& tweak) { tweak.tint = chosen; });
    };
    connect(tint, &QCheckBox::toggled, panel, shaded);
    connect(color, &QPushButton::clicked, panel, [panel, tint, shade, paint, shaded] {
        auto* dialog = new QColorDialog(*shade, panel);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(QStringLiteral("Tint"));
        connect(dialog, &QColorDialog::colorSelected, panel, [tint, shade, paint, shaded](const QColor& chosen) {
            *shade = chosen;
            paint();
            // A color chosen is a tint wanted.
            if (tint->isChecked())
                shaded();
            else
                tint->setChecked(true);
        });
        dialog->open();
    });
    colors->addWidget(tint, 0, 0);
    colors->addWidget(color, 0, 1);
    for (size_t i = 0; i < std::size(desktop::kTweakScales); ++i) {
        const auto& scale = desktop::kTweakScales[i];
        const int line = int(i) + 1;
        auto* label = new QLabel(QString::fromUtf8(scale.label) + QLatin1Char(':'), panel);
        auto* slider = new QSlider(Qt::Horizontal, panel);
        slider->setRange(scale.least, scale.most);
        slider->setSingleStep(5);
        slider->setPageStep(10);
        slider->setValue(tweak.*scale.part);
        slider->setEnabled(saved);
        label->setBuddy(slider);
        auto* value = new QLabel(panel);
        value->setMinimumWidth(value->fontMetrics().horizontalAdvance(QStringLiteral("200 %")));
        value->setText(QStringLiteral("%1 %").arg(slider->value()));
        connect(slider, &QSlider::valueChanged, panel, [this, value, part = scale.part](int now) {
            value->setText(QStringLiteral("%1 %").arg(now));
            if (Tab* tab = m_model ? m_model->find(m_tweaksTab) : nullptr)
                browser().look().changeTweakSoon(*tab, part, now);
        });
        colors->addWidget(label, line, 0);
        colors->addWidget(slider, line, 1);
        colors->addWidget(value, line, 2);
    }
    layout->addLayout(colors);
    // Edit Text: this page only, never kept.
    m_tweaksEdit = new QPushButton(QStringLiteral("Edit Text"), panel);
    m_tweaksEdit->setToolTip(QStringLiteral("Lets you change the text of this page (until it is loaded again)"));
    connect(m_tweaksEdit, &QPushButton::clicked, panel, [this] {
        if (Tab* tab = m_model ? m_model->find(m_tweaksTab) : nullptr)
            browser().look().toggleEditText(*tab);
    });
    auto* editRow = new QHBoxLayout;
    editRow->addWidget(m_tweaksEdit);
    editRow->addStretch(1);
    layout->addLayout(editRow);
    layout->addWidget(new QLabel(QStringLiteral("Hidden elements (Block Element…):"), panel));
    m_tweaksHidden = new QListWidget(panel);
    m_tweaksHidden->setMaximumHeight(110);
    m_tweaksHidden->setEnabled(saved);
    layout->addWidget(m_tweaksHidden);
    auto* remove = new QPushButton(QStringLiteral("Show Again"), panel);
    remove->setEnabled(false);
    connect(m_tweaksHidden, &QListWidget::currentRowChanged, remove, [this, remove](int) {
        auto* item = m_tweaksHidden ? m_tweaksHidden->currentItem() : nullptr;
        remove->setEnabled(item && item->data(Qt::UserRole).toULongLong() > 0);
    });
    connect(remove, &QPushButton::clicked, panel, [this] {
        auto* item = m_tweaksHidden ? m_tweaksHidden->currentItem() : nullptr;
        Tab* tab = m_model ? m_model->find(m_tweaksTab) : nullptr;
        if (item && tab && item->data(Qt::UserRole).toULongLong() > 0)
            browser().look().removeHiddenElement(*tab, item->data(Qt::UserRole).toULongLong());
    });
    auto* removeRow = new QHBoxLayout;
    removeRow->addStretch(1);
    removeRow->addWidget(remove);
    layout->addLayout(removeRow);
    layout->addWidget(new QLabel(QStringLiteral("Custom CSS:"), panel));
    auto* css = new QPlainTextEdit(qt(tweak.css), panel);
    css->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    css->setMaximumHeight(110);
    css->setReadOnly(!saved);
    layout->addWidget(css);
    layout->addWidget(new QLabel(QStringLiteral("JavaScript for this site (only use code you trust)"), panel));
    auto* script = new QPlainTextEdit(qt(tweak.script), panel);
    script->setFont(css->font());
    script->setMaximumHeight(110);
    script->setReadOnly(!saved);
    layout->addWidget(script);
    auto* enable = new QCheckBox(QStringLiteral("Run on this device"), panel);
    auto* inPrivate = new QCheckBox(QStringLiteral("Also in private windows"), panel);
    enable->setChecked(tweak.runScript);
    inPrivate->setChecked(tweak.runInPrivate);
    enable->setEnabled(saved);
    inPrivate->setEnabled(saved);
    layout->addWidget(enable);
    layout->addWidget(inPrivate);
    auto* run = new QPushButton(QStringLiteral("Apply script"), panel);
    run->setEnabled(saved);
    connect(run, &QPushButton::clicked, panel, [this, host, script, enable, inPrivate] {
        if (auto* tab = m_model ? m_model->find(m_tweaksTab) : nullptr)
            browser().look().saveSiteScript(*tab, host, script->toPlainText().toStdString(), enable->isChecked(), inPrivate->isChecked());
    });
    layout->addWidget(run);
    auto* error = new QLabel(panel);
    error->setTextFormat(Qt::PlainText);
    error->setObjectName(QStringLiteral("scriptError"));
    error->setWordWrap(true);
    layout->addWidget(error);
    auto* buttons = new QHBoxLayout;
    auto* reset = new QPushButton(QStringLiteral("Reset Site"), panel);
    reset->setEnabled(saved);
    connect(reset, &QPushButton::clicked, panel, [this, panel] {
        if (Tab* tab = m_model ? m_model->find(m_tweaksTab) : nullptr)
            browser().look().resetTweak(*tab);
        panel->close();
    });
    auto* apply = new QPushButton(QStringLiteral("Apply CSS"), panel);
    apply->setToolTip(QStringLiteral("url(), @import and backslashes are left out"));
    apply->setEnabled(saved);
    connect(apply, &QPushButton::clicked, panel, [change, css] {
        const std::string value = css->toPlainText().toStdString();
        change([&](summit::PageTweak& tweak) { tweak.css = value; });
    });
    buttons->addWidget(reset);
    buttons->addStretch(1);
    buttons->addWidget(apply);
    layout->addLayout(buttons);
    auto* files = new QHBoxLayout;
    for (const bool save : { true, false }) {
        auto* button = new QPushButton(save ? QStringLiteral("Export…") : QStringLiteral("Import…"), panel);
        button->setEnabled(saved);
        connect(button, &QPushButton::clicked, panel, [this, panel, save] {
            Tab* tab = m_model ? m_model->find(m_tweaksTab) : nullptr;
            panel->close();
            if (tab)
                save ? browser().look().exportTweak(*tab) : browser().look().importTweak(*tab);
        });
        files->addWidget(button);
    }
    files->addStretch(1);
    layout->addLayout(files);
    if (!saved) {
        auto* note = new QLabel(QStringLiteral("Tweaks are not changed from private windows."), panel);
        layout->addWidget(note);
    }
    refreshTweaksPanel();
    browser().look().countHiddenElements(*tab);
    show();
}

void BrowserWindow::refreshTweaksPanel()
{
    Tab* tab = m_model ? m_model->find(m_tweaksTab) : nullptr;
    if (!m_tweaksPanel || !tab)
        return;
    if (auto* error = m_tweaksPanel->findChild<QLabel*>(QStringLiteral("scriptError"))) {
        error->setText(qt(browser().look().scriptError(*tab)));
        error->setVisible(!error->text().isEmpty());
    }
    if (m_tweaksEdit)
        m_tweaksEdit->setText(browser().look().editingText(*tab) ? QStringLiteral("Stop Editing") : QStringLiteral("Edit Text"));
    if (!m_tweaksHidden)
        return;
    m_tweaksHidden->clear();
    const auto rows = browser().look().hiddenElements(*tab);
    for (const auto& row : rows) {
        const QString count = row.count == -2 ? QString() : row.count == -1 ? QStringLiteral("  (not valid here)")
            : QStringLiteral("  (%1 %2)").arg(row.count).arg(row.count == 1 ? QStringLiteral("element") : QStringLiteral("elements"));
        auto* item = new QListWidgetItem(qt(row.selector) + count, m_tweaksHidden);
        item->setData(Qt::UserRole, static_cast<qulonglong>(row.line));
    }
    if (rows.empty()) {
        auto* none = new QListWidgetItem(QStringLiteral("None: Block Element… in the page's menu hides one"), m_tweaksHidden);
        none->setFlags(Qt::NoItemFlags);
    }
}

void BrowserWindow::pageTweaksChanged()
{
    refreshTweaksPanel();
}

// ---------------------------------------------------------------- media and call cards

void BrowserWindow::buildMediaButton()
{
    m_mediaButton = new QToolButton(m_toolbar);
    m_mediaButton->setAutoRaise(true);
    m_mediaButton->setIcon(QIcon::fromTheme(QStringLiteral("audio-x-generic")));
    m_mediaButton->setText(QStringLiteral("Playing"));
    m_mediaButton->setToolButtonStyle(m_mediaButton->icon().isNull() ? Qt::ToolButtonTextOnly : Qt::ToolButtonIconOnly);
    m_mediaButton->setToolTip(QStringLiteral("Now playing in another tab"));
    m_mediaButton->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(m_mediaButton);
    m_mediaButton->setMenu(menu);
    connect(menu, &QMenu::aboutToShow, this, [this, menu] {
        menu->clear();
        if (!m_model)
            return;
        for (const auto& card : browser().look().mediaCards(*m_model)) {
            if (!menu->isEmpty())
                menu->addSeparator();
            const uint64_t id = card.tab;
            auto item = [&](const QString& label, const char* command) {
                const std::string what = command;
                menu->addAction(label, this, [this, id, what] {
                    if (Tab* tab = m_model ? m_model->find(id) : nullptr)
                        browser().look().mediaCommand(*tab, what);
                });
            };
            const std::string heading = card.artist.empty() ? card.title : card.title + " — " + card.artist;
            item(qt(heading).left(80), "show");
            if (card.call) {
                if (card.microphone)
                    item(card.microphoneMuted ? QStringLiteral("Turn On Microphone") : QStringLiteral("Mute Microphone"), "microphone");
                if (card.camera)
                    item(card.cameraMuted ? QStringLiteral("Turn On Camera") : QStringLiteral("Turn Off Camera"), "camera");
            } else {
                item(card.playing ? QStringLiteral("Pause") : QStringLiteral("Play"), "toggle");
                if (card.session) {
                    item(QStringLiteral("Previous"), "previous");
                    item(QStringLiteral("Next"), "next");
                }
                item(card.muted ? QStringLiteral("Unmute Tab") : QStringLiteral("Mute Tab"), "mute");
                if (card.video)
                    item(QStringLiteral("Picture in Picture"), "pip");
            }
        }
    });
    m_mediaAction = m_toolbar->addWidget(m_mediaButton);
    m_mediaAction->setVisible(false);
}

QWidget* BrowserWindow::newMediaCard(const MediaCard& card)
{
    auto* frame = new QFrame(m_mediaCards);
    frame->setFrameShape(QFrame::StyledPanel);
    frame->setProperty("summitShape", qt(CardShape(card)));
    auto* layout = new QVBoxLayout(frame);
    layout->setContentsMargins(6, 6, 6, 4);
    layout->setSpacing(4);
    auto* top = new QHBoxLayout;
    const uint64_t id = card.tab;
    auto run = [this, id](const std::string& command) {
        if (Tab* tab = m_model ? m_model->find(id) : nullptr)
            browser().look().mediaCommand(*tab, command);
    };
    // The picture shows the tab.
    auto* art = new QToolButton(frame);
    art->setObjectName(QStringLiteral("art"));
    art->setAutoRaise(true);
    art->setIconSize(QSize(40, 40));
    art->setToolTip(QStringLiteral("Show Tab"));
    connect(art, &QToolButton::clicked, frame, [run] { run("show"); });
    top->addWidget(art);
    auto* labels = new QVBoxLayout;
    auto* title = new QLabel(frame);
    title->setObjectName(QStringLiteral("title"));
    QFont bold = title->font();
    bold.setBold(true);
    title->setFont(bold);
    auto* artist = new QLabel(frame);
    artist->setObjectName(QStringLiteral("artist"));
    for (auto* label : { title, artist }) {
        label->setMinimumWidth(10);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }
    labels->addWidget(title);
    labels->addWidget(artist);
    top->addLayout(labels, 1);
    auto button = [&](const char* name, const char* icon, const QString& tip, const char* command) {
        auto* widget = new QToolButton(frame);
        if (name)
            widget->setObjectName(QString::fromLatin1(name));
        widget->setAutoRaise(true);
        widget->setIcon(QIcon::fromTheme(QString::fromLatin1(icon)));
        widget->setToolTip(tip);
        // Without an icon theme: its name.
        widget->setText(tip);
        widget->setToolButtonStyle(widget->icon().isNull() ? Qt::ToolButtonTextOnly : Qt::ToolButtonIconOnly);
        const std::string what = command;
        connect(widget, &QToolButton::clicked, frame, [run, what] { run(what); });
        return widget;
    };
    if (!card.call)
        top->addWidget(button(nullptr, "window-close", QStringLiteral("Hide"), "close"));
    layout->addLayout(top);
    if (!card.call) {
        auto* progress = new QProgressBar(frame);
        progress->setObjectName(QStringLiteral("progress"));
        progress->setRange(0, 1000);
        progress->setTextVisible(false);
        progress->setFixedHeight(4);
        layout->addWidget(progress);
    }
    auto* controls = new QHBoxLayout;
    controls->addStretch(1);
    if (card.call) {
        if (card.microphone)
            controls->addWidget(button("microphone", "audio-input-microphone", QStringLiteral("Mute Microphone"), "microphone"));
        if (card.camera)
            controls->addWidget(button("camera", "camera-web", QStringLiteral("Turn Off Camera"), "camera"));
        controls->addWidget(button(nullptr, "go-jump", QStringLiteral("Show Tab"), "show"));
    } else {
        if (card.session)
            controls->addWidget(button(nullptr, "media-skip-backward", QStringLiteral("Previous"), "previous"));
        controls->addWidget(button("toggle", "media-playback-pause", QStringLiteral("Pause"), "toggle"));
        if (card.session)
            controls->addWidget(button(nullptr, "media-skip-forward", QStringLiteral("Next"), "next"));
        controls->addWidget(button("mute", "audio-volume-high", QStringLiteral("Mute Tab"), "mute"));
        if (card.video)
            controls->addWidget(button(nullptr, "view-restore", QStringLiteral("Picture in Picture"), "pip"));
    }
    controls->addStretch(1);
    layout->addLayout(controls);
    return frame;
}

void BrowserWindow::updateMediaCard(QWidget* frame, const MediaCard& card)
{
    const Tab* tab = m_model ? m_model->find(card.tab) : nullptr;
    if (auto* title = frame->findChild<QLabel*>(QStringLiteral("title"))) {
        title->setText(title->fontMetrics().elidedText(qt(card.title), Qt::ElideRight, std::max(40, m_tabSidebar->width() - 110)));
        title->setToolTip(qt(card.title));
    }
    if (auto* artist = frame->findChild<QLabel*>(QStringLiteral("artist"))) {
        artist->setText(artist->fontMetrics().elidedText(qt(card.artist), Qt::ElideRight, std::max(40, m_tabSidebar->width() - 110)));
        artist->setVisible(!card.artist.empty());
    }
    const QString artKey = card.artwork.empty() ? QStringLiteral("icon:%1").arg(static_cast<qulonglong>(tab ? tab->icon().pixels.size() : 0))
                                                 : QStringLiteral("art:%1").arg(static_cast<qulonglong>(qHash(QByteArray::fromStdString(card.artwork))));
    if (auto* art = frame->findChild<QToolButton*>(QStringLiteral("art")); art && art->property("summitArt").toString() != artKey) {
        art->setProperty("summitArt", artKey);
        art->setIcon(QIcon(CardPicture(card, tab)));
    }
    if (auto* progress = frame->findChild<QProgressBar*>(QStringLiteral("progress"))) {
        progress->setVisible(card.position >= 0);
        progress->setValue(static_cast<int>(std::max(0.0, card.position) * 1000));
    }
    auto set = [&](const char* name, const char* icon, const QString& tip) {
        if (auto* widget = frame->findChild<QToolButton*>(QString::fromLatin1(name))) {
            widget->setIcon(QIcon::fromTheme(QString::fromLatin1(icon)));
            widget->setToolTip(tip);
            widget->setText(tip);
            widget->setToolButtonStyle(widget->icon().isNull() ? Qt::ToolButtonTextOnly : Qt::ToolButtonIconOnly);
        }
    };
    set("toggle", card.playing ? "media-playback-pause" : "media-playback-start", card.playing ? QStringLiteral("Pause") : QStringLiteral("Play"));
    set("mute", card.muted ? "audio-volume-muted" : "audio-volume-high", card.muted ? QStringLiteral("Unmute Tab") : QStringLiteral("Mute Tab"));
    set("microphone", card.microphoneMuted ? "microphone-sensitivity-muted" : "audio-input-microphone",
        card.microphoneMuted ? QStringLiteral("Turn On Microphone") : QStringLiteral("Mute Microphone"));
    set("camera", card.cameraMuted ? "camera-off" : "camera-web", card.cameraMuted ? QStringLiteral("Turn On Camera") : QStringLiteral("Turn Off Camera"));
}

// The command: the button's menu, or the first control of the cards at the
// sidebar's foot.
void BrowserWindow::showMediaControls()
{
    mediaCardsChanged();
    if (m_mediaAction && m_mediaAction->isVisible()) {
        m_mediaButton->showMenu();
        return;
    }
    if (m_mediaCards && m_mediaCards->isVisible())
        for (auto* control : m_mediaCards->findChildren<QAbstractButton*>())
            if (control->isVisible() && control->isEnabled())
                return control->setFocus(Qt::ShortcutFocusReason);
    showStatus(QStringLiteral("Nothing is playing in this window's tabs."), 5000);
}

void BrowserWindow::mediaCardsChanged()
{
    if (!m_model || !m_mediaCards)
        return;
    auto cards = browser().look().mediaCards(*m_model);
    const auto& profile = browser().profile();
    const bool sidebar = profile.verticalTabs && !profile.verticalTabsCollapsed && !m_tabSidebar->isHidden();
    m_mediaCards->setVisible(sidebar && !cards.empty());
    if (m_mediaAction)
        m_mediaAction->setVisible(!sidebar && !cards.empty() && !m_fullscreenPage);
    if (!sidebar)
        cards.clear();
    // The cards there are keep their widgets while their shape is the same
    // (a click is not lost to a widget made again every second).
    auto* layout = static_cast<QVBoxLayout*>(m_mediaCards->layout());
    std::vector<QWidget*> shown;
    for (int i = 0; i < layout->count(); ++i)
        if (QWidget* widget = layout->itemAt(i)->widget())
            shown.push_back(widget);
    bool same = shown.size() == cards.size();
    for (size_t i = 0; same && i < cards.size(); ++i)
        same = shown[i]->property("summitShape").toString() == qt(CardShape(cards[i]));
    if (!same) {
        for (QWidget* widget : shown) {
            layout->removeWidget(widget);
            widget->deleteLater();
        }
        shown.clear();
        for (const auto& card : cards) {
            QWidget* widget = newMediaCard(card);
            layout->addWidget(widget);
            shown.push_back(widget);
        }
    }
    for (size_t i = 0; i < cards.size(); ++i)
        updateMediaCard(shown[i], cards[i]);
}

} // namespace summit::kde
