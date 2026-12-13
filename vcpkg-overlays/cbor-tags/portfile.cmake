vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO jkammerland/cbor_tags
    REF "v${VERSION}"
    SHA512 a8e6da0992da3f78f59bdd583c7aa843d4359104906c513f4fac71c87fec9a6bd313a86c9805e25a99cdfaa349ef39c907d13ef2d143ce0989ed8a2883a42916
)
# Package the header-only C++20 surface without upstream's configure-time CPM downloads.
file(COPY "${CMAKE_CURRENT_LIST_DIR}/CMakeLists.txt" "${CMAKE_CURRENT_LIST_DIR}/cbor_tagsConfig.cmake.in"
    DESTINATION "${SOURCE_PATH}")
vcpkg_cmake_configure(SOURCE_PATH "${SOURCE_PATH}")
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(PACKAGE_NAME cbor_tags CONFIG_PATH lib/cmake/cbor_tags)
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug" "${CURRENT_PACKAGES_DIR}/lib")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
