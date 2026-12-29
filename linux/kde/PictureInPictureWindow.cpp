// Summit for Linux (KDE): the Picture in Picture window, as air/OS's: the
// video's frames above other windows, and while the pointer is over it,
// controls to play and pause, go back and forward 10 seconds, seek, mute,
// return to the tab and close.
#include "kde/PictureInPictureWindow.h"

#include "common/Browser.h"

#include <QCloseEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPointer>
#include <QSlider>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>

#include <cmath>
#include <cstdio>

namespace summit::kde {

namespace {

using summit::desktop::Browser;
using summit::desktop::PictureInPictureState;

QString Clock(double seconds)
{
    if (!std::isfinite(seconds) || seconds < 0)
        return QStringLiteral("--:--");
    const long total = std::lround(seconds);
    if (total >= 3600)
        return QString::asprintf("%ld:%02ld:%02ld", total / 3600, total / 60 % 60, total % 60);
    return QString::asprintf("%ld:%02ld", total / 60, total % 60);
}

void Run(const QString& command)
{
    auto& pip = Browser::shared().pictureInPicture();
    // Both destroy the window.
    if (command == QLatin1String("back"))
        pip.back();
    else if (command == QLatin1String("close"))
        pip.closed();
    else
        pip.command(command.toStdString());
}

class PictureWidget final : public QWidget {
public:
    PictureWidget()
        : QWidget(nullptr, Qt::Window | Qt::WindowStaysOnTopHint)
    {
        setAttribute(Qt::WA_OpaquePaintEvent);
        setMouseTracking(true);
        setMinimumSize(160, 90);
        resize(480, 270);

        m_controls = new QWidget(this);
        // The desktop's colours, a little see-through: icons of any style show.
        m_controls->setAutoFillBackground(true);
        QPalette palette = m_controls->palette();
        QColor background = palette.color(QPalette::Window);
        background.setAlpha(225);
        palette.setColor(QPalette::Window, background);
        m_controls->setPalette(palette);
        auto* bar = new QHBoxLayout(m_controls);
        bar->setContentsMargins(6, 4, 6, 4);
        bar->setSpacing(4);
        auto button = [&](const char* icon, QStyle::StandardPixmap fallback, const QString& tip, const char* command) {
            auto* widget = new QToolButton(m_controls);
            widget->setIcon(themed(icon, fallback));
            widget->setToolTip(tip);
            widget->setAutoRaise(true);
            widget->setProperty("summitCommand", QString::fromLatin1(command));
            connect(widget, &QToolButton::clicked, widget, [widget] { Run(widget->property("summitCommand").toString()); });
            bar->addWidget(widget);
            return widget;
        };
        button("media-seek-backward", QStyle::SP_MediaSeekBackward, QStringLiteral("Back 10 Seconds"), "skip:-10");
        m_play = button("media-playback-start", QStyle::SP_MediaPlay, QStringLiteral("Play"), "toggle");
        button("media-seek-forward", QStyle::SP_MediaSeekForward, QStringLiteral("Forward 10 Seconds"), "skip:10");
        m_timeline = new QSlider(Qt::Horizontal, m_controls);
        m_timeline->setRange(0, 1000);
        connect(m_timeline, &QSlider::sliderReleased, this, [this] {
            Run(QStringLiteral("seek:%1").arg(m_timeline->value() / 1000.0, 0, 'f', 3));
        });
        connect(m_timeline, &QSlider::actionTriggered, this, [this](int action) {
            // A click or a key on the bar (not a drag, which ends with the release).
            if (action != QAbstractSlider::SliderMove)
                QTimer::singleShot(0, this, [this] { Run(QStringLiteral("seek:%1").arg(m_timeline->sliderPosition() / 1000.0, 0, 'f', 3)); });
        });
        bar->addWidget(m_timeline, 1);
        m_time = new QLabel(m_controls);
        bar->addWidget(m_time);
        m_mute = button("audio-volume-high", QStyle::SP_MediaVolume, QStringLiteral("Mute"), "mute");
        button("view-restore", QStyle::SP_TitleBarNormalButton, QStringLiteral("Back to Tab"), "back");
        button("window-close", QStyle::SP_TitleBarCloseButton, QStringLiteral("Close"), "close");

        m_hide.setSingleShot(true);
        connect(&m_hide, &QTimer::timeout, this, [this] {
            if (!m_paused)
                m_controls->hide();
        });
        m_resized.setSingleShot(true);
        connect(&m_resized, &QTimer::timeout, this, [this] {
            int width = 0, height = 0;
            pictureSize(width, height);
            Browser::shared().pictureInPicture().resized(width, height);
        });
        layoutControls();
    }

