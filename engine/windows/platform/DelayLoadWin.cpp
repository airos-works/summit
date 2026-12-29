/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
// Loads a DLL that WebKit2.dll links with /DELAYLOAD at the first call into
// it, in place of the C runtime's __delayLoadHelper2.
//
// The code that lld (20) writes for such a call keeps the caller's first two
// floating point arguments, xmm0 and xmm1, in the 32 bytes that a called
// function may use as its own (its "home space"), and then calls the helper.
// The runtime's helper does use them, so the first call of every such
// function could get wrong numbers: glClearDepthf(1) cleared to 0, and
// glUniform1f() gave a shader 0 (summit#958). This one never writes there.
//
// Seen with lld 20.1.8. To see it without WebKit, link this against a DLL
// with  double four(double a, double b, double c, double d)
//       { return a * 1000 + b * 100 + c * 10 + d; }
// by /DELAYLOAD and delayimp.lib:
//       int main() { printf("%g\n", four(1, 2, 3, 4)); }
// It prints 1034 with the runtime's helper and 1234 with this one.
#include "config.h"

#if USE(SUMMIT) && PLATFORM(WIN) && CPU(X86_64)

#include <windows.h>
#include <delayimp.h>

extern "C" IMAGE_DOS_HEADER __ImageBase;

template<typename T> static T* atOffset(DWORD offset)
{
    return reinterpret_cast<T*>(reinterpret_cast<BYTE*>(&__ImageBase) + offset);
}

extern "C" __attribute__((used)) FARPROC summitDelayLoad(PCImgDelayDescr descriptor, FARPROC* slot)
{
    auto* names = atOffset<const IMAGE_THUNK_DATA>(descriptor->rvaINT);
    auto* table = atOffset<IMAGE_THUNK_DATA>(descriptor->rvaIAT);
    auto* handle = atOffset<HMODULE>(descriptor->rvaHmod);
    const auto& name = names[reinterpret_cast<IMAGE_THUNK_DATA*>(slot) - table];

    DelayLoadInfo info { };
    info.cb = sizeof(info);
    info.pidd = descriptor;
    info.ppfn = slot;
    info.szDll = atOffset<const char>(descriptor->rvaDLLName);
    info.dlp.fImportByName = !IMAGE_SNAP_BY_ORDINAL(name.u1.Ordinal);
    if (info.dlp.fImportByName)
        info.dlp.szProcName = reinterpret_cast<const char*>(atOffset<IMAGE_IMPORT_BY_NAME>(static_cast<DWORD>(name.u1.AddressOfData))->Name);
    else
        info.dlp.dwOrdinal = static_cast<DWORD>(IMAGE_ORDINAL(name.u1.Ordinal));

    // The runtime's exceptions, which name the DLL and the function in a
    // crash report.
    auto fail = [&](DWORD error) {
        info.dwLastError = GetLastError();
        const auto* argument = &info;
        RaiseException(VcppException(ERROR_SEVERITY_ERROR, error), 0, 1, reinterpret_cast<const ULONG_PTR*>(&argument));
        return info.pfnCur;
    };

    auto module = static_cast<HMODULE>(InterlockedCompareExchangePointer(reinterpret_cast<void**>(handle), nullptr, nullptr));
    if (!module) {
        module = LoadLibraryExA(info.szDll, nullptr, 0);
        if (!module)
            return fail(ERROR_MOD_NOT_FOUND);
        // Another thread was faster: one reference is enough.
        if (InterlockedExchangePointer(reinterpret_cast<void**>(handle), module) == module)
            FreeLibrary(module);
    }
    info.hmodCur = module;
    info.pfnCur = GetProcAddress(module, info.dlp.fImportByName ? info.dlp.szProcName : reinterpret_cast<const char*>(static_cast<ULONG_PTR>(info.dlp.dwOrdinal)));
    if (!info.pfnCur)
        return fail(ERROR_PROC_NOT_FOUND);
    InterlockedExchangePointer(reinterpret_cast<void**>(slot), reinterpret_cast<void*>(info.pfnCur));
    return info.pfnCur;
}

// Gives summitDelayLoad() home space of its own.
__asm__(R"(
    .att_syntax
    .text
    .def __delayLoadHelper2
    .scl 2
    .type 32
    .endef
    .globl __delayLoadHelper2
    .p2align 4
    .seh_proc __delayLoadHelper2
__delayLoadHelper2:
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    callq summitDelayLoad
    nop
    addq $40, %rsp
    retq
    .seh_endproc
)");

#endif // USE(SUMMIT) && PLATFORM(WIN) && CPU(X86_64)
