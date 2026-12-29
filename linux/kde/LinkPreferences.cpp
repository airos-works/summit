// Summit for KDE: Preferences › Tabs › Links: where links from other
// applications open, the rules for links (#715, core's LinkRouting.h) with
// their editor and Test a Link, and the addresses that are rewritten.
#include "BrowserWindow.h"
#include "Announce.h"

#include "core/BrowserProfiles.h"
#include "core/LinkRouting.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <iterator>
#include <memory>

using summit::desktop::Browser;
namespace routing = summit::routing;

namespace summit::kde {

namespace {

constexpr routing::Target kTargets[] = { routing::Target::Tab, routing::Target::Window, routing::Target::PrivateWindow, routing::Target::SmallWindow };
constexpr routing::Match kMatches[] = { routing::Match::Site, routing::Match::Pattern, routing::Match::Contains };

QString qt(const std::string& text)
{
    return QString::fromStdString(text);
}

QStringList TargetLabels()
{
    return { QStringLiteral("A tab"), QStringLiteral("A new window"), QStringLiteral("A private window"), QStringLiteral("A small window") };
}

template<typename Value, size_t N> int PlaceOf(const Value (&values)[N], Value value)
{
    const auto at = std::find(std::begin(values), std::end(values), value);
    return at == std::end(values) ? 0 : int(at - values);
}

QString RuleText(const routing::Rule& rule)
{
    if (rule.text.empty())
        return rule.match == routing::Match::Any ? QStringLiteral("Links from ") + qt(rule.source) : QStringLiteral("New rule");
    return rule.match == routing::Match::Contains ? QStringLiteral("Addresses with “%1”").arg(qt(rule.text)) : qt(rule.text);
}

QString RulePlace(const routing::Rule& rule)
{
    QString text = rule.target == routing::Target::Default ? QStringLiteral("The usual place") : TargetLabels()[PlaceOf(kTargets, rule.target)];
    if (!rule.container.empty())
        text += QStringLiteral(", container ") + qt(rule.container);
    if (!rule.space.empty())
        text += QStringLiteral(", space ") + qt(rule.space);
    if (!rule.profile.empty())
        text += QStringLiteral(", profile ") + qt(rule.profile);
    return text;
}

// The editor's copy: a rule that is not finished stays here, and is not in
// the profile.
class LinkRules final : public QDialog {
public:
    explicit LinkRules(QWidget* parent)
        : QDialog(parent)
        , m_rules(Browser::shared().profile().linkRouting)
    {
        setWindowTitle(QStringLiteral("Link Rules"));
        setAttribute(Qt::WA_DeleteOnClose);
        auto* layout = new QVBoxLayout(this);

        auto* test = new QFormLayout;
        m_link = new QLineEdit(this);
        m_link->setPlaceholderText(QStringLiteral("https://example.com/page"));
        m_answer = new QLabel(this);
        m_answer->setWordWrap(true);
        test->addRow(QStringLiteral("&Test a link:"), m_link);
        test->addRow(QString(), m_answer);
        layout->addLayout(test);
        connect(m_link, &QLineEdit::textChanged, this, [this] { check(); });

        auto* box = new QGroupBox(QStringLiteral("Rules for links from other applications (the first that applies decides)"), this);
        auto* columns = new QHBoxLayout(box);
        auto* left = new QVBoxLayout;
        m_list = new QTreeWidget(box);
        m_list->setAccessibleName(QStringLiteral("Rules"));
        m_list->setHeaderLabels({ QStringLiteral("Links to"), QStringLiteral("Open in") });
        m_list->setRootIsDecorated(false);
        m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        left->addWidget(m_list);
        auto* buttons = new QHBoxLayout;
        auto button = [&](const QString& label, std::function<void()> run) {
            auto* made = new QPushButton(label, box);
            connect(made, &QPushButton::clicked, this, [run = std::move(run)] { run(); });
            buttons->addWidget(made);
            return made;
        };
        button(QStringLiteral("&Add"), [this] {
            if (m_rules.rules.size() >= routing::kMaxRules)
                return;
            m_rules.rules.emplace_back();
            fill(int(m_rules.rules.size()) - 1);
            m_text->setFocus();
        });
        m_remove = button(QStringLiteral("&Remove"), [this] {
            if (const int at = current(); at >= 0) {
                m_rules.rules.erase(m_rules.rules.begin() + at);
                save();
                fill(std::min(at, int(m_rules.rules.size()) - 1));
            }
        });
        m_up = button(QStringLiteral("Move &Up"), [this] { move(-1); });
        m_down = button(QStringLiteral("Move &Down"), [this] { move(1); });
        buttons->addStretch();
        left->addLayout(buttons);
        columns->addLayout(left, 1);

        m_form = new QWidget(box);
        auto* form = new QFormLayout(m_form);
        m_match = new QComboBox(m_form);
        m_match->addItems({ QStringLiteral("A site"), QStringLiteral("An address pattern"), QStringLiteral("Text in the address") });
        m_text = new QLineEdit(m_form);
        m_problem = new QLabel(m_form);
        m_problem->setWordWrap(true);
        m_target = new QComboBox(m_form);
        m_target->addItems(TargetLabels());
        m_container = new QComboBox(m_form);
        m_space = new QComboBox(m_form);
        m_profile = new QComboBox(m_form);
        m_pages = new QCheckBox(QStringLiteral("Also links from one site to another"), m_form);
        form->addRow(QStringLiteral("Links to:"), m_match);
        form->addRow(QStringLiteral("Address:"), m_text);
        form->addRow(m_problem);
        form->addRow(QStringLiteral("Open in:"), m_target);
        form->addRow(QStringLiteral("Container:"), m_container);
        form->addRow(QStringLiteral("Space:"), m_space);
        form->addRow(QStringLiteral("Profile:"), m_profile);
        form->addRow(m_pages);
        columns->addWidget(m_form, 1);
        layout->addWidget(box, 3);

        connect(m_list, &QTreeWidget::currentItemChanged, this, [this] { showRule(); });
        connect(m_list, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item) {
            const int at = m_list->indexOfTopLevelItem(item);
            if (m_filling || at < 0)
                return;
            m_rules.rules[size_t(at)].enabled = item->checkState(0) == Qt::Checked;
            save();
        });
        connect(m_text, &QLineEdit::textEdited, this, [this] { edited(); });
        // The sentence follows the typing; it is spoken when that is done (#839).
        connect(m_text, &QLineEdit::editingFinished, this, [this] {
            if (m_problem->isVisible() && !m_problem->text().isEmpty())
                announce(m_text, m_problem->text(), true);
        });
        connect(m_pages, &QCheckBox::toggled, this, [this] { edited(); });
        for (auto* combo : { m_match, m_target, m_container, m_space, m_profile })
            connect(combo, &QComboBox::currentIndexChanged, this, [this] { edited(); });

