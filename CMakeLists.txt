cmake_minimum_required(VERSION 3.30)
cmake_policy(SET CMP0141 NEW)
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<IF:$<CONFIG:Debug>,EditAndContinue,ProgramDatabase>" CACHE STRING "MSVC debug information format")

# Use the bundled vcpkg toolchain when the caller did not pass one. Must be set before the first project call
if (NOT DEFINED CMAKE_TOOLCHAIN_FILE AND NOT DEFINED ENV{CMAKE_TOOLCHAIN_FILE}
        AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/vcpkg/scripts/buildsystems/vcpkg.cmake")
    set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/extern/vcpkg/scripts/buildsystems/vcpkg.cmake"
            CACHE FILEPATH "Toolchain file (defaults to the vcpkg submodule)")
    message(STATUS "Using vcpkg toolchain from extern/vcpkg")
endif ()

project(
        NavKit
        VERSION 4.15.0
        DESCRIPTION "An app to create NAVP and AIRG files for use with Hitman: World of Assassination and 007 First Light"
        LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BUILD_TESTING "Build the tests" OFF)
set(NAVKIT_RPKG_LIB_VERSION "v1.12.0")
# The NavKitSDKMod release that this NavKit version works with. The updater tells users to install it when it changes:
# https://github.com/glacier-modding/NavKitSDKMod/releases
set(NAVKIT_SDK_MOD_VERSION "v1.11.0")
set(FFDEC_VERSION "26.5.0")
set(FFDEC_URL "https://github.com/jindrapetrik/jpexs-decompiler/releases/download/version26.5.0/ffdec_26.5.0.zip")
set(FFDEC_SHA256 "8d00c2713a724bb3f7e6c9a64994836ce3a953b5ac264f405d98f92e7c266d33")
set(FFDEC_DOWNLOAD_DIR "${CMAKE_BINARY_DIR}/_deps/ffdec-${FFDEC_VERSION}")
set(FFDEC_ARCHIVE "${FFDEC_DOWNLOAD_DIR}/ffdec_${FFDEC_VERSION}.zip")
set(FFDEC_RUNTIME_DIR "${FFDEC_DOWNLOAD_DIR}/runtime")

file(MAKE_DIRECTORY "${FFDEC_DOWNLOAD_DIR}")
set(FFDEC_ARCHIVE_SHA256 "")
if (EXISTS "${FFDEC_ARCHIVE}")
    file(SHA256 "${FFDEC_ARCHIVE}" FFDEC_ARCHIVE_SHA256)
endif ()
if (NOT FFDEC_ARCHIVE_SHA256 STREQUAL FFDEC_SHA256)
    file(DOWNLOAD
            "${FFDEC_URL}"
            "${FFDEC_ARCHIVE}"
            EXPECTED_HASH "SHA256=${FFDEC_SHA256}"
            SHOW_PROGRESS
            STATUS FFDEC_DOWNLOAD_STATUS
            TLS_VERIFY ON
    )
    list(GET FFDEC_DOWNLOAD_STATUS 0 FFDEC_DOWNLOAD_RESULT)
    list(GET FFDEC_DOWNLOAD_STATUS 1 FFDEC_DOWNLOAD_MESSAGE)
    if (NOT FFDEC_DOWNLOAD_RESULT EQUAL 0)
        file(REMOVE "${FFDEC_ARCHIVE}")
        message(FATAL_ERROR "Failed to download FFDec ${FFDEC_VERSION}: ${FFDEC_DOWNLOAD_MESSAGE}")
    endif ()
    file(SHA256 "${FFDEC_ARCHIVE}" FFDEC_ARCHIVE_SHA256)
endif ()
if (NOT FFDEC_ARCHIVE_SHA256 STREQUAL FFDEC_SHA256)
    message(FATAL_ERROR "FFDec ${FFDEC_VERSION} archive SHA-256 did not match the published digest.")
endif ()
if (NOT EXISTS "${FFDEC_RUNTIME_DIR}/ffdec-cli.jar")
    file(MAKE_DIRECTORY "${FFDEC_RUNTIME_DIR}")
    file(ARCHIVE_EXTRACT INPUT "${FFDEC_ARCHIVE}" DESTINATION "${FFDEC_RUNTIME_DIR}")