    void showFrame(QImage&& image, const PictureInPictureState& state)
    {
        m_image = std::move(image);
        if (state.paused != m_paused || !m_stateShown) {
            m_play->setIcon(state.paused ? themed("media-playback-start", QStyle::SP_MediaPlay) : themed("media-playback-pause", QStyle::SP_MediaPause));
            m_play->setToolTip(state.paused ? QStringLiteral("Play") : QStringLiteral("Pause"));
        }
        if (state.muted != m_muted || !m_stateShown) {
            m_mute->setIcon(state.muted ? themed("audio-volume-muted", QStyle::SP_MediaVolumeMuted) : themed("audio-volume-high", QStyle::SP_MediaVolume));
            m_mute->setToolTip(state.muted ? QStringLiteral("Unmute") : QStringLiteral("Mute"));
            m_mute->setProperty("summitCommand", state.muted ? QStringLiteral("unmute") : QStringLiteral("mute"));
        }
        m_paused = state.paused;
        m_muted = state.muted;
        m_stateShown = true;
        // Live streams have no end: no timeline.
        const bool timeline = std::isfinite(state.duration) && state.duration > 0;
        m_timeline->setVisible(timeline);
        if (timeline && !m_timeline->isSliderDown()) {
            m_timeline->setRange(0, int(std::lround(state.duration * 1000)));
            m_timeline->setValue(int(std::lround(state.time * 1000)));
        }
        m_time->setText(timeline ? Clock(state.time) + QStringLiteral(" / ") + Clock(state.duration) : Clock(state.time));
        if (state.paused)
            m_controls->show();
        update();
    }

    void pictureSize(int& width, int& height) const
    {
        const qreal ratio = devicePixelRatioF();
        width = std::max(64, int(std::lround(this->width() * ratio)));
        height = std::max(36, int(std::lround(this->height() * ratio)));
    }

    bool m_closing = false;
    std::function<void()> painted;
    std::function<void(bool)> minimized;

protected:
    void paintEvent(QPaintEvent*) override
    {
        if (painted)
            painted();
        QPainter painter(this);
        painter.fillRect(rect(), Qt::black);
        if (m_image.isNull())
            return;
        QSizeF size = QSizeF(m_image.size()) / devicePixelRatioF();
        size.scale(QSizeF(this->size()), Qt::KeepAspectRatio);
        const QRectF target(QPointF((width() - size.width()) / 2, (height() - size.height()) / 2), size);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(target, m_image);
    }

    void resizeEvent(QResizeEvent*) override
    {
        layoutControls();
        m_resized.start(150);
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        showControls();
        QWidget::mouseMoveEvent(event);
    }

    void enterEvent(QEnterEvent*) override { showControls(); }
    void leaveEvent(QEvent*) override { m_hide.start(300); }

    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Space)
            Run(QStringLiteral("toggle"));
        else if (event->key() == Qt::Key_Escape)
            Run(QStringLiteral("close"));
        else
            QWidget::keyPressEvent(event);
    }

    void changeEvent(QEvent* event) override
    {
        if (event->type() == QEvent::WindowStateChange && minimized)
            minimized(isMinimized());
        QWidget::changeEvent(event);
    }

    void closeEvent(QCloseEvent* event) override
    {
        // The browser destroys this as it ends.
        if (!m_closing) {
            event->ignore();
            Browser::shared().pictureInPicture().closed();
            return;
        }
        QWidget::closeEvent(event);
    }

private:
    // The icon theme's, else the style's (no theme installed).
    QIcon themed(const char* name, QStyle::StandardPixmap fallback) const
    {
        QIcon icon = QIcon::fromTheme(QString::fromLatin1(name));
        return icon.isNull() ? style()->standardIcon(fallback) : icon;
    }

    void layoutControls()
    {
        const int height = m_controls->sizeHint().height();
        m_controls->setGeometry(6, this->height() - height - 6, width() - 12, height);
    }

    void showControls()
    {
        m_controls->show();
        m_controls->raise();
        m_hide.start(2500);
    }

    QImage m_image;
    QWidget* m_controls = nullptr;
    QToolButton* m_play = nullptr;
    QToolButton* m_mute = nullptr;
    QSlider* m_timeline = nullptr;
    QLabel* m_time = nullptr;
    QTimer m_hide;
    QTimer m_resized;
    bool m_paused = true;
    bool m_muted = false;
    bool m_stateShown = false;
};

class PictureInPictureWindow final : public summit::desktop::PictureInPictureView {
public:
    explicit PictureInPictureWindow(const std::string& title)
        : m_widget(new PictureWidget)
    {
        m_widget->setWindowTitle(title.empty() ? QStringLiteral("Picture in Picture") : QString::fromStdString(title));
        m_widget->setAttribute(Qt::WA_DeleteOnClose, false);
        m_widget->painted = [this] { painted(); };
        m_widget->minimized = [this](bool now) { minimized(now); };
        m_widget->show();
    }

    ~PictureInPictureWindow() override
    {
        if (m_widget) {
            m_widget->m_closing = true;
            m_widget->painted = nullptr;
            m_widget->minimized = nullptr;
            m_widget->hide();
            m_widget->deleteLater();
        }
    }

    void frame(int width, int height, const uint8_t* pixels, const PictureInPictureState& state) override
    {
        if (!m_widget)
            return;
        // Skia's N32 (BGRA in memory on little-endian machines) is ARGB32.
        QImage image(pixels, width, height, width * 4, QImage::Format_ARGB32_Premultiplied);
        QImage copy = image.copy();
        copy.setDevicePixelRatio(m_widget->devicePixelRatioF());
        m_widget->showFrame(std::move(copy), state);
        given();
    }

    void pictureSize(int& width, int& height) const override
    {
        if (m_widget)
            m_widget->pictureSize(width, height);
    }

private:
    QPointer<PictureWidget> m_widget;
};

} // namespace

std::unique_ptr<summit::desktop::PictureInPictureView> CreatePictureInPictureWindow(const std::string& title)
{
    return std::make_unique<PictureInPictureWindow>(title);
}

} // namespace summit::kde
