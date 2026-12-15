# WebKit's LibreSSL port lacks OpenSSL's CT, OCSP and BLAKE2 APIs.
# Use the same LTS release as Summit on Linux, with the MSVC ABI throughout.
vcpkg_download_distfile(archive
    URLS "https://github.com/openssl/openssl/releases/download/openssl-${VERSION}/openssl-${VERSION}.tar.gz"
    FILENAME "openssl-${VERSION}.tar.gz"
    SHA512 c4c8136fd2c98d13bb85a57bfb0def25c906f47f1fe97675cd114594944eab957b5b81a3e0f48826e1a0f093afff5e83766b539d49768f6db68310fd678d7de6)
vcpkg_extract_source_archive(source ARCHIVE "${archive}")
vcpkg_execute_required_process(
    COMMAND bash "${CMAKE_CURRENT_LIST_DIR}/build.sh" "${VCPKG_ROOT_DIR}/.." "${VCPKG_CONCURRENCY}"
    WORKING_DIRECTORY "${source}"
    LOGNAME build-${TARGET_TRIPLET})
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
