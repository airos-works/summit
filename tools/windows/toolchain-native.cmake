# Windows host, x64 target: the same clang-cl 20 and xwin-splatted Windows SDK
# as toolchain.cmake, but from native tools (tools/windows/native-build.ps1).
# SUMMIT_LLVM is the extracted clang+llvm-20.1.0-x86_64-pc-windows-msvc tree.
# The host already is Windows x64; naming the system here would mark the
# build as cross-compiled.
file(TO_CMAKE_PATH "$ENV{SUMMIT_LLVM}" llvm)
if (NOT EXISTS "${llvm}/bin/clang-cl.exe")
    message(FATAL_ERROR "Set SUMMIT_LLVM to an LLVM 20 for Windows tree (see tools/windows/native-build.ps1).")
endif ()
set(CMAKE_C_COMPILER "${llvm}/bin/clang-cl.exe")
set(CMAKE_CXX_COMPILER "${llvm}/bin/clang-cl.exe")
set(CMAKE_LINKER "${llvm}/bin/lld-link.exe")
set(CMAKE_AR "${llvm}/bin/llvm-lib.exe")
set(CMAKE_RC_COMPILER "${llvm}/bin/llvm-rc.exe")
set(CMAKE_MT "${llvm}/bin/llvm-mt.exe")
set(CMAKE_RANLIB "${llvm}/bin/llvm-ranlib.exe")
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreadedDLL)

file(TO_CMAKE_PATH "$ENV{VCPKG_ROOT}/.." win)
set(sdk "${win}/sdk")
set(crt "${win}/crt")
set(msvc "-imsvc ${crt}/include -imsvc ${sdk}/include/ucrt -imsvc ${sdk}/include/um -imsvc ${sdk}/include/shared -imsvc ${sdk}/include/winrt")
set(CMAKE_C_FLAGS_INIT "${msvc}")
set(CMAKE_CXX_FLAGS_INIT "${msvc}")
set(CMAKE_RC_FLAGS_INIT "-I ${sdk}/include/um -I ${sdk}/include/shared -I ${sdk}/include/ucrt")
foreach(type EXE SHARED MODULE)
    set(CMAKE_${type}_LINKER_FLAGS_INIT "-libpath:${crt}/lib/x64 -libpath:${sdk}/lib/ucrt/x64 -libpath:${sdk}/lib/um/x64")
endforeach()
