// Summit for KDE: Import from Another Browser (#726). What it finds and reads
// is core/BrowserImport's, where it goes common/ImportJob's; nothing is read
// before Import is pressed.
#include "Announce.h"
#include "BrowserWindow.h"

#include "common/ImportJob.h"

#include <QKeyEvent>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>

using summit::desktop::Browser;
using summit::desktop::ImportJob;
namespace importing = summit::importing;

namespace summit::kde {
namespace {

QString qt(const std::string& text) { return QString::fromStdString(text); }

constexpr importing::Kind kKinds[] = { importing::BookmarksAndHistory, importing::OpenTabs, importing::Passwords, importing::Cookies };

class ImportDialog final : public QDialog {
public:
    ImportDialog(QWidget* parent, std::function<void()> fromFile)
        : QDialog(parent), m_sources(importing::FindSources())
    {
        setAttribute(Qt::WA_DeleteOnClose);
        // Modal as the setup is, which has a button for it: a window under a
        // modal one gets no input.
        setWindowModality(Qt::WindowModal);
        setWindowTitle(QStringLiteral("Import from Another Browser — Summit"));
        auto* layout = new QVBoxLayout(this);
        m_stack = new QStackedWidget(this);
        layout->addWidget(m_stack, 1);

        auto* choose = new QWidget(m_stack);
        auto* form = new QFormLayout(choose);
        if (m_sources.empty()) {
            auto* none = new QLabel(QStringLiteral("No other browser of yours was found on this computer."), choose);
            none->setWordWrap(true);
            form->addRow(none);
        } else {
            m_source = new QComboBox(choose);
            int preferred = 0;
            for (int i = int(m_sources.size()); i-- > 0;)
                if (m_sources[i].lastUsed)
                    preferred = i;
            for (const auto& source : m_sources)
                m_source->addItem(qt(source.Label()));
            m_source->setCurrentIndex(preferred);
            form->addRow(QStringLiteral("&Browser:"), m_source);
            // One column: what a profile has nothing of is not there.
            auto* boxes = new QWidget(choose);
            auto* column = new QVBoxLayout(boxes);
            column->setContentsMargins(0, 0, 0, 0);
            form->addRow(QStringLiteral("Import:"), boxes);
            for (const auto kind : kKinds) {
                auto* box = new QCheckBox(QString::fromUtf8(importing::KindName(kind)), boxes);
                box->setChecked(kind == importing::BookmarksAndHistory);
                const QString detail = kind == importing::Passwords ? QStringLiteral("Into the desktop’s keyring. Accounts Summit has already stay as they are.")
                    : kind == importing::Cookies ? QStringLiteral("Sites see you as signed in, as in that browser.")
                    : kind == importing::OpenTabs ? QStringLiteral("In new windows. Each loads when you go to it.") : QStringLiteral("Into a folder in Other Bookmarks.");
                box->setToolTip(detail);
                box->setAccessibleDescription(detail);
                column->addWidget(box);
                connect(box, &QCheckBox::toggled, this, [this] { update(); });
                m_kinds.emplace_back(kind, box);
            }
            connect(m_source, &QComboBox::currentIndexChanged, this, [this] { update(); });
        }
        auto* file = new QPushButton(QIcon::fromTheme(QStringLiteral("document-open")), QStringLiteral("Import from a &File…"), choose);
        file->setToolTip(QStringLiteral("Bookmarks and history, such as a bookmarks file another browser exported"));
        file->setAutoDefault(false);
        form->addRow(QString(), file);
        connect(file, &QPushButton::clicked, this, [this, fromFile] {
            reject();
            fromFile();
        });
        m_stack->addWidget(choose);

        auto* working = new QWidget(m_stack);
        auto* workingLayout = new QVBoxLayout(working);
        auto* label = new QLabel(QStringLiteral("Importing… The desktop may ask to unlock the other browser’s keyring."), working);
        label->setWordWrap(true);
        auto* bar = new QProgressBar(working);
        bar->setRange(0, 0);
        bar->setAccessibleName(QStringLiteral("Importing"));
        workingLayout->addStretch();
        workingLayout->addWidget(label);
        workingLayout->addWidget(bar);
        workingLayout->addStretch();
        m_stack->addWidget(working);

        auto* scroll = new QScrollArea(m_stack);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        auto* page = new QWidget(scroll);
        auto* pageLayout = new QVBoxLayout(page);
        m_results = new QLabel(page);
        m_results->setWordWrap(true);
        m_results->setTextFormat(Qt::RichText);
        m_results->setAlignment(Qt::AlignTop | Qt::AlignLeft);
        m_results->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        pageLayout->addWidget(m_results);
        m_engineText = new QLabel(page);
        m_engineText->setWordWrap(true);
        m_engineText->setTextFormat(Qt::PlainText);
        m_engineText->hide();
        pageLayout->addWidget(m_engineText);
        m_useEngine = new QPushButton(page);
        m_useEngine->setAutoDefault(false);
        m_useEngine->hide();
        pageLayout->addWidget(m_useEngine, 0, Qt::AlignLeft);
        pageLayout->addStretch();
        scroll->setWidget(page);
        m_stack->addWidget(scroll);

        m_buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
        m_start = m_buttons->addButton(QStringLiteral("&Import"), QDialogButtonBox::AcceptRole);
        m_start->setVisible(!m_sources.empty());
        layout->addWidget(m_buttons);
        connect(m_buttons, &QDialogButtonBox::accepted, this, [this] { run(); });
        connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        update();
        resize(460, 320);
    }
    ~ImportDialog() override
    {
        if (m_job)
            m_job->cancel();
    }

protected:
    // Return in the browser list chooses there, and would press Import too:
    // nothing is read before the person means it, so Return is for the button
    // that has the focus.
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() != Qt::Key_Return && event->key() != Qt::Key_Enter)
            QDialog::keyPressEvent(event);
    }

private:
    uint32_t wanted() const
    {
        uint32_t all = 0;
        for (const auto& [kind, box] : m_kinds)
            if (!box->isHidden() && box->isChecked())
                all |= kind;
        return all;
    }
    void update()
    {
        if (!m_source)
            return;
        const auto& source = m_sources[m_source->currentIndex()];
        for (const auto& [kind, box] : m_kinds)
            box->setVisible(source.kinds & kind);
        m_start->setEnabled(wanted());
    }
    void run()
    {
        if (m_job || !wanted())
            return;
        m_stack->setCurrentIndex(1);
        m_start->hide();
        QPointer<ImportDialog> self(this);
        m_job = ImportJob::start(m_sources[m_source->currentIndex()], wanted(), [self](bool again) {
            if (self)
                self->askPassword(again);
        }, [self](const ImportJob::Report& report) {
            if (self)
                self->finished(report);
        });
    }
    void askPassword(bool again)
    {
        auto* ask = new QInputDialog(this);
        ask->setAttribute(Qt::WA_DeleteOnClose);
        ask->setWindowModality(Qt::WindowModal);
        ask->setWindowTitle(QStringLiteral("Primary Password"));
        ask->setLabelText(again ? QStringLiteral("That password was not right. Try again, or skip the passwords.")
                                : QStringLiteral("This profile’s passwords are protected with a primary password."));
        ask->setTextEchoMode(QLineEdit::Password);
        ask->setOkButtonText(QStringLiteral("Continue"));
        ask->setCancelButtonText(QStringLiteral("Skip Passwords"));
        connect(ask, &QDialog::finished, this, [this, ask](int result) {
            if (m_job)
                m_job->answerPassword(result == QDialog::Accepted ? std::optional<std::string>(ask->textValue().toStdString()) : std::nullopt);
            ask->setTextValue(QString());
        });
        ask->show();
    }
    void finished(const ImportJob::Report& report)
    {
        m_job.reset();
        if (report.cancelled)
            return;
        QString text;
        auto list = [&](const char* title, const std::vector<std::string>& lines) {
            if (lines.empty())
                return;
            text += QStringLiteral("<p><b>%1</b></p>").arg(QLatin1String(title));
            for (const auto& line : lines)
                text += QStringLiteral("<p>%1</p>").arg(qt(line).toHtmlEscaped());
        };
        list("Imported", report.done);
        list("Left out", report.notes);
        m_results->setText(text);
        if (report.engine) {
            m_engineText->setText(qt(report.engineText));
            m_engineText->show();
            m_useEngine->setText(QStringLiteral("&Use %1").arg(m_useEngine->fontMetrics().elidedText(qt(report.engine->name), Qt::ElideRight, 240)
                .replace(QLatin1Char('&'), QStringLiteral("&&"))));
            m_useEngine->show();
            connect(m_useEngine, &QPushButton::clicked, this, [this, engine = *report.engine] {
                const auto said = qt(ImportJob::useEngine(engine));
                m_engineText->setText(said);
                announce(m_engineText, said, true);
                if (auto* close = m_buttons->button(QDialogButtonBox::Close))
                    close->setFocus();
                m_useEngine->hide();
            });
        }
        m_stack->setCurrentIndex(2);
        m_buttons->setStandardButtons(QDialogButtonBox::Close);
        if (auto* close = m_buttons->button(QDialogButtonBox::Close))
            close->setFocus();
        // A new window for the tabs is in front of this one now: the report
        // becomes that one's dialog, which Wayland keeps in front of it.
        for (const auto& window : Browser::shared().windows()) {
            auto* front = window->id() == report.window ? dynamic_cast<QWidget*>(window->delegate()) : nullptr;
            if (!front)
                continue;
            setParent(front, windowFlags());
            show();
            raise();
            activateWindow();
        }
    }

    const std::vector<importing::Source> m_sources;
    std::shared_ptr<ImportJob> m_job;
    QStackedWidget* m_stack = nullptr;
    QComboBox* m_source = nullptr;
    QLabel *m_results = nullptr, *m_engineText = nullptr;
    QPushButton* m_useEngine = nullptr;
    QDialogButtonBox* m_buttons = nullptr;
    QPushButton* m_start = nullptr;
    std::vector<std::pair<importing::Kind, QCheckBox*>> m_kinds;
};

} // namespace

void BrowserWindow::showImport()
{
    auto* dialog = new ImportDialog(this, [this] { Browser::shared().importBookmarksIn(*m_model); });
    dialog->show();
}

} // namespace summit::kde