        auto* rewrites = new QGroupBox(QStringLiteral("Sites to replace (the rest of the address stays the same)"), this);
        auto* rewriteLayout = new QVBoxLayout(rewrites);
        m_rewrites = new QTreeWidget(rewrites);
        m_rewrites->setAccessibleName(QStringLiteral("Sites to replace"));
        m_rewrites->setHeaderLabels({ QStringLiteral("Instead of"), QStringLiteral("Open") });
        m_rewrites->setRootIsDecorated(false);
        m_rewrites->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        for (const auto& rewrite : m_rules.rewrites)
            new QTreeWidgetItem(m_rewrites, { qt(rewrite.from), qt(rewrite.to) });
        rewriteLayout->addWidget(m_rewrites);
        auto* add = new QHBoxLayout;
        m_from = new QLineEdit(rewrites);
        m_from->setPlaceholderText(QStringLiteral("www.example.com"));
        m_from->setAccessibleName(QStringLiteral("Instead of"));
        m_to = new QLineEdit(rewrites);
        m_to->setPlaceholderText(QStringLiteral("old.example.com"));
        m_to->setAccessibleName(QStringLiteral("Open"));
        auto* addSite = new QPushButton(QStringLiteral("Add &Site"), rewrites);
        auto* removeSite = new QPushButton(QStringLiteral("R&emove"), rewrites);
        removeSite->setEnabled(false);
        connect(m_rewrites, &QTreeWidget::itemSelectionChanged, removeSite, [this, removeSite] { removeSite->setEnabled(!m_rewrites->selectedItems().isEmpty()); });
        for (QWidget* widget : std::initializer_list<QWidget*> { m_from, m_to, addSite, removeSite })
            add->addWidget(widget);
        rewriteLayout->addLayout(add);
        m_rewriteProblem = new QLabel(rewrites);
        m_rewriteProblem->setVisible(false);
        rewriteLayout->addWidget(m_rewriteProblem);
        layout->addWidget(rewrites, 2);
        connect(addSite, &QPushButton::clicked, this, [this] {
            const auto rewrite = routing::Cleaned(routing::HostRewrite { true, m_from->text().toStdString(), m_to->text().toStdString() });
            auto problem = routing::Problem(rewrite);
            if (problem.empty() && m_rules.rewrites.size() >= routing::kMaxRewrites)
                problem = "There are too many.";
            m_rewriteProblem->setText(qt(problem));
            m_rewriteProblem->setVisible(!problem.empty());
            if (!problem.empty()) {
                announce(m_from, m_rewriteProblem->text(), true);
                return;
            }
            m_rules.rewrites.push_back(rewrite);
            new QTreeWidgetItem(m_rewrites, { qt(rewrite.from), qt(rewrite.to) });
            m_from->clear();
            m_to->clear();
            save();
        });
        connect(removeSite, &QPushButton::clicked, this, [this] {
            auto* item = m_rewrites->currentItem();
            const int at = item ? m_rewrites->indexOfTopLevelItem(item) : -1;
            if (at < 0)
                return;
            m_rules.rewrites.erase(m_rules.rewrites.begin() + at);
            delete m_rewrites->takeTopLevelItem(at);
            save();
        });