endif ()
if (UNIX)
    file(CHMOD
            "${FFDEC_RUNTIME_DIR}/ffdec"
            "${FFDEC_RUNTIME_DIR}/ffdec.sh"
            PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE
    )
endif ()

# alocgen, with which Glacier2Glb.py writes the collision (ALOC) of the ground in HITMAN 3 mods: built by the Glacier
# Modding Team on PhysX 3, for Windows and Linux.
set(ALOCGEN_COMMIT "bf2ec9064a95f621ecd3642ee195f414b20b35d1")
set(ALOCGEN_URL "https://raw.githubusercontent.com/glacier-modding/io_scene_glacier/${ALOCGEN_COMMIT}")
set(ALOCGEN_RUNTIME_DIR "${CMAKE_BINARY_DIR}/_deps/alocgen-${ALOCGEN_COMMIT}")
set(ALOCGEN_FILES "")
if (WIN32)
    list(APPEND ALOCGEN_FILES
            "cb77b306d34d8ff25ba63eb7985dc62b4e3a3ea3e54d125e1be50500cea2802d file_aloc/alocgen.dll"
            "ed09eda639d86c9a86898a7d46dfd7a11d8e166760f888260b048cd4636d9688 file_aloc/PhysX3_x64.dll"
            "6f495246f558e610d2e49b085b45ad22cdb8b77a52b3c2655cb60ef91d7ea966 file_aloc/PhysX3Common_x64.dll"
            "c265e79bb0d8ef467776983c19ea358dc0e5b0d0034970cd4d640410d3b66d3c file_aloc/PhysX3Cooking_x64.dll"
            "4a91a786b6d023c3701d3d621911fa500bc58ac6b91e94ce9b660250ae3e7c73 file_aloc/PxFoundation_x64.dll"
    )
