#pragma once

// A question before something is deleted for good (#834): Cancel is what
// Return and Escape do.

#include <QMessageBox>
#include <QPushButton>
#include <QString>

namespace summit::kde {

inline bool ConfirmLoss(QWidget* parent, const QString& title, const QString& text, const QString& accept)
{
    QMessageBox box(QMessageBox::Warning, title, text, QMessageBox::NoButton, parent);
    box.setTextFormat(Qt::PlainText);
    auto* yes = box.addButton(accept, QMessageBox::DestructiveRole);
    auto* cancel = box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(cancel);
    box.setEscapeButton(cancel);
    box.exec();
    return box.clickedButton() == yes;
}

} // namespace summit::kde
