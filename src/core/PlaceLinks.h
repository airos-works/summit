#pragma once
// The links of a space, a folder of pins or a tab group (#1363): as a nested
// Markdown list for the clipboard, all spaces as a file of bookmarks, and the
// pins that "Open all" opens. What is locked (SpaceLock.h) is left out, and so
// are user names and passwords in addresses.
#include "Bookmarks.h"
#include "Pins.h"
#include <map>
#include <string>
#include <vector>

namespace summit {
struct PageRecord;
// A space's pins with their folders (kFavorites for the favorites), or those
// in one folder.
std::vector<BookmarkNode> PinLinks(const Profile&, const std::string& space, const std::string& folder = {});
// Open tabs, those of a group for instance, in their order. Not the tabs of
// pins. name: a folder around them, empty for none.
std::vector<BookmarkNode> TabLinks(const std::vector<PageRecord>& tabs, const std::string& name = {});
// "Copy links": a list of [title](address), a folder as its name with what is
// in it further in. Empty for no links.
std::string LinksMarkdown(const std::vector<BookmarkNode>&);
// "Export spaces": an HTML file that browsers import, with a folder for the
// favorites and one for each space. tabs: the open ones that are no pins, by
// space id. locked: whether a space was left out; the front end says so.
std::string SpacesFile(const Profile&, const std::map<std::string, std::vector<PageRecord>>& tabs, bool* locked = nullptr);
// "Open all": the pages in a folder and in its folders, in order. Ask before
// more than kOpenAllAsks.
constexpr size_t kOpenAllAsks = 10;
std::vector<PlacedPin> PinsIn(const Profile&, const std::string& folder);
}
