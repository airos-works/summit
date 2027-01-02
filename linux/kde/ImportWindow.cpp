// Summit for KDE: Import from Another Browser (#726). What it finds and reads
// is core/BrowserImport's, where it goes common/ImportJob's; nothing is read
// before Import is pressed.
#include "Announce.h"
#include "BrowserWindow.h"

#include "common/ImportJob.h"
#include "common/SidebarFile.h"

#include <QKeyEvent>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

using summit::desktop::Browser;
using summit::desktop::ImportJob;
using summit::desktop::SidebarFile;
namespace importing = summit::importing;

namespace summit::kde {
namespace {

QString qt(const std::string& text) { return QString::fromStdString(text); }

constexpr importing::Kind kKinds[] = { importing::BookmarksAndHistory, importing::OpenTabs, importing::Passwords, importing::Cookies };

class ImportDialog final : public QDialog {
public:
    ImportDialog(QWidget* parent, uint64_t window, std::function<void()> fromFile)
        : QDialog(parent), m_window(window), m_sources(importing::FindSources())
    {
        setAttribute(Qt::WA_DeleteOnClose);
        // Modal as the setup is, which has a button for it: a window under a
        // modal one gets no input.
        setWindowModality(Qt::WindowModal);
        setWindowTitle(QStringLiteral("Import from Another Browser"));
        auto* layout = new QVBoxLayout(this);
        m_stack = new QStackedWidget(this);
        layout->addWidget(m_stack, 1);

        auto* choose = new QWidget(m_stack);
        auto* form = new QFormLayout(choose);
        const bool sidebar = SidebarFile::wanted();
        if (m_sources.empty() && !sidebar) {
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
            if (sidebar)
                m_source->addItem(qt(SidebarFile::label()));
            m_source->setCurrentIndex(preferred);
            form->addRow(QStringLiteral("&Browser:"), m_source);
            if (sidebar)
                addSidebarRows(choose, form);
            // One column: what a profile has nothing of is not there.
            auto* boxes = new QWidget(choose);
            auto* column = new QVBoxLayout(boxes);
            column->setContentsMargins(0, 0, 0, 0);
            // On one line with the first box: beside a tall field the layout
            // puts a label a little below its top.
            auto* label = new QLabel(QStringLiteral("Import:"), choose);
            label->setFixedHeight(QCheckBox(QStringLiteral("Import")).sizeHint().height());
            form->addRow(label, boxes);
            form->setAlignment(label, Qt::AlignTop | Qt::AlignRight);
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
            if (sidebar)
                addSidebarBoxes(boxes, column);
            connect(m_source, &QComboBox::currentIndexChanged, this, [this] { update(); });
        }
        auto* file = new QPushButton(QIcon::fromTheme(QStringLiteral("document-open")), QStringLiteral("Import from a &File…"), choose);
        file->setToolTip(QStringLiteral("Bookmarks and history, such as a bookmarks file another browser exported"));
        file->setAutoDefault(false);
        form->addRow(QString(), file);
        m_bookmarksFile = file;
        if (m_text)
            form->addRow(m_text);
        connect(file, &QPushButton::clicked, this, [this, fromFile] {
            reject();
            fromFile();
        });
        m_stack->addWidget(choose);

        auto* working = new QWidget(m_stack);
        auto* workingLayout = new QVBoxLayout(working);
        auto* label = m_working = new QLabel(QStringLiteral("Importing… The desktop may ask to unlock the other browser’s keyring."), working);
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
        m_start->setVisible(m_source);
        m_undo = m_buttons->addButton(QStringLiteral("&Undo Import"), QDialogButtonBox::ResetRole);
        m_undo->setAutoDefault(false);
        m_undo->hide();
        connect(m_undo, &QPushButton::clicked, this, [this] { undoSidebar(); });
        layout->addWidget(m_buttons);
        connect(m_buttons, &QDialogButtonBox::accepted, this, [this] { run(); });
        connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        update();
        // Room for what is in a sidebar's file.
        resize(m_text ? QSize(fontMetrics().averageCharWidth() * 80, fontMetrics().lineSpacing() * 34).expandedTo(QSize(460, 320)) : QSize(460, 320));
        setAcceptDrops(sidebar);
        if (fromSidebar())
            m_choose->setFocus();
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
    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (m_stack->currentIndex() != 1 && !dropped(event->mimeData()).isEmpty())
            event->acceptProposedAction();
    }
    void dropEvent(QDropEvent* event) override
    {
        const QString path = dropped(event->mimeData());
        if (m_stack->currentIndex() == 1 || path.isEmpty())
            return;
        event->acceptProposedAction();
        readSidebar(path);
    }

private:
    static QString dropped(const QMimeData* data)
    {
        const auto urls = data->urls();
        return urls.size() == 1 ? urls.front().toLocalFile() : QString();
    }
    // ------------------------------------------------ a sidebar's file (#1039)

