#pragma once

#include <filesystem>
#include <vector>
#include <windows.h>
#include <commdlg.h>

namespace summit::win {

// Asks where to save a file, or which file (or files) to open; empty when
// cancelled. From a private or Tor window (ownLists) Windows keeps neither the
// names nor the folder in its lists of recent files and places.
std::vector<std::filesystem::path> chooseFiles(OPENFILENAMEW& panel, bool save, bool ownLists);

}
