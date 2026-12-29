#include "DragFile.h"

#include <commctrl.h>
#include <memory>
#include <optional>
#include <shlobj.h>
#include <shobjidl_core.h>
#include <windowsx.h>
#include <wrl/client.h>

// Dragging a finished download out of the downloads list (#1040).
namespace summit::win {
namespace {
struct Press {
    std::function<void()> begin;
    std::optional<POINT> at; // the button is down since here
};

LRESULT CALLBACK pressed(HWND button, UINT message, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data)
{
    auto* press = reinterpret_cast<Press*>(data);
    switch (message) {
    case WM_LBUTTONDOWN:
        press->at = POINT { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        break;
    case WM_MOUSEMOVE: {
        if (!press->at) break;
        const UINT dpi = GetDpiForWindow(button);
        if (std::abs(GET_X_LPARAM(l) - press->at->x) < GetSystemMetricsForDpi(SM_CXDRAG, dpi)
            && std::abs(GET_Y_LPARAM(l) - press->at->y) < GetSystemMetricsForDpi(SM_CYDRAG, dpi)) break;
        press->at.reset();
        if (!(w & MK_LBUTTON)) break;
        // Without the mouse the button comes up and tells nobody of a click.
        ReleaseCapture();
        const auto begin = press->begin;
        begin();
        return 0; // The button and `press` may be gone.
    }
    case WM_LBUTTONUP: case WM_CAPTURECHANGED:
        press->at.reset();
        break;
    case WM_NCDESTROY: {
        const std::unique_ptr<Press> done(press);
        RemoveWindowSubclass(button, pressed, id);
        return DefSubclassProc(button, message, w, l);
    }
    }
    return DefSubclassProc(button, message, w, l);
}
}

void onDrag(HWND button, std::function<void()> begin)
{
    auto press = std::make_unique<Press>(Press { std::move(begin), {} });
    if (SetWindowSubclass(button, pressed, 1, reinterpret_cast<DWORD_PTR>(press.get()))) press.release();
}

bool dragFile(HWND from, const std::filesystem::path& file)
{
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error)) return false;
    Microsoft::WRL::ComPtr<IShellItem> item;
    // The shell's own object: the file as CF_HDROP and all else that Explorer
    // offers, with its picture under the pointer.
    Microsoft::WRL::ComPtr<IDataObject> data;
    if (FAILED(SHCreateItemFromParsingName(file.c_str(), nullptr, IID_PPV_ARGS(&item)))
        || FAILED(item->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data)))) return false;
    DWORD effect = DROPEFFECT_NONE;
    return SUCCEEDED(SHDoDragDrop(from, data.Get(), nullptr, DROPEFFECT_COPY, &effect));
}

}