    bool fromSidebar() const { return m_text && m_source->currentIndex() == int(m_sources.size()); }
    void addSidebarRows(QWidget* page, QFormLayout* form)
    {
        m_about = new QLabel(qt(SidebarFile::about()), page);
        m_about->setWordWrap(true);
        form->addRow(m_about);
        m_choose = new QPushButton(QIcon::fromTheme(QStringLiteral("document-open")), QStringLiteral("&Choose File…"), page);
        connect(m_choose, &QPushButton::clicked, this, [this] {
            const auto path = QFileDialog::getOpenFileName(this, QStringLiteral("Choose Arc’s File"), QString(),
                QStringLiteral("Arc’s sidebar (*.json *.md);;All files (*)"));
            if (!path.isEmpty())
                readSidebar(path);
        });
        form->addRow(QString(), m_choose);
        m_text = new QPlainTextEdit(page);
        m_text->setReadOnly(true);
        m_text->setTabChangesFocus(true);
        m_text->setAcceptDrops(false);
        m_text->setAccessibleName(QStringLiteral("What the file brings"));
        m_text->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        m_text->setMinimumHeight(m_text->fontMetrics().lineSpacing() * 6);
        m_text->setPlainText(qt(SidebarFile::places()));
    }
    // A box for each of Arc's profiles, then what to take.
    void addSidebarBoxes(QWidget* boxes, QVBoxLayout* column)
    {
        // (Checked before the connection: update() needs the buttons.)
        const auto add = [&](std::vector<QCheckBox*>& all, bool checked = true) {
            auto* box = new QCheckBox(boxes);
            box->setChecked(checked);
            column->addWidget(box);
            connect(box, &QCheckBox::toggled, this, [this] { update(); });
            all.push_back(box);
        };
        for (size_t i = 0; i < SidebarFile::kMostProfiles; ++i)
            add(m_profiles);
        for (size_t i = 0; i < std::size(SidebarFile::kParts); ++i)
            add(m_parts);
        for (size_t i = 0; i < std::size(SidebarFile::kOptions); ++i) {
            add(m_options, false);
            m_options[i]->setText(QString::fromUtf8(SidebarFile::kOptions[i]));
            m_options[i]->hide();
        }
        m_options[1]->setToolTip(QString::fromUtf8(SidebarFile::kContainersNote));
        m_options[1]->setAccessibleDescription(QString::fromUtf8(SidebarFile::kContainersNote));
    }
    SidebarFile::Choice choice() const
    {
        SidebarFile::Choice choice;
        for (size_t i = 0; m_sidebar && i < m_sidebar->profiles().size(); ++i)
            choice.profiles.push_back(m_profiles[i]->isChecked());
        for (size_t i = 0; i < m_parts.size(); ++i)
            choice.parts[i] = m_parts[i]->isChecked();
        for (size_t i = 0; i < m_options.size(); ++i)
            choice.options[i] = !m_options[i]->isHidden() && m_options[i]->isChecked();
        return choice;
    }
    // Once, to read; neither its path nor what is in it is logged.
    void readSidebar(const QString& path)
    {
        m_undo->hide();
        m_stack->setCurrentIndex(0);
        m_start->show();
        m_buttons->setStandardButtons(QDialogButtonBox::Cancel);
        m_sidebar.reset();
        m_reading = true;
        m_source->setCurrentIndex(int(m_sources.size()));
        update();
        m_text->setPlainText(QStringLiteral("Reading the file…"));
        QPointer<ImportDialog> self(this);
        auto file = std::make_shared<std::shared_ptr<SidebarFile>>();
        *file = SidebarFile::open(path.toStdString(), [self, file] {
            if (self)
                self->sidebarRead(std::move(*file));
        });
    }
    void sidebarRead(std::shared_ptr<SidebarFile> file)
    {
        m_reading = false;
        if (!file->good()) {
            update();
            const QString said = qt(file->problem());
            m_text->setPlainText(said + QStringLiteral("\n\n") + qt(SidebarFile::places()));
            announce(m_text, said, true);
            m_choose->setFocus();
            return;
        }
        m_sidebar = std::move(file);
        const auto profiles = m_sidebar->profiles();
        for (size_t i = 0; i < m_profiles.size(); ++i) {
            m_profiles[i]->setText(i < profiles.size() ? qt(profiles[i]) : QString());
            m_profiles[i]->setChecked(true);
        }
        for (auto* box : m_parts)
            box->setChecked(true);
        for (auto* box : m_options)
            box->setChecked(false);
        update();
        announce(m_text, QStringLiteral("The file was read. ") + qt(m_sidebar->summary()) + QLatin1Char('.'), true);
        m_start->setFocus();
    }
    void updateSidebar()
    {
        const bool on = fromSidebar();
        for (QWidget* part : { static_cast<QWidget*>(m_about), static_cast<QWidget*>(m_choose), static_cast<QWidget*>(m_text) })
            part->setVisible(on);
        for (size_t i = 0; i < m_options.size(); ++i)
            m_options[i]->setVisible(on && m_sidebar && m_sidebar->hasOption(i, choice()));
        const auto what = choice();
        bool any = false;
        for (size_t i = 0; i < m_profiles.size(); ++i)
            m_profiles[i]->setVisible(on && i < what.profiles.size());
        for (size_t i = 0; i < m_parts.size(); ++i) {
            const size_t count = m_sidebar ? m_sidebar->count(i, what) : 0;
            m_parts[i]->setVisible(on);
            m_parts[i]->setText(m_sidebar ? qt(m_sidebar->partLabel(i, what)) : QString::fromUtf8(SidebarFile::kParts[i]));
            m_parts[i]->setEnabled(count);
            any |= count && m_parts[i]->isChecked();
        }
        // What Return does.
        (on && !m_sidebar ? m_choose : m_start)->setDefault(true);
        if (!on)
            return;
        m_choose->setText(m_sidebar ? QStringLiteral("&Choose Another File…") : QStringLiteral("&Choose File…"));
        m_choose->setEnabled(!m_reading);
        m_source->setEnabled(!m_reading);
        m_start->setEnabled(any);
        m_text->setPlainText(m_sidebar ? qt(m_sidebar->text(what)) : qt(SidebarFile::places()));
    }
    void storeSidebar()
    {
        // Shown before the windows are busy with hundreds of tabs.
        m_working->setText(QStringLiteral("Importing…"));
        m_stack->setCurrentIndex(1);
        m_start->hide();
        m_buttons->button(QDialogButtonBox::Cancel)->setEnabled(false);
        QTimer::singleShot(100, this, [this] {
            m_sidebar->store(choice(), m_window);
            QString text = QStringLiteral("<p><b>%1</b></p>").arg(qt(m_sidebar->said()).toHtmlEscaped());
            for (const auto& note : m_sidebar->notes())
                text += QStringLiteral("<p>%1</p>").arg(qt(note).toHtmlEscaped());
            m_results->setText(text);
            m_undo->setVisible(m_sidebar->canUndo());
            showResults(m_sidebar->opened());
            announce(m_results, qt(m_sidebar->said()), true);
        });
    }
    void undoSidebar()
    {
        m_undo->hide();
        m_working->setText(QStringLiteral("Undoing…"));
        m_stack->setCurrentIndex(1);
        m_buttons->button(QDialogButtonBox::Close)->setEnabled(false);
        QTimer::singleShot(100, this, [this] {
            const auto said = qt(m_sidebar->undo());
            m_results->setText(QStringLiteral("<p><b>%1</b></p>").arg(said.toHtmlEscaped()));
            showResults(0);
            announce(m_results, said, true);
        });
    }