        auto* close = new QDialogButtonBox(QDialogButtonBox::Close, this);
        // Return in a field does not close the window.
        for (auto* each : findChildren<QPushButton*>())
            each->setAutoDefault(false);
        connect(close, &QDialogButtonBox::rejected, this, &QDialog::reject);
        layout->addWidget(close);
        fill(m_rules.rules.empty() ? -1 : 0);
        check();
        resize(760, 600);
    }

private:
    int current() const
    {
        auto* item = m_list->currentItem();
        return item ? m_list->indexOfTopLevelItem(item) : -1;
    }

    void save()
    {
        // Without those that cannot be kept.
        Browser::shared().profile().linkRouting = routing::FromJson(routing::ToJson(m_rules));
        Browser::shared().saveSoon();
        check();
    }

    void check()
    {
        const std::string typed = m_link->text().trimmed().toStdString();
        const std::string url = typed.find("://") == std::string::npos ? "https://" + typed : typed;
        m_answer->setText(typed.empty() ? QStringLiteral("Type or paste an address to see where it opens.")
                : qt(routing::Explain(Browser::shared().profile().linkRouting, { url, "", true })));
    }

    void move(int step)
    {
        const int at = current(), to = at + step;
        if (at < 0 || to < 0 || to >= int(m_rules.rules.size()))
            return;
        std::swap(m_rules.rules[size_t(at)], m_rules.rules[size_t(to)]);
        save();
        fill(to);
    }

    static void ShowRow(QTreeWidgetItem* item, const routing::Rule& rule)
    {
        const auto problem = routing::Problem(rule);
        item->setText(0, RuleText(rule));
        item->setText(1, problem.empty() ? RulePlace(rule) : QStringLiteral("Not finished"));
    }

    void fill(int select)
    {
        m_filling = true;
        m_list->clear();
        for (const auto& rule : m_rules.rules) {
            auto* item = new QTreeWidgetItem(m_list);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(0, rule.enabled ? Qt::Checked : Qt::Unchecked);
            ShowRow(item, rule);
        }
        m_filling = false;
        if (select >= 0)
            m_list->setCurrentItem(m_list->topLevelItem(select));
        showRule();
    }

    // The names there are, none first; a name this computer lacks stays, marked.
    static void FillNames(QComboBox* combo, const QString& none, const std::vector<std::string>& names, const std::string& value)
    {
        combo->clear();
        combo->addItem(none, QString());
        for (const auto& name : names) {
            combo->addItem(qt(name), qt(name));
            if (!qt(name).compare(qt(value), Qt::CaseInsensitive))
                combo->setCurrentIndex(combo->count() - 1);
        }
        if (!value.empty() && !combo->currentIndex()) {
            combo->addItem(qt(value) + QStringLiteral(" (not on this computer)"), qt(value));
            combo->setCurrentIndex(combo->count() - 1);
        }
    }

