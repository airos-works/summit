#include "Browser.h"

#include <shlobj.h>
#include <propsys.h>
#include <propkey.h>
#include <wrl/client.h>

// The taskbar's menu for Summit (#981): a new window and a new private window.
// Both start the launcher above the versions' folders, so the entries stay
// valid after an update.
namespace summit::win {
namespace {
using Microsoft::WRL::ComPtr;

bool add(IObjectCollection& tasks, const fs::path& program, const wchar_t* title, const wchar_t* option)
{
    ComPtr<IShellLinkW> link;
    ComPtr<IPropertyStore> store;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))
        || FAILED(link->SetPath(program.c_str())) || FAILED(link->SetArguments(option))
        || FAILED(link->SetIconLocation(program.c_str(), 0)) || FAILED(link.As(&store))) return false;
    PROPVARIANT name {};
    name.vt = VT_LPWSTR;
    name.pwszVal = const_cast<wchar_t*>(title);
    return SUCCEEDED(store->SetValue(PKEY_Title, name)) && SUCCEEDED(store->Commit()) && SUCCEEDED(tasks.AddObject(link.Get()));
}

void write(const fs::path& program, const wchar_t* id)
{
    ComPtr<ICustomDestinationList> list;
    ComPtr<IObjectArray> removed, entries;
    ComPtr<IObjectCollection> tasks;
    UINT slots = 0;
    if (FAILED(CoCreateInstance(CLSID_DestinationList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&list)))
        || (id && FAILED(list->SetAppID(id))) || FAILED(list->BeginList(&slots, IID_PPV_ARGS(&removed)))) return;
    if (SUCCEEDED(CoCreateInstance(CLSID_EnumerableObjectCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&tasks)))
        && add(*tasks.Get(), program, L"New window", L"--new-window") && add(*tasks.Get(), program, L"New private window", L"--private-window")
        && SUCCEEDED(tasks.As(&entries)) && SUCCEEDED(list->AddUserTasks(entries.Get())) && SUCCEEDED(list->CommitList())) return;
    list->AbortList();
}
}

void writeJumpList()
{
    const auto program = launcher();
    // Summit's own button, and the pinned one: that has the shortcut's
    // identity, which is the path it starts (nameWindow in SystemMedia.cpp).
    write(program, nullptr);
    wchar_t own[32768];
    const auto length = GetModuleFileNameW(nullptr, own, std::size(own));
    if (length && length < std::size(own) && program != fs::path(own)) write(program, program.c_str());
}

}