    // ------------------------------------------------ a browser's profile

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
        const auto* source = size_t(m_source->currentIndex()) < m_sources.size() ? &m_sources[m_source->currentIndex()] : nullptr;
        for (const auto& [kind, box] : m_kinds)
            box->setVisible(source && (source->kinds & kind));
        m_bookmarksFile->setVisible(!fromSidebar());
        m_start->setEnabled(wanted());
        if (m_text)
            updateSidebar();
    }
    void run()
    {
        if (fromSidebar() && m_sidebar)
            return storeSidebar();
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
        showResults(report.window);
    }
    // opened: a new window for the tabs, 0 for none.
    void showResults(uint64_t opened)
    {
        m_stack->setCurrentIndex(2);
        m_buttons->setStandardButtons(QDialogButtonBox::Close);
        if (auto* close = m_buttons->button(QDialogButtonBox::Close))
            close->setFocus();
        // It is in front of this one now: the report becomes that one's
        // dialog, which Wayland keeps in front of it.
        for (const auto& window : Browser::shared().windows()) {
            auto* front = opened && window->id() == opened ? dynamic_cast<QWidget*>(window->delegate()) : nullptr;
            if (!front)
                continue;
            setParent(front, windowFlags());
            show();
            raise();
            activateWindow();
        }
    }

    const uint64_t m_window;
    const std::vector<importing::Source> m_sources;
    std::shared_ptr<ImportJob> m_job;
    QStackedWidget* m_stack = nullptr;
    QComboBox* m_source = nullptr;
    QLabel *m_results = nullptr, *m_engineText = nullptr;
    QPushButton* m_useEngine = nullptr;
    QDialogButtonBox* m_buttons = nullptr;
    QPushButton* m_start = nullptr;
    std::vector<std::pair<importing::Kind, QCheckBox*>> m_kinds;
    QPushButton* m_bookmarksFile = nullptr;
    // A sidebar's file: null without the profile's pins.
    std::shared_ptr<SidebarFile> m_sidebar;
    QLabel *m_about = nullptr, *m_working = nullptr;
    QPlainTextEdit* m_text = nullptr;
    QPushButton *m_choose = nullptr, *m_undo = nullptr;
    std::vector<QCheckBox*> m_profiles, m_parts, m_options;
    bool m_reading = false;
};

} // namespace

void BrowserWindow::showImport()
{
    auto* dialog = new ImportDialog(this, m_model->id(), [this] { Browser::shared().importBookmarksIn(*m_model); });
    dialog->show();
}

} // namespace summit::kde