elseif (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(APPEND ALOCGEN_FILES
            "296b896a7ea18024852cd0211c08fccf9a1f431be27f41f06c2f41ed0bdd90c9 file_aloc/libalocgen.so"
            "901c5d8b66f837add1ba4bb3a0d6d5669259ebb4e0565a435b5dce66544f01ff file_aloc/libPhysX3_x64.so"
            "ee900f59f77096fe7fbf1afa3442024fa2d2389cc4d184060da9cc92972db48b file_aloc/libPhysX3Common_x64.so"
            "1610ed42e059a4a4c141f11023bd6c5c8fc1d7e19e934fd6ccaeccaff40f55e6 file_aloc/libPhysX3Cooking_x64.so"
            "e6d200725d01c2b8bac58a969636556f3af68362a8496b9b7a8ada116ee06681 file_aloc/libPxFoundation_x64.so"
    )
endif ()
list(APPEND ALOCGEN_FILES
        "e8d1393f4cf869f197befcf83e2ede403ac9811aeaa067d090552ef6f597e6a3 LICENSE"
        "c6eabf0cfb6896f2620fb0cdfeaaa00d9c2faf16930b48172aebf14719d9a712 file_aloc/license-physx.txt"
        "62d2d642c7d054d4fb4c9b42faad617d6c88fcd91e317f8035aa9f277cc159c3 file_aloc/license-glm.txt"
)
foreach (ALOCGEN_FILE IN LISTS ALOCGEN_FILES)
    string(REPLACE " " ";" ALOCGEN_FILE "${ALOCGEN_FILE}")
    list(GET ALOCGEN_FILE 0 ALOCGEN_FILE_SHA256)
    list(GET ALOCGEN_FILE 1 ALOCGEN_FILE_PATH)
    get_filename_component(ALOCGEN_FILE_NAME "${ALOCGEN_FILE_PATH}" NAME)
    # A file that is there already, and is the right one, isn't downloaded again.
    file(DOWNLOAD
            "${ALOCGEN_URL}/${ALOCGEN_FILE_PATH}"
            "${ALOCGEN_RUNTIME_DIR}/${ALOCGEN_FILE_NAME}"
            EXPECTED_HASH "SHA256=${ALOCGEN_FILE_SHA256}"
            TLS_VERIFY ON
    )
endforeach ()

find_package(BZip2 REQUIRED)

find_package(Freetype REQUIRED)
find_package(GLEW CONFIG REQUIRED)
find_package(OpenGL REQUIRED)
find_package(OpenSSL CONFIG REQUIRED)
find_package(PNG REQUIRED)
find_package(SDL2 CONFIG REQUIRED)
find_package(ZLIB REQUIRED)
find_package(wxWidgets CONFIG REQUIRED)
find_package(assimp CONFIG REQUIRED)
find_package(httplib CONFIG REQUIRED)
find_package(cpptrace CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(minizip CONFIG REQUIRED)
find_package(NanoSVG CONFIG REQUIRED)
find_package(nfd CONFIG REQUIRED)
find_package(poly2tri CONFIG REQUIRED)
find_package(pugixml CONFIG REQUIRED)
find_package(simdjson CONFIG REQUIRED)
find_package(unofficial-brotli CONFIG REQUIRED)
include(cmake/RecastNavigation.cmake)
find_path(SIMPLEINI_INCLUDE_DIR NAMES "SimpleIni.h" HINTS "${PROJECT_SOURCE_DIR}/extern" REQUIRED)

add_library(simpleini INTERFACE IMPORTED GLOBAL)
set_target_properties(simpleini PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${SIMPLEINI_INCLUDE_DIR}"
)
add_subdirectory(src)

set(THIRD_PARTY_DLL_PATHS
        "$<TARGET_FILE:GLEW::glew>"
        "$<TARGET_FILE:SDL2::SDL2>"
        "$<TARGET_FILE:wx::core>"
        "$<TARGET_FILE:wx::gl>"
        "$<TARGET_FILE:wx::html>"
        "$<TARGET_FILE:wx::base>"
        "$<IF:$<CONFIG:Debug>,$<TARGET_FILE_DIR:wx::core>/pcre2-16d.dll,$<TARGET_FILE_DIR:wx::core>/pcre2-16.dll>"
        "$<TARGET_FILE_DIR:wx::core>/jpeg62.dll"
        "$<IF:$<CONFIG:Debug>,$<TARGET_FILE_DIR:wx::core>/tiffd.dll,$<TARGET_FILE_DIR:wx::core>/tiff.dll>"
        "$<TARGET_FILE_DIR:wx::core>/liblzma.dll"
        "$<TARGET_FILE_DIR:wx::core>/libwebp.dll"
        "$<TARGET_FILE_DIR:wx::core>/libwebpdecoder.dll"
        "$<TARGET_FILE_DIR:wx::core>/libwebpdemux.dll"
        "$<TARGET_FILE_DIR:wx::core>/libsharpyuv.dll"
        "$<TARGET_FILE:assimp::assimp>"
        "$<TARGET_FILE:cpptrace::cpptrace>"
        "$<TARGET_FILE:freetype>"
        "$<TARGET_FILE:MINIZIP::minizip>"
        "$<TARGET_FILE:nfd::nfd>"
        "$<TARGET_FILE:simdjson::simdjson>"
        "$<TARGET_FILE:unofficial::brotli::brotlicommon>"
        "$<TARGET_FILE:unofficial::brotli::brotlidec>"
        "$<TARGET_FILE:unofficial::brotli::brotlienc>"
        "$<TARGET_FILE_DIR:assimp::assimp>/poly2tri.dll"
        "$<TARGET_FILE_DIR:assimp::assimp>/pugixml.dll"
        "$<TARGET_FILE_DIR:assimp::assimp>/kubazip.dll"
        "$<IF:$<CONFIG:Debug>,$<TARGET_FILE_DIR:BZip2::BZip2>/../bin/bz2d.dll,$<TARGET_FILE_DIR:BZip2::BZip2>/../bin/bz2.dll>"
        "$<TARGET_FILE_DIR:OpenSSL::Crypto>/../bin/libcrypto-3-x64.dll"
        "$<TARGET_FILE_DIR:OpenSSL::SSL>/../bin/libssl-3-x64.dll"
        "$<IF:$<CONFIG:Debug>,$<TARGET_FILE_DIR:PNG::PNG>/../bin/libpng16d.dll,$<TARGET_FILE_DIR:PNG::PNG>/../bin/libpng16.dll>"
        "$<IF:$<CONFIG:Debug>,$<TARGET_FILE_DIR:ZLIB::ZLIB>/../bin/zd.dll,$<TARGET_FILE_DIR:ZLIB::ZLIB>/../bin/z.dll>"
)
if (BUILD_TESTING)
    enable_testing()
    add_subdirectory(tests)
endif ()

find_program(CLANG_FORMAT_EXE NAMES clang-format)
find_program(CLANG_TIDY_EXE NAMES clang-tidy)

if(CLANG_FORMAT_EXE OR CLANG_TIDY_EXE)
    execute_process(
            COMMAND git config core.hooksPath "${CMAKE_CURRENT_SOURCE_DIR}/scripts"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            RESULT_VARIABLE GIT_HOOKS_CONFIG_RESULT
    )
    if(GIT_HOOKS_CONFIG_RESULT EQUAL 0)
        if(CLANG_FORMAT_EXE)
            execute_process(COMMAND git config local.clangFormatPath "${CLANG_FORMAT_EXE}" WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
        endif()
        if(CLANG_TIDY_EXE)
            execute_process(COMMAND git config local.clangTidyPath "${CLANG_TIDY_EXE}" WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
        endif()
    endif()
endif()

if(CLANG_FORMAT_EXE)
    file(GLOB_RECURSE QUALITY_SOURCES CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/include/*.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/include/*.h"
            "${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp"
    )
    list(FILTER QUALITY_SOURCES EXCLUDE REGEX ".*(vcpkg_cached_data|build|vcpkg|extern|simdjson|swfmill|stb_truetype|ConcurrentQueue|easywsclient|QuickDigest|ResourceLib_HM3).*")

    add_custom_target(format
            COMMAND ${CLANG_FORMAT_EXE} -i -style=file ${QUALITY_SOURCES}
            COMMENT "Formatting source files with ClangFormat..."
    )
endif()

if(CLANG_TIDY_EXE)
    set(SHADOW_TIDY_DB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/build/clang-tools-cache")

    execute_process(
            COMMAND git config local.clangTidyDbPath "${SHADOW_TIDY_DB_DIR}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    )

    get_filename_component(CLANG_BIN_DIR "${CLANG_TIDY_EXE}" DIRECTORY)
    set(CLANG_RESOURCE_DIR "${CLANG_BIN_DIR}/../lib/clang/18")
    if(NOT EXISTS "${CLANG_RESOURCE_DIR}")
        set(CLANG_RESOURCE_DIR "${CLANG_BIN_DIR}/../lib/clang/19")
    endif()

    # CRITICAL CHANGE: We explicitly add -checks='-*...'.
    # This disables the 60,000 un-actionable structural header alerts, focusing
    # only on your redundant semicolons, declarations, and modernization fixes.
    add_custom_target(tidy
            COMMAND ${CMAKE_COMMAND} --preset generate-compile-commands -DCMAKE_CXX_SCAN_FOR_MODULES=OFF
            COMMAND powershell -NoProfile -Command
            "$json = Get-Content '${SHADOW_TIDY_DB_DIR}/compile_commands.json' -Raw | ConvertFrom-Json;"
            "$files = $json.file | Where-Object { $_ -match 'src|include' } | Where-Object { $_ -notmatch 'vcpkg_cached_data|build|vcpkg|extern|simdjson|swfmill|stb_truetype|ConcurrentQueue|easywsclient|QuickDigest|ResourceLib_HM3' } | Select-Object -Unique;"
            "if ($files) { & '${CLANG_TIDY_EXE}' -p '${SHADOW_TIDY_DB_DIR}' -checks='-*,readability-redundant-declaration,modernize-use-equals-default,readability-redundant-member-init,modernize-concat-nested-namespaces,performance-*' --system-headers=0 --header-filter='^(?!.*(vcpkg_cached_data^|build^|vcpkg^|extern^|simdjson^|swfmill^|stb_truetype^|ConcurrentQueue^|easywsclient^|QuickDigest^|ResourceLib_HM3)).*' --extra-arg=--driver-mode=cl --extra-arg=-D_ALLOW_RTCc_IN_STL --extra-arg=-resource-dir='${CLANG_RESOURCE_DIR}' --fix $files }"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            COMMENT "Generating database and running isolated ClangTidy fixes..."
    )
endif()

# This creates an isolated, non-compiled group solely for CLion's indexer
file(GLOB_RECURSE IDE_RESOURCES "src/resource/*")

add_custom_target(clion_indexer_helper
        SOURCES ${IDE_RESOURCES}
)

option(BUILD_INSTALLER "Build the WiX MSI installer on Windows or the AppImage on Linux" OFF)

if(BUILD_INSTALLER AND NOT WIN32 AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "BUILD_INSTALLER is only supported on Windows and Linux.")
endif()

if(BUILD_INSTALLER AND WIN32)
    if (PROJECT_IS_TOP_LEVEL)
        set(CMAKE_INSTALL_PREFIX "${CMAKE_BINARY_DIR}/installer_layout")

        set(COMPANY_NAME "Glacier Modding")
        set(CONTACT_INFO "dannybierek@gmail.com")
        set(WIX_UPGRADE_CODE "65a9e019-b66c-40f3-8ee0-f9d3d31c2554")
        set(WIX_LICENSE_FILE "${CMAKE_SOURCE_DIR}/License.rtf")
        set(WIX_PRODUCT_ICON "${CMAKE_SOURCE_DIR}/src/resource/NavKitLogo.ico")
        find_program(WIX_HEAT_EXECUTABLE heat.exe
                HINTS
                "C:/Program Files/WiX Toolset v6.0/bin/x64"
                "$ENV{WIX}/bin/x64"
                REQUIRED
        )
        find_program(WIX_EXECUTABLE wix.exe
                HINTS
                "C:/Program Files/WiX Toolset v6.0/bin"
                "$ENV{WIX}/bin"
                REQUIRED
        )

        message(STATUS "Using WiX Heat: ${WIX_HEAT_EXECUTABLE}")
        message(STATUS "Using WiX Build: ${WIX_EXECUTABLE}")

            install(TARGETS NavKit
                    RUNTIME DESTINATION .
            )
            set(WIX_BULK_TOOL 0)
            set(INSTALLER_TOOL_TARGETS)
            if (TARGET NavKitBulkGenerationTool)
                install(TARGETS NavKitBulkGenerationTool
                        RUNTIME DESTINATION .
                )
                set(WIX_BULK_TOOL 1)
                list(APPEND INSTALLER_TOOL_TARGETS NavKitBulkGenerationTool)
            endif ()
            install(FILES
                    $<TARGET_FILE:navkit-rpkg-lib>
                    DESTINATION .
            )
            install(FILES ${THIRD_PARTY_DLL_PATHS}
                    DESTINATION .
            )

        install(FILES ${RUNTIME_FILE_DEPENDENCIES}
                DESTINATION .
        )
        install(DIRECTORY "${FFDEC_RUNTIME_DIR}/"
                DESTINATION "ffdec"
        )
        install(DIRECTORY "${ALOCGEN_RUNTIME_DIR}/"
                DESTINATION "alocgen"
        )
        set(HARVESTED_COMPONENTS_FILE "${CMAKE_CURRENT_BINARY_DIR}/HarvestedComponents.wxs")
        add_custom_command(
                OUTPUT ${HARVESTED_COMPONENTS_FILE}
                COMMAND ${CMAKE_COMMAND} --install ${CMAKE_BINARY_DIR} --config $<CONFIG>
                COMMAND ${WIX_HEAT_EXECUTABLE} dir "${CMAKE_BINARY_DIR}/installer_layout"
                -ag -srd -sreg -cg NavKit_Components -dr INSTALLFOLDER
                -t "${CMAKE_SOURCE_DIR}/wix/heat_exclude_navkit.xslt"
                -o ${HARVESTED_COMPONENTS_FILE}
                DEPENDS NavKit ${INSTALLER_TOOL_TARGETS} ${THIRD_PARTY_DLL_PATHS} ${RUNTIME_FILE_DEPENDENCIES}
                        $<TARGET_FILE:navkit-rpkg-lib>
                        "${CMAKE_BINARY_DIR}/cmake_install.cmake"
                        "${CMAKE_SOURCE_DIR}/wix/heat_exclude_navkit.xslt"
                VERBATIM
                COMMENT "Harvesting staged files with WiX heat.exe..."
        )
        add_custom_target(HarvestWixComponents DEPENDS ${HARVESTED_COMPONENTS_FILE})

        set(WIX_INSTALLER_NAME "NavKit.msi")
        add_custom_command(
                OUTPUT "${CMAKE_BINARY_DIR}/${WIX_INSTALLER_NAME}"
                COMMAND ${WIX_EXECUTABLE} build
                -ext WixToolset.UI.wixext
                -ext WixToolset.Util.wixext
                -b "${CMAKE_BINARY_DIR}/installer_layout"
                -d "ProductName=${PROJECT_NAME}"
                -d "ProductVersion=${PROJECT_VERSION}"
                -d "ProductManufacturer=${COMPANY_NAME}"
                -d "ProductContact=${CONTACT_INFO}"
                -d "UpgradeCode=${WIX_UPGRADE_CODE}"
                -d "LicenseFile=${WIX_LICENSE_FILE}"
                -d "ProductIcon=${WIX_PRODUCT_ICON}"
                -d "LayoutDir=${CMAKE_BINARY_DIR}/installer_layout"
                -d "InstallScope=perUser"
                -d "PerUserInstall=1"
                -d "BulkTool=${WIX_BULK_TOOL}"
                -o "${CMAKE_BINARY_DIR}/${WIX_INSTALLER_NAME}"
                "${CMAKE_SOURCE_DIR}/wix/Package.wxs"
                "${HARVESTED_COMPONENTS_FILE}"
                DEPENDS HarvestWixComponents "${HARVESTED_COMPONENTS_FILE}"
                        "${CMAKE_SOURCE_DIR}/wix/Package.wxs"
                        "${WIX_LICENSE_FILE}" "${WIX_PRODUCT_ICON}"
                VERBATIM
                COMMENT "Building installer from staged files..."
        )
        # Installer profiles also produce the MSI when CLion builds ALL_BUILD.
        add_custom_target(installer ALL DEPENDS "${CMAKE_BINARY_DIR}/${WIX_INSTALLER_NAME}")
    endif()
endif()

if(BUILD_INSTALLER AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND PROJECT_IS_TOP_LEVEL)
    find_program(LINUXDEPLOY_EXECUTABLE NAMES linuxdeploy linuxdeploy-x86_64.AppImage
            HINTS "$ENV{LINUXDEPLOY_DIR}"
            REQUIRED
    )
    message(STATUS "Using linuxdeploy: ${LINUXDEPLOY_EXECUTABLE}")

    set(APPIMAGE_DIR "${CMAKE_BINARY_DIR}/AppDir")
    set(APPIMAGE_NAME "NavKit-linux-x86_64.AppImage")
    set(APPIMAGE_DESKTOP_FILE "${CMAKE_SOURCE_DIR}/appimage/NavKit.desktop")
    set(APPIMAGE_ICON_FILE "${CMAKE_SOURCE_DIR}/src/resource/NavKitLogo.png")
    add_custom_command(
            OUTPUT "${CMAKE_BINARY_DIR}/${APPIMAGE_NAME}"
            COMMAND ${CMAKE_COMMAND} -E rm -rf "${APPIMAGE_DIR}"
            COMMAND ${CMAKE_COMMAND} --install "${CMAKE_BINARY_DIR}" --prefix "${APPIMAGE_DIR}/usr" --config $<CONFIG>
            # APPIMAGE_EXTRACT_AND_RUN lets linuxdeploy run without FUSE, e.g. on CI runners
            COMMAND ${CMAKE_COMMAND} -E env APPIMAGE_EXTRACT_AND_RUN=1 "LDAI_OUTPUT=${APPIMAGE_NAME}"
                    "${LINUXDEPLOY_EXECUTABLE}"
                    --appdir "${APPIMAGE_DIR}"
                    --executable "${APPIMAGE_DIR}/usr/bin/NavKit"
                    --desktop-file "${APPIMAGE_DESKTOP_FILE}"
                    --icon-file "${APPIMAGE_ICON_FILE}"
                    --output appimage
            WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
            DEPENDS NavKit navkit-rpkg-lib ${RUNTIME_FILE_DEPENDENCIES}
                    "${CMAKE_BINARY_DIR}/cmake_install.cmake" "${APPIMAGE_DESKTOP_FILE}" "${APPIMAGE_ICON_FILE}"
            VERBATIM
            COMMENT "Building AppImage from staged files with linuxdeploy..."
    )
    add_custom_target(installer ALL DEPENDS "${CMAKE_BINARY_DIR}/${APPIMAGE_NAME}")
endif()
