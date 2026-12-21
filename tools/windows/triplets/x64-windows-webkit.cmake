# WebKit's x64-windows-webkit triplet for Summit's Windows-hosted build
# (tools/windows/native-build.ps1, --overlay-triplets). It uses the Linux
# builder's choices on Windows: clang-cl 20 and the xwin SDK, chainloaded
# through WebKit's windows-cross.cmake, instead of Visual Studio's cl.exe and
# developer environment. CI does not use this file.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)
set(VCPKG_BUILD_TYPE release)

# native-build.ps1 layout: <root>\win\vcpkg, <root>\webkit, <root>\tools\llvm.
get_filename_component(summit_root "${VCPKG_ROOT_DIR}/../.." ABSOLUTE)
set(summit_llvm "${summit_root}/tools/llvm/bin")
set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE "${summit_root}/webkit/WebKitLibraries/toolchains/windows-cross.cmake")
set(VCPKG_LOAD_VCVARS_ENV OFF)
set(ENV{CC} "${summit_llvm}/clang-cl.exe")
set(ENV{CXX} "${summit_llvm}/clang-cl.exe")
set(ENV{LDFLAGS} "")
# ICU's pkgdata runs link.exe and meson runs lld-link by name: native-build.ps1
# puts a copy of lld-link named link.exe in tools/shim.
set(ENV{PATH} "${summit_root}/tools/shim;${summit_llvm};$ENV{PATH}")

get_filename_component(win "${VCPKG_ROOT_DIR}/.." ABSOLUTE)
set(SDK_INC "${win}/sdk/include")
set(CRT_INC "${win}/crt/include")
set(SDK_LIB "${win}/sdk/lib")
set(CRT_LIB "${win}/crt/lib")
set(VCPKG_C_FLAGS "-Wno-msvc-not-found -imsvc ${CRT_INC} -imsvc ${SDK_INC}/ucrt -imsvc ${SDK_INC}/um -imsvc ${SDK_INC}/shared -imsvc ${SDK_INC}/winrt")
set(VCPKG_CXX_FLAGS "${VCPKG_C_FLAGS}")
# lld-link finds the libraries through LIB. Not /LIBPATH: in VCPKG_LINKER_FLAGS,
# which meson passes to clang-cl ahead of /link, where it reads them as inputs.
set(ENV{INCLUDE} "${CRT_INC};${SDK_INC}/ucrt;${SDK_INC}/um;${SDK_INC}/shared;${SDK_INC}/winrt")
set(ENV{LIB} "${CRT_LIB}/x64;${SDK_LIB}/ucrt/x64;${SDK_LIB}/um/x64")
set(VCPKG_ENV_PASSTHROUGH_UNTRACKED PKG_CONFIG_LIBDIR SUMMIT_LLVM)
set(VCPKG_CMAKE_CONFIGURE_OPTIONS
    "-DCMAKE_C_COMPILER=${summit_llvm}/clang-cl.exe" "-DCMAKE_CXX_COMPILER=${summit_llvm}/clang-cl.exe"
    "-DCMAKE_AR=${summit_llvm}/llvm-lib.exe" "-DCMAKE_LINKER=${summit_llvm}/lld-link.exe"
    "-DCMAKE_MT=${summit_llvm}/llvm-mt.exe" "-DCMAKE_RC_COMPILER=${summit_llvm}/llvm-rc.exe"
    "-DCMAKE_RC_FLAGS=-I ${CRT_INC} -I ${SDK_INC}/ucrt -I ${SDK_INC}/um -I ${SDK_INC}/shared")

# As engine/windows/port.patch adds to WebKit's triplet for the Linux host.
if (PORT STREQUAL "icu")
    set(icu_options "${summit_root}/webkit/WebKitLibraries/toolchains/SummitICU.cmake")
    list(APPEND VCPKG_HASH_ADDITIONAL_FILES "${icu_options}")
    list(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS "-DCMAKE_PROJECT_INCLUDE=${icu_options}")
endif ()
if (PORT STREQUAL "libavif")
    list(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS "-D_aom_dep_lib_m=ucrt")
endif ()

set(CMAKE_EXECUTABLE_SUFFIX_C ".exe")
set(CMAKE_EXECUTABLE_SUFFIX_CXX ".exe")
if (PORT STREQUAL "highway" OR PORT STREQUAL "pixman")
    set(VCPKG_LIBRARY_LINKAGE static)
endif ()
if (PORT STREQUAL "zlib-ng")
    set(ZLIB_COMPAT ON)
endif ()
