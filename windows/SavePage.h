#pragma once

#include <filesystem>
#include <string>
#include <windows.h>

namespace summit::win {
// A name for a page's file: its title, or its site, without what Windows does not allow in names.
std::wstring pageFileName(const std::string& title, const std::string& url, const wchar_t* extension);
// Writes the file in a thread and tells the window (owner) how it went.
void writePage(HWND owner, std::filesystem::path, std::wstring source, std::string content);
}
