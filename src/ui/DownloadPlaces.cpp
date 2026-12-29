#if SUMMIT_MODERN_WEBKIT
#include "DownloadPlaces.h"
#include "core/DownloadPlace.h"
#include "core/Profile.h"
#include <WebKit/WebKitContext.h>
#include <FindDirectory.h>
#include <Path.h>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace summit {

DownloadChoice DownloadChoiceOf(const Profile& profile)
{
    return { profile.downloadFolder, profile.askDownloadPlace };
}

std::string UsualDownloadFolder(std::string& error)
{
    BPath path;
    status_t status = find_directory(B_USER_DIRECTORY, &path);
    if (status == B_OK) status = path.Append("Downloads");
    if (status != B_OK) {
        error = "Could not locate the Downloads folder: " + std::string(std::strerror(status));
        return {};
    }
    std::error_code code;
    std::filesystem::create_directories(path.Path(), code);
    if (code) {
        error = "Could not open the Downloads folder: " + code.message();
        return {};
    }
    return path.Path();
}

std::string DownloadFolderNow(const DownloadChoice& choice, std::string& error)
{
    if (!choice.folder.empty() && downloads::FolderProblem(choice.folder).empty()) return choice.folder;
    return UsualDownloadFolder(error);
}

void GiveDownloadPlace(BWebKitContext& context, const DownloadChoice& choice)
{
    std::string error;
    const auto usual = UsualDownloadFolder(error);
#ifdef B_WEBKIT_HAS_DOWNLOAD_PLACES
    const auto status = choice.folder.empty() || usual.empty() ? context.SetDownloadDirectory(choice.folder.empty() ? usual.c_str() : choice.folder.c_str())
        : context.SetDownloadDirectory(choice.folder.c_str(), usual.c_str());
    context.SetAskDownloadDestination(choice.ask);
#else
    const auto status = context.SetDownloadDirectory(DownloadFolderNow(choice, error).c_str());
#endif
    if (status != B_OK && status != B_BUSY) std::fprintf(stderr, "Summit: could not configure downloads: %s\n", std::strerror(status));
}

std::string DownloadPlaceNotice(const DownloadChoice& choice, const std::string& path)
{
    if (choice.folder.empty() || path.empty()) return {};
    std::string error;
    const auto usual = UsualDownloadFolder(error);
    if (usual.empty() || !path.starts_with(usual + "/")) return {};
    return downloads::PlaceFor(choice.folder, usual).problem;
}

}
#endif
