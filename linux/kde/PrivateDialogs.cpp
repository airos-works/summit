// (Before Qt's headers, whose "signals" is a macro.)
#include <gio/gunixmounts.h>

#include "PrivateDialogs.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <QXmlStreamReader>

namespace summit::kde {

namespace {

// The folders in the places of Plasma's dialogs, in their order; without
// Plasma, the home folder and GTK's bookmarks. A drive or a network folder is
// one of them when it is mounted.
QList<QUrl> Places()
{
    QList<QUrl> places;
    const auto add = [&](const QUrl& url) {
        if (url.isLocalFile() && !places.contains(url) && QFileInfo(url.toLocalFile()).isDir())
            places << url;
    };
    const auto data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (QFile file(data + QStringLiteral("/user-places.xbel")); file.open(QIODevice::ReadOnly)) {
        QXmlStreamReader xml(&file);
        QUrl url;
        bool hidden = false;
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isStartElement() && xml.name() == QLatin1String("bookmark")) {
                url = QUrl(xml.attributes().value(QLatin1String("href")).toString());
                hidden = false;
            } else if (xml.isStartElement() && xml.name() == QLatin1String("IsHidden"))
                hidden = xml.readElementText() == QLatin1String("true");
            else if (xml.isEndElement() && xml.name() == QLatin1String("bookmark") && !hidden)
                add(url);
        }
    }
    if (places.isEmpty()) {
        add(QUrl::fromLocalFile(QDir::homePath()));
        const auto config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
        if (QFile file(config + QStringLiteral("/gtk-3.0/bookmarks")); file.open(QIODevice::ReadOnly))
            for (const auto& line : file.readAll().split('\n'))
                add(QUrl::fromEncoded(line.left(line.indexOf(' '))));
    }
    // From the system's list, which asks no drive (one that is gone would not answer).
    GList* mounts = g_unix_mounts_get(nullptr);
    for (auto* item = mounts; item; item = item->next) {
        const auto root = QFile::decodeName(g_unix_mount_get_mount_path(static_cast<GUnixMountEntry*>(item->data)));
        if (root == QLatin1String("/") || root.startsWith(QLatin1String("/media/")) || root.startsWith(QLatin1String("/run/media/"))
            || root.startsWith(QLatin1String("/mnt/"))) {
            if (const auto url = QUrl::fromLocalFile(root); !places.contains(url))
                places << url;
        }
    }
    g_list_free_full(mounts, [](gpointer mount) { g_unix_mount_free(static_cast<GUnixMountEntry*>(mount)); });
    return places;
}

// Where Qt's dialog keeps its folders (QFileDialog's own settings).
const QString kHistory = QStringLiteral("FileDialog/history"), kLast = QStringLiteral("FileDialog/lastVisited"),
              kPlaces = QStringLiteral("FileDialog/shortcuts");

} // namespace

PrivateDialogs::PrivateDialogs()
    : m_native(!QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs))
{
    QSettings settings(QSettings::UserScope, QStringLiteral("QtProject"));
    m_history = settings.value(kHistory);
    m_last = settings.value(kLast);
    m_places = settings.value(kPlaces);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, true);
}

PrivateDialogs::~PrivateDialogs()
{
    {
        // The folder the next dialog would open at is the process's too.
        QFileDialog dialog;
        forget(dialog);
    }
    if (m_native)
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, false);
    QSettings settings(QSettings::UserScope, QStringLiteral("QtProject"));
    for (const auto& [key, value] : { std::pair(kHistory, m_history), std::pair(kLast, m_last), std::pair(kPlaces, m_places) }) {
        if (value.isValid())
            settings.setValue(key, value);
        else
            settings.remove(key);
    }
}

void PrivateDialogs::prepare(QFileDialog& dialog) const { dialog.setSidebarUrls(Places()); }

void PrivateDialogs::forget(QFileDialog& dialog) const
{
    const auto last = QUrl(m_last.toString()).toLocalFile();
    dialog.setDirectory(last.isEmpty() ? QDir::homePath() : last);
    QStringList folders;
    for (const auto& folder : m_history.toStringList())
        folders << QUrl(folder).toLocalFile();
    dialog.setHistory(folders);
}

QString AskForFile(QWidget* parent, bool isPrivate, bool save, const QString& title, const QString& start, const QString& filter)
{
    const auto quiet = PrivateDialogs::For(isPrivate);
    if (!quiet)
        return save ? QFileDialog::getSaveFileName(parent, title, start, filter) : QFileDialog::getOpenFileName(parent, title, start, filter);
    const QFileInfo at(start);
    QFileDialog dialog(parent, title, at.isDir() ? start : at.path(), filter);
    dialog.setAcceptMode(save ? QFileDialog::AcceptSave : QFileDialog::AcceptOpen);
    dialog.setFileMode(save ? QFileDialog::AnyFile : QFileDialog::ExistingFile);
    if (!at.isDir() && !start.isEmpty())
        dialog.selectFile(at.fileName());
    quiet->prepare(dialog);
    const bool chosen = dialog.exec() == QDialog::Accepted;
    const auto files = dialog.selectedFiles();
    quiet->forget(dialog);
    return chosen && !files.isEmpty() ? files.first() : QString();
}

} // namespace summit::kde
