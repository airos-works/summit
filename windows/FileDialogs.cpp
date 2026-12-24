#include "FileDialogs.h"

#include <shobjidl.h>
#include <shlobj.h>
#include <wrl/client.h>

namespace summit::win {
namespace {
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

// What the dialog of private windows remembers goes under this and is cleared
// before and after each use.
constexpr GUID kDialog { 0x5b1e5c0a, 0x7d43, 0x4c56, { 0x9a, 0x0e, 0x21, 0x4f, 0x0c, 0x6b, 0x77, 0x31 } };

std::vector<COMDLG_FILTERSPEC> filters(const wchar_t* text)
{
    std::vector<COMDLG_FILTERSPEC> list;
    while (text && *text) {
        const auto* pattern = text + wcslen(text) + 1;
        list.push_back({ text, pattern });
        text = pattern + wcslen(pattern) + 1;
    }
    return list;
}

std::vector<fs::path> chosen(IFileDialog& dialog, bool many)
{
    std::vector<fs::path> files;
    auto add = [&](IShellItem* item) {
        PWSTR path = nullptr;
        if (item && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) files.emplace_back(path);
        CoTaskMemFree(path);
    };
    if (!many) {
        ComPtr<IShellItem> item;
        if (SUCCEEDED(dialog.GetResult(&item))) add(item.Get());
        return files;
    }
    ComPtr<IFileOpenDialog> open;
    ComPtr<IShellItemArray> items;
    DWORD count = 0;
    if (FAILED(dialog.QueryInterface(IID_PPV_ARGS(&open))) || FAILED(open->GetResults(&items)) || FAILED(items->GetCount(&count))) return files;
    for (DWORD i = 0; i < count; ++i) {
        ComPtr<IShellItem> item;
        if (SUCCEEDED(items->GetItemAt(i, &item))) add(item.Get());
    }
    return files;
}

std::vector<fs::path> chooseWithDialog(const OPENFILENAMEW& panel, Choose what, bool ownLists)
{
    const bool save = what == Choose::Save;
    ComPtr<IFileDialog> dialog;
    if (FAILED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))
        || (ownLists && FAILED(dialog->SetClientGuid(kDialog)))) return {};
    if (ownLists) dialog->ClearClientData();
    const bool many = what == Choose::Open && panel.Flags & OFN_ALLOWMULTISELECT;
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    options |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_PATHMUSTEXIST;
    if (ownLists) options |= FOS_DONTADDTORECENT;
    if (what == Choose::Folder) options |= FOS_PICKFOLDERS;
    options |= save ? FOS_OVERWRITEPROMPT | FOS_NOREADONLYRETURN : FOS_FILEMUSTEXIST | (many ? FOS_ALLOWMULTISELECT : 0);
    if (FAILED(dialog->SetOptions(options))) return {};
    if (const auto list = filters(panel.lpstrFilter); !list.empty() && what != Choose::Folder) dialog->SetFileTypes(UINT(list.size()), list.data());
    if (panel.lpstrTitle) dialog->SetTitle(panel.lpstrTitle);
    if (panel.lpstrDefExt) dialog->SetDefaultExtension(panel.lpstrDefExt);
    if (panel.lpstrFile && *panel.lpstrFile) dialog->SetFileName(panel.lpstrFile);
    ComPtr<IShellItem> folder;
    if (panel.lpstrInitialDir && SUCCEEDED(SHCreateItemFromParsingName(panel.lpstrInitialDir, nullptr, IID_PPV_ARGS(&folder)))) dialog->SetFolder(folder.Get());
    std::vector<fs::path> files;
    if (SUCCEEDED(dialog->Show(panel.hwndOwner))) files = chosen(*dialog.Get(), many);
    if (ownLists) dialog->ClearClientData();
    return files;
}
}

std::vector<fs::path> chooseFiles(OPENFILENAMEW& panel, Choose what, bool ownLists)
{
    if (ownLists || what == Choose::Folder) return chooseWithDialog(panel, what, ownLists);
    if (!(what == Choose::Save ? GetSaveFileNameW(&panel) : GetOpenFileNameW(&panel))) return {};
    const fs::path first(panel.lpstrFile);
    // Several: their folder, then each name.
    const auto* next = panel.lpstrFile + wcslen(panel.lpstrFile) + 1;
    if (!(panel.Flags & OFN_ALLOWMULTISELECT) || next >= panel.lpstrFile + panel.nMaxFile || !*next) return { first };
    std::vector<fs::path> files;
    for (; *next; next += wcslen(next) + 1) files.push_back(first / next);
    return files;
}

}
