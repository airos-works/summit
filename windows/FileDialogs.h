#pragma once

#include <filesystem>
#include <vector>
#include <windows.h>
#include <commdlg.h>

namespace summit::win {

// Asks where to save a file, which file (or files) to open, or for a folder;
// empty when cancelled. From a private or Tor window (ownLists) Windows keeps neither the
// names nor the folder in its lists of recent files and places.
enum class Choose { Open, Save, Folder };
std::vector<std::filesystem::path> chooseFiles(OPENFILENAMEW& panel, Choose what, bool ownLists);

}
