#include "EntryProblem.h"

#include "Announce.h"

#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QScrollArea>
#include <QVariant>

namespace summit::kde {

bool refuse(QLineEdit* field, const std::string& why, QLabel* label)
{
    static constexpr const char* kProperty = "summitProblem";
    if (auto* known = qobject_cast<QLabel*>(field->property(kProperty).value<QObject*>()))
        label = known;
    else if (!why.empty()) {
        if (!label) {
            auto* form = qobject_cast<QFormLayout*>(field->parentWidget()->layout());
            int row = -1;
            QFormLayout::ItemRole role;
            if (form)
                form->getWidgetPosition(field, &row, &role);
            if (row < 0)
                return true;
            label = new QLabel(field->parentWidget());
            form->insertRow(row + 1, QString(), label);
        }
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        field->setProperty(kProperty, QVariant::fromValue<QObject*>(label));
        QObject::connect(field, &QLineEdit::textEdited, label, [field] { refuse(field, {}); });
    }
    field->setStyleSheet(why.empty() ? QString() : QStringLiteral("color: red"));
    if (!label)
        return !why.empty();
    label->setText(QString::fromStdString(why));
    label->setVisible(!why.empty());
    if (why.empty())
        return false;
    announce(field, label->text(), true);
    if (field->hasFocus())
        for (auto* parent = field->parentWidget(); parent; parent = parent->parentWidget())
            if (auto* area = qobject_cast<QScrollArea*>(parent)) {
                area->ensureWidgetVisible(label);
                area->ensureWidgetVisible(field);
            }
    return true;
}

} // namespace summit::kde
