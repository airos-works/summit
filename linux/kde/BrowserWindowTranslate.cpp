// Summit for KDE: Translate Text… and Translate Selection (#334), as air/OS's
// Translate window (src/ui/TranslateWindow.cpp): typed, pasted or selected
// text translated on this computer with the same models as pages
// (Translation::translateText), the source language detected or chosen, swap
// and copy.
#include "BrowserWindow.h"

#include "common/Translation.h"

#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

#include <memory>

using summit::desktop::Browser;
using summit::desktop::Translation;

namespace summit::kde {

void BrowserWindow::showTranslateText(const QString& text)
{
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("Translate — Summit"));
    dialog->resize(640, 520);
    auto* layout = new QVBoxLayout(dialog);

    // From (Detect, or a language), swap, to.
    const auto codes = Translation::languages();
    auto* from = new QComboBox(dialog);
    auto* to = new QComboBox(dialog);
    from->addItem(QStringLiteral("Detect Language"), QString());
    const std::string target = Browser::shared().translation().targetLanguage();
    for (const auto& code : codes) {
        const QString name = QString::fromStdString(Translation::languageName(code));
        from->addItem(name, QString::fromStdString(code));
        to->addItem(name, QString::fromStdString(code));
        if (code == target)
            to->setCurrentIndex(to->count() - 1);
    }
    auto* swap = new QToolButton(dialog);
    swap->setText(QStringLiteral("⇄"));
    swap->setToolTip(QStringLiteral("Swap Languages"));
    auto* languages = new QHBoxLayout;
    languages->addWidget(from, 1);
    languages->addWidget(swap);
    languages->addWidget(to, 1);
    layout->addLayout(languages);

    auto* source = new QPlainTextEdit(dialog);
    source->setPlainText(text);
    auto* result = new QPlainTextEdit(dialog);
    result->setReadOnly(true);
    layout->addWidget(source, 1);
    layout->addWidget(result, 1);
    auto* status = new QLabel(QStringLiteral("Nothing leaves this computer: the language files are downloaded once."), dialog);
    status->setWordWrap(true);
    layout->addWidget(status);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto* copy = new QPushButton(QStringLiteral("Copy Translation"), dialog);
    auto* translate = new QPushButton(QStringLiteral("Translate"), dialog);
    translate->setDefault(true);
    auto* close = new QPushButton(QStringLiteral("Close"), dialog);
    buttons->addWidget(copy);
    buttons->addWidget(translate);
    buttons->addWidget(close);
    layout->addLayout(buttons);

    // The latest request's answer only.
    auto request = std::make_shared<uint64_t>(0);
    auto run = [dialog, from, to, source, result, status, translate, request] {
        status->setText(QStringLiteral("Translating…"));
        translate->setEnabled(false);
        const uint64_t mine = ++*request;
        QPointer<QDialog> alive = dialog;
        Browser::shared().translation().translateText(source->toPlainText().toStdString(), from->currentData().toString().toStdString(),
            to->currentData().toString().toStdString(), [alive, mine, request, result, status, translate](const Translation::TextResult& answer) {
                if (!alive || mine != *request)
                    return;
                translate->setEnabled(true);
                if (!answer.error.empty()) {
                    status->setText(QString::fromStdString(answer.error));
                    return;
                }
                result->setPlainText(QString::fromStdString(answer.translation));
                status->setText(QStringLiteral("Translated from %1 to %2 on this computer")
                        .arg(QString::fromStdString(Translation::languageName(answer.from)), QString::fromStdString(Translation::languageName(answer.to))));
            });
    };
    connect(translate, &QPushButton::clicked, dialog, run);
    connect(close, &QPushButton::clicked, dialog, &QDialog::close);
    connect(copy, &QPushButton::clicked, dialog, [result] {
        if (!result->toPlainText().isEmpty())
            QGuiApplication::clipboard()->setText(result->toPlainText());
    });
    connect(swap, &QToolButton::clicked, dialog, [from, to, source, result] {
        // The text's language becomes the target, and the translation the text.
        if (from->currentIndex() == 0)
            return;
        const int fromIndex = from->currentIndex(), toIndex = to->currentIndex();
        from->setCurrentIndex(toIndex + 1);
        to->setCurrentIndex(fromIndex - 1);
        if (!result->toPlainText().isEmpty()) {
            source->setPlainText(result->toPlainText());
            result->clear();
        }
    });
    dialog->show();
    source->setFocus();
    // Translate Selection: at once.
    if (!text.isEmpty())
        run();
}

} // namespace summit::kde