    void showRule()
    {
        if (m_filling)
            return;
        const int at = current();
        m_form->setEnabled(at >= 0);
        m_remove->setEnabled(at >= 0);
        m_up->setEnabled(at > 0);
        m_down->setEnabled(at >= 0 && at + 1 < int(m_rules.rules.size()));
        m_filling = true;
        const routing::Rule rule = at >= 0 ? m_rules.rules[size_t(at)] : routing::Rule {};
        auto& browser = Browser::shared();
        std::vector<std::string> containers, spaces, profiles;
        for (const auto& container : browser.containers())
            if (!browser.isTemporaryContainer(container.id))
                containers.push_back(container.name);
        for (const auto& space : browser.spaces())
            spaces.push_back(space.space.name);
        for (const auto& profile : browser.profiles().entries)
            profiles.push_back(profile.name);
        m_match->setCurrentIndex(PlaceOf(kMatches, rule.match));
        m_match->setEnabled(rule.match != routing::Match::Any);
        m_text->setText(qt(rule.text));
        m_text->setEnabled(rule.match != routing::Match::Any);
        m_target->setCurrentIndex(PlaceOf(kTargets, rule.target));
        FillNames(m_container, QStringLiteral("None"), containers, rule.container);
        FillNames(m_space, QStringLiteral("The one on show"), spaces, rule.space);
        FillNames(m_profile, QStringLiteral("This one"), profiles, rule.profile);
        m_pages->setChecked(rule.pages);
        m_filling = false;
        showProblem();
    }

    void showProblem()
    {
        const int at = current();
        const auto problem = at < 0 ? std::string() : routing::Problem(m_rules.rules[size_t(at)]);
        m_problem->setText(qt(problem));
        m_problem->setVisible(!problem.empty());
        static const char* hints[] = { "example.com", "*.example.com/docs/*", "utm_source" };
        m_text->setPlaceholderText(QString::fromLatin1(hints[std::clamp(m_match->currentIndex(), 0, 2)]));
    }

    void edited()
    {
        const int at = current();
        if (m_filling || at < 0)
            return;
        auto& rule = m_rules.rules[size_t(at)];
        if (rule.match != routing::Match::Any) {
            rule.match = kMatches[std::clamp(m_match->currentIndex(), 0, int(std::size(kMatches)) - 1)];
            rule.text = m_text->text().toStdString();
        }
        rule.target = kTargets[std::clamp(m_target->currentIndex(), 0, int(std::size(kTargets)) - 1)];
        rule.container = m_container->currentData().toString().toStdString();
        rule.space = m_space->currentData().toString().toStdString();
        rule.profile = m_profile->currentData().toString().toStdString();
        rule.pages = m_pages->isChecked();
        m_filling = true;
        ShowRow(m_list->currentItem(), rule);
        m_filling = false;
        showProblem();
        save();
    }

    routing::Rules m_rules;
    bool m_filling = false;
    QLineEdit* m_link = nullptr;
    QLabel* m_answer = nullptr;
    QTreeWidget* m_list = nullptr;
    QPushButton* m_remove = nullptr;
    QPushButton* m_up = nullptr;
    QPushButton* m_down = nullptr;
    QWidget* m_form = nullptr;
    QComboBox* m_match = nullptr;
    QLineEdit* m_text = nullptr;
    QLabel* m_problem = nullptr;
    QComboBox* m_target = nullptr;
    QComboBox* m_container = nullptr;
    QComboBox* m_space = nullptr;
    QComboBox* m_profile = nullptr;
    QCheckBox* m_pages = nullptr;
    QTreeWidget* m_rewrites = nullptr;
    QLineEdit* m_from = nullptr;
    QLineEdit* m_to = nullptr;
    QLabel* m_rewriteProblem = nullptr;
};

} // namespace

QGroupBox* linksGroup(QWidget* parent)
{
    static constexpr routing::Target kFallbacks[] = { routing::Target::Default, routing::Target::Window, routing::Target::PrivateWindow, routing::Target::SmallWindow };
    auto* group = new QGroupBox(QStringLiteral("Links"), parent);
    auto* form = new QFormLayout(group);
    auto* fallback = new QComboBox(group);
    fallback->addItems(TargetLabels());
    fallback->setCurrentIndex(PlaceOf(kFallbacks, Browser::shared().profile().linkRouting.fallback.target));
    QObject::connect(fallback, &QComboBox::currentIndexChanged, fallback, [](int index) {
        Browser::shared().profile().linkRouting.fallback.target = kFallbacks[std::clamp(index, 0, int(std::size(kFallbacks)) - 1)];
        Browser::shared().saveSoon();
    });
    form->addRow(QStringLiteral("Open links from other applications in:"), fallback);
    auto* rules = new QPushButton(QStringLiteral("Link rules…"), group);
    rules->setToolTip(QStringLiteral("Where the links to a site open, and sites to replace by others"));
    QObject::connect(rules, &QPushButton::clicked, group, [group] { (new LinkRules(group->window()))->show(); });
    form->addRow(rules);
    form->setAlignment(rules, Qt::AlignLeft);
    return group;
}

} // namespace summit::kde
