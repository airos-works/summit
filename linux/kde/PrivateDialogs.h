// The file dialogs of private and Tor windows: Qt's own, in Summit's process.
// The desktop's keep lists of the files chosen; Qt's keeps the folders
// visited, which are put back as they were.
#pragma once

#include <QString>
#include <QStringList>
#include <QVariant>

#include <memory>

class QFileDialog;
class QWidget;

namespace summit::kde {

class PrivateDialogs {
public:
    // Before the dialog is made; null for an ordinary window's. While one
    // lives, dialogs that others open (the print dialog's) are Qt's too.
    static std::shared_ptr<PrivateDialogs> For(bool isPrivate) { return isPrivate ? std::make_shared<PrivateDialogs>() : nullptr; }
    PrivateDialogs();
    ~PrivateDialogs();

    // The person's places, as the desktop's dialogs list them.
    void prepare(QFileDialog&) const;
    // Before a dialog goes: it saves the folders visited then.
    void forget(QFileDialog&) const;

private:
    QVariant m_history, m_last, m_places;
    bool m_native;
};

// Asks for a file, one to open or (save) where to save one; empty when the
// person cancelled.
QString AskForFile(QWidget* parent, bool isPrivate, bool save, const QString& title, const QString& start, const QString& filter = { });

} // namespace summit::kde
