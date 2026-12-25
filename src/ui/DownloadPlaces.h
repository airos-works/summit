#pragma once
#if SUMMIT_MODERN_WEBKIT
// Where downloads go (#954, core/DownloadPlace.h): the folder of Preferences ›
// Browsing, or Downloads in the home folder.
#include <string>

class BWebKitContext;

namespace summit {
struct Profile;
struct DownloadChoice {
    std::string folder; // empty: the usual one
    bool ask = false;
    bool operator==(const DownloadChoice&) const = default;
};
DownloadChoice DownloadChoiceOf(const Profile&);
// Downloads in the home folder, made when it is not there. Empty, with error,
// when it cannot be.
std::string UsualDownloadFolder(std::string& error);
// The folder that a download would go to now.
std::string DownloadFolderNow(const DownloadChoice&, std::string& error);
// For the context's downloads from now on; the engine looks at the folder again
// for each one. Application thread.
void GiveDownloadPlace(BWebKitContext&, const DownloadChoice&);
// What to say about a download that started at path: empty, or that the chosen
// folder cannot be used and which one is.
std::string DownloadPlaceNotice(const DownloadChoice&, const std::string& path);
}
#endif
