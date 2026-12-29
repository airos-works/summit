#include "DialogLook.h"
#include "Sync.h"

#include <roapi.h>
#include <userconsentverifierinterop.h>
#include <windows.security.credentials.ui.h>
#include <wrl/client.h>
#include <wrl/wrappers/corewrappers.h>

namespace summit::win {
namespace ui = ABI::Windows::Security::Credentials::UI;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Wrappers::HStringReference;
using Verification = ABI::Windows::Foundation::IAsyncOperation<ui::UserConsentVerificationResult>;

// Desktop interop is optional. A click never counts as user verification.
struct WindowsHello::Impl {
    HRESULT initialized = RoInitialize(RO_INIT_SINGLETHREADED);
    ComPtr<IUserConsentVerifierInterop> interop;
    ComPtr<ABI::Windows::Foundation::IAsyncOperation<ui::UserConsentVerifierAvailability>> availability;
    bool usable = false;

    Impl()
    {
        if (FAILED(initialized)) return;
        ComPtr<ui::IUserConsentVerifierStatics> verifier;
        if (SUCCEEDED(RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Security_Credentials_UI_UserConsentVerifier).Get(),
                IID_PPV_ARGS(&verifier))) && SUCCEEDED(verifier.As(&interop)))
            verifier->CheckAvailabilityAsync(&availability);
    }
    ~Impl()
    {
        availability.Reset();
        interop.Reset();
        if (SUCCEEDED(initialized)) RoUninitialize();
    }
};

WindowsHello::WindowsHello() : impl(std::make_unique<Impl>()) { }
WindowsHello::~WindowsHello() = default;

bool WindowsHello::available()
{
    if (impl->availability) {
        ui::UserConsentVerifierAvailability result;
        if (SUCCEEDED(impl->availability->GetResults(&result))) {
            impl->usable = result == ui::UserConsentVerifierAvailability_Available;
            impl->availability.Reset();
        }
    }
    return impl->usable;
}

bool WindowsHello::verify(HWND owner, const wchar_t* reason)
{
    if (!available()) return false;
    struct Request {
        IUserConsentVerifierInterop* interop;
        const wchar_t* reason;
        ComPtr<Verification> operation;
        ComPtr<::IAsyncInfo> info;

        static INT_PTR CALLBACK proc(HWND dialog, UINT message, WPARAM w, LPARAM l)
        {
            if (message == WM_INITDIALOG) {
                SetWindowLongPtrW(dialog, DWLP_USER, l);
                followTheme(dialog);
                auto& self = *reinterpret_cast<Request*>(l);
                if (FAILED(self.interop->RequestVerificationForWindowAsync(dialog,
                    HStringReference(self.reason).Get(), IID_PPV_ARGS(&self.operation)))
                    || FAILED(self.operation.As(&self.info)) || !SetTimer(dialog, 1, 100, nullptr))
                    EndDialog(dialog, IDCANCEL);
                return TRUE;
            }
            auto* self = reinterpret_cast<Request*>(GetWindowLongPtrW(dialog, DWLP_USER));
            if (!self || !self->info) return FALSE;
            if (message == WM_TIMER) {
                AsyncStatus status;
                if (FAILED(self->info->get_Status(&status))) EndDialog(dialog, IDCANCEL);
                else if (status != AsyncStatus::Started) {
                    ui::UserConsentVerificationResult answer;
                    bool verified = status == AsyncStatus::Completed && SUCCEEDED(self->operation->GetResults(&answer))
                        && answer == ui::UserConsentVerificationResult_Verified;
                    EndDialog(dialog, verified ? IDOK : IDCANCEL);
                }
                return TRUE;
            }
            if (message == WM_COMMAND && LOWORD(w) == IDCANCEL) {
                self->info->Cancel();
                EndDialog(dialog, IDCANCEL);
                return TRUE;
            }
            return FALSE;
        }
    } request { impl->interop.Get(), reason };
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(104), owner, Request::proc,
        reinterpret_cast<LPARAM>(&request)) == IDOK;
}
}
