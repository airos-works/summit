# WebKit's LibreSSL port lacks OpenSSL's CT, OCSP and BLAKE2 APIs.
# Use the same LTS release as Summit on Linux, with the MSVC ABI throughout.
vcpkg_download_distfile(archive
    URLS "https://github.com/openssl/openssl/releases/download/openssl-${VERSION}/openssl-${VERSION}.tar.gz"
    FILENAME "openssl-${VERSION}.tar.gz"
    SHA512 49493c3a39e46275140dba404d6f0130a5c9a55523284ac2982954fb4797eeb04ae5bccd01efc86f97444cff2416b3a1f684a664be8d7ca098455d9a741987dd)
vcpkg_extract_source_archive(source ARCHIVE "${archive}")
if (CMAKE_HOST_WIN32)
    # Native Windows build (tools/windows/native-build.ps1): the same script
    # in vcpkg's MSYS2, with LLVM's Windows executables on PATH.
    vcpkg_acquire_msys(msys PACKAGES make perl)
    get_filename_component(llvm_bin "${VCPKG_ROOT_DIR}/../../tools/llvm/bin" ABSOLUTE)
    vcpkg_execute_required_process(
        COMMAND "${CMAKE_COMMAND}" -E env "PATH=${msys}/usr/bin;${llvm_bin}" SUMMIT_LLVM_SUFFIX= MSYS2_ARG_CONV_EXCL=*
            "${msys}/usr/bin/bash.exe" --noprofile --norc "${CMAKE_CURRENT_LIST_DIR}/build.sh" "${VCPKG_ROOT_DIR}/.." "${VCPKG_CONCURRENCY}"
        WORKING_DIRECTORY "${source}"
        LOGNAME build-${TARGET_TRIPLET})
else ()
    vcpkg_execute_required_process(
        COMMAND bash "${CMAKE_CURRENT_LIST_DIR}/build.sh" "${VCPKG_ROOT_DIR}/.." "${VCPKG_CONCURRENCY}"
        WORKING_DIRECTORY "${source}"
        LOGNAME build-${TARGET_TRIPLET})
endif ()
file(INSTALL "${source}/include/openssl" DESTINATION "${CURRENT_PACKAGES_DIR}/include" FILES_MATCHING PATTERN "*.h")
foreach(lib IN ITEMS crypto ssl)
    file(INSTALL "${source}/lib${lib}-3-x64.dll" DESTINATION "${CURRENT_PACKAGES_DIR}/bin")
    file(INSTALL "${source}/lib${lib}.lib" DESTINATION "${CURRENT_PACKAGES_DIR}/lib")
endforeach()
vcpkg_install_copyright(FILE_LIST "${source}/LICENSE.txt")
# ngtcp2 and curl also discover OpenSSL through pkg-config.
file(WRITE "${CURRENT_PACKAGES_DIR}/lib/pkgconfig/openssl.pc"
"prefix=\${pcfiledir}/../..
Name: OpenSSL
Description: TLS and cryptography
Version: ${VERSION}
Libs: -L\${prefix}/lib -llibssl -llibcrypto
Cflags: -I\${prefix}/include
")
