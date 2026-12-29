configure_file("${NavKit_SOURCE_DIR}/include/NavKit/NavKitConfig.h.in" "${NavKit_SOURCE_DIR}/include/NavKit/NavKitConfig.h")
configure_file("${NavKit_SOURCE_DIR}/include/NavKit/NavKitConfig.h.in" "${NavKit_BINARY_DIR}/NavKit/NavKitConfig.h")
set(MODEL_SOURCES
        model/ReasoningGrid.cpp
        model/VisionData.cpp
        model/Json.cpp
        model/Nmsh.cpp
        model/VoxelSpace.cpp
        model/GlbMesh.cpp
        model/TriangleChunkTree.cpp
        model/InputGeometry.cpp
        model/SceneGeometry.cpp
)
set(NAVWEAKNESS_SOURCES
        extern/NavWeakness/NavPower.cpp
        extern/NavWeakness/NavWeakness.cpp
)
set(MODULE_SOURCES
        module/AbsolutionMission.cpp
        module/Airg.cpp
        module/BrickExport.cpp
        module/Crmd.cpp
        module/GameConnection.cpp
        module/Gfxf.cpp
        module/BrickModExport.cpp
        module/CampaignPictures.cpp
        module/Grid.cpp
        module/Gui.cpp
        module/HelpViewer.cpp
        module/InputHandler.cpp
        module/Logger.cpp
        module/Menu.cpp
        module/NavKitSettings.cpp
        module/Navp.cpp
        module/PersistedSettings.cpp
        module/Project.cpp
        module/RecentFiles.cpp
        module/ProjectSettings.cpp
        module/Renderer.cpp
        module/Rpkg.cpp
        module/Scda.cpp
        module/Scene.cpp
        module/SceneExtract.cpp
        module/SceneMesh.cpp
        module/SceneMeshSource.cpp
        module/OfflineScene.cpp
        module/Voxl.cpp
        module/WxApplication.cpp
)
set(RENDER_SOURCES
        render/CoreProfileDraw.cpp
        render/Mesh.cpp
        render/Model.cpp
        render/Shader.cpp
        render/ShadowMaps.cpp
        render/TextRenderer.cpp
        render/stb_image_impl.cpp
)
set(UTIL_SOURCES
        util/AbsolutionCollision.cpp
        util/AbsolutionLevel.cpp
        util/AbsolutionMaterials.cpp
        util/AbsolutionPrim.cpp
        util/AbsolutionResources.cpp
        util/AbsolutionTexture.cpp
        util/BridgeJoiner.cpp
        util/CommandRunner.cpp
        util/CrowdMapBuilder.cpp
        util/ErrorHandler.cpp
        util/FileUtil.cpp
        util/FilteredListPicker.cpp
        util/FirstLightMaterials.cpp
        util/GlacierActs.cpp
        util/GlacierBrick.cpp
        util/GlacierCampaign.cpp
        util/GlacierLighting.cpp
        util/GlacierMap.cpp
        util/OutfitBricks.cpp
        util/GlacierCollision.cpp
        util/GlacierMaterial.cpp
        util/GlacierPrim.cpp
        util/GlacierTexture.cpp
        util/RpkgFile.cpp
        util/TemplateResolver.cpp
        util/GfxMapAlignment.cpp
        util/GfxMapLayerSwf.cpp
        util/GfxMapStyle.cpp
        util/GfxMapSvg.cpp
        util/GridGenerator.cpp
        util/HitmanResources.cpp
        util/Math.cpp
        util/NavpDetour.cpp
        util/NavMeshTriangles.cpp
        util/Pathfinding.cpp
        util/ScatterData.cpp
        util/SceneGeometryAssembly.cpp
        util/SceneLighting.cpp
        util/ShadowViews.cpp
        util/TerrainData.cpp
        util/UpdateChecker.cpp
)
add_library(NavKitLib STATIC
        adapter/RecastAdapter.cpp
        adapter/RecastNavKitTileMesh.cpp
        extern/easywsclient/easywsclient.cpp
        extern/QuickDigest/quickdigest5.cpp
        ${NAVWEAKNESS_SOURCES}
        ${MODEL_SOURCES}
        ${MODULE_SOURCES}
        ${RENDER_SOURCES}
        ${UTIL_SOURCES}
)
target_compile_definitions(NavKitLib PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)

if (APPLE)
    # Silence platform deprecation notices for OpenGL calls exposed by system headers.
    target_compile_definitions(NavKitLib PUBLIC GL_SILENCE_DEPRECATION)
endif ()

set_property(TARGET NavKitLib PROPERTY CXX_STANDARD 20)

include("${CMAKE_CURRENT_LIST_DIR}/navkit-rpkg-lib.cmake")

if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0)
    # vcpkg's static wx ends its GTK link list with brotlidec but omits brotlicommon
    set_property(TARGET wx::wxbase APPEND PROPERTY INTERFACE_LINK_LIBRARIES "$<TARGET_FILE:unofficial::brotli::brotlicommon>")
    target_link_libraries(NavKitLib PUBLIC PkgConfig::GTK3)
    target_sources(NavKitLib PRIVATE util/GtkIntegration.cpp)
endif ()
target_include_directories(NavKitLib
        PUBLIC
        "${PROJECT_BINARY_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/extern"
        SYSTEM
        ${OPENGL_INCLUDE_DIR}
        ${SIMPLEINI_INCLUDE_DIRS}
)
target_link_libraries(NavKitLib PUBLIC
        GLEW::GLEW
        navkit-rpkg-lib
        OpenGL::GL
        RecastNavigation::Detour
        RecastNavigation::DetourCrowd
        RecastNavigation::DetourTileCache
        RecastNavigation::Recast
        SDL2::SDL2
        SDL2::SDL2main
        assimp::assimp
        cpptrace::cpptrace
        glm::glm
        httplib::httplib
        NanoSVG::nanosvg
        NanoSVG::nanosvgrast
        nfd::nfd
        OpenSSL::Crypto
        pugixml::pugixml
        simdjson::simdjson
        simpleini
        wx::core
        wx::gl
        wx::html
        wx::base
)

# The help books: each folder in resource/help is zipped into a .htb file that wxHtmlHelpController opens.
set(NAVKIT_HELP_BOOKS
        "NavKit|NavKit"
        "BulkGeneration|NavKitBulkGeneration"
)
set(NAVKIT_HELP_FILES)
foreach(book ${NAVKIT_HELP_BOOKS})
    string(REPLACE "|" ";" book "${book}")
    list(GET book 0 bookSource)
    list(GET book 1 bookName)
    set(bookDirectory "${CMAKE_CURRENT_SOURCE_DIR}/resource/help/${bookSource}")
    file(GLOB bookFiles RELATIVE "${bookDirectory}" CONFIGURE_DEPENDS "${bookDirectory}/*")
    list(SORT bookFiles)
    list(TRANSFORM bookFiles PREPEND "${bookDirectory}/" OUTPUT_VARIABLE bookFilePaths)
    set(bookFile "${PROJECT_BINARY_DIR}/help/${bookName}.htb")
    add_custom_command(
            OUTPUT "${bookFile}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${PROJECT_BINARY_DIR}/help"
            COMMAND ${CMAKE_COMMAND} -E tar cf "${bookFile}" --format=zip ${bookFiles}
            WORKING_DIRECTORY "${bookDirectory}"
            DEPENDS ${bookFilePaths}
            COMMENT "Packing help book ${bookName}.htb..."
            VERBATIM
    )
    list(APPEND NAVKIT_HELP_FILES "${bookFile}")
endforeach()
add_custom_target(navkit-help DEPENDS ${NAVKIT_HELP_FILES})
set(NAVKIT_HELP_FILES ${NAVKIT_HELP_FILES} PARENT_SCOPE)

add_executable(NavKit
        NavKit.cpp
)
add_dependencies(NavKit navkit-help)
if (WIN32)
    target_sources(NavKit PRIVATE NavKit.rc)
elseif (APPLE)
    add_executable(NavKitUpdater MacUpdater.cpp)
    target_link_libraries(NavKitUpdater PRIVATE wx::core wx::base)

    set(NAVKIT_BUNDLE_RESOURCES
            "${CMAKE_CURRENT_SOURCE_DIR}/resource/DroidSans.ttf"
            "${CMAKE_CURRENT_SOURCE_DIR}/resource/Glacier2Glb.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/resource/AbsolutionAnimations.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/resource/GfxMap.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/resource/gfx_map_styles.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/resource/hash_list_filtered.txt"
            "${CMAKE_CURRENT_SOURCE_DIR}/resource/res.blend"
            "${CMAKE_CURRENT_SOURCE_DIR}/resource/map_template.gfx"
            "${CMAKE_CURRENT_SOURCE_DIR}/resource/vertex.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/resource/fragment.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/resource/shadow_vertex.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/resource/shadow_fragment.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/resource/tile.bmp"
            "${CMAKE_CURRENT_SOURCE_DIR}/resource/NavKitLogo.png"
            ${NAVKIT_HELP_FILES}
    )
    set_source_files_properties(
            ${NAVKIT_BUNDLE_RESOURCES}
            resource/NavKitLogo.icns
            PROPERTIES MACOSX_PACKAGE_LOCATION Resources
    )
    target_sources(NavKit PRIVATE ${NAVKIT_BUNDLE_RESOURCES} resource/NavKitLogo.icns)
    set_target_properties(NavKit PROPERTIES
            MACOSX_BUNDLE TRUE
            MACOSX_BUNDLE_ICON_FILE NavKitLogo.icns
            MACOSX_BUNDLE_BUNDLE_NAME NavKit
            MACOSX_BUNDLE_GUI_IDENTIFIER org.glaciermodding.navkit
            MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
            BUILD_RPATH_USE_ORIGIN TRUE
            INSTALL_RPATH "@executable_path/../Frameworks"
    )
endif ()
target_compile_definitions(NavKit PRIVATE NOMINMAX)
target_link_libraries(NavKit PRIVATE NavKitLib NavKitBulk)
set(RUNTIME_TARGET_DEPENDENCIES
        navkit-rpkg-lib
)
set(RUNTIME_TARGET_DEPENDENCIES ${RUNTIME_TARGET_DEPENDENCIES} PARENT_SCOPE)

set(RUNTIME_FILE_DEPENDENCIES
        "${NavKit_SOURCE_DIR}/src/resource/DroidSans.ttf"
        "${NavKit_SOURCE_DIR}/src/resource/NavKit.ini"
        "${NavKit_SOURCE_DIR}/src/resource/Glacier2Glb.py"
        "${NavKit_SOURCE_DIR}/src/resource/AbsolutionAnimations.py"
        "${NavKit_SOURCE_DIR}/src/resource/GfxMap.py"
        "${NavKit_SOURCE_DIR}/src/resource/gfx_map_styles.json"
        "${NavKit_SOURCE_DIR}/src/resource/hash_list_filtered.txt"
        "${NavKit_SOURCE_DIR}/src/resource/res.blend"
        "${NavKit_SOURCE_DIR}/src/resource/map_template.gfx"
        "${NavKit_SOURCE_DIR}/src/resource/vertex.glsl"
        "${NavKit_SOURCE_DIR}/src/resource/fragment.glsl"
        "${NavKit_SOURCE_DIR}/src/resource/shadow_vertex.glsl"
        "${NavKit_SOURCE_DIR}/src/resource/shadow_fragment.glsl"
        "${NavKit_SOURCE_DIR}/src/resource/tile.bmp"
        "${NavKit_SOURCE_DIR}/src/resource/NavKitLogo.png"
        ${NAVKIT_HELP_FILES}
)
set(RUNTIME_FILE_DEPENDENCIES ${RUNTIME_FILE_DEPENDENCIES} PARENT_SCOPE)

set(STAGED_DLL_PATHS "")
if (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    foreach(dep ${RUNTIME_TARGET_DEPENDENCIES})
        list(APPEND STAGED_DLL_PATHS "$<TARGET_FILE:${dep}>")
    endforeach()
endif ()
set(STAGED_DLL_PATHS ${STAGED_DLL_PATHS} PARENT_SCOPE)

if (WIN32)
    add_executable(updater
            WIN32
            updater.cpp
    )
    target_link_libraries(updater PRIVATE wx::core wx::base)

    set(RUNTIME_FILE_DEPENDENCIES ${RUNTIME_FILE_DEPENDENCIES}
            "$<TARGET_FILE:updater>"
            PARENT_SCOPE
    )
    add_dependencies(NavKit updater)
endif ()
if (NOT APPLE)
    add_custom_command(TARGET NavKit POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:NavKit>
            ${STAGED_DLL_PATHS}
            ${RUNTIME_FILE_DEPENDENCIES}
            $<TARGET_FILE_DIR:NavKit>
            COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${FFDEC_RUNTIME_DIR}"
            "$<TARGET_FILE_DIR:NavKit>/ffdec"
            COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${ALOCGEN_RUNTIME_DIR}"
            "$<TARGET_FILE_DIR:NavKit>/alocgen"
            COMMENT "Copying runtime files to build output directory..."
            VERBATIM
    )
else ()
    add_custom_command(TARGET NavKit POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${FFDEC_RUNTIME_DIR}"
            "$<TARGET_BUNDLE_DIR:NavKit>/Contents/Resources/ffdec"
            COMMENT "Copying FFDec to the application bundle..."
            VERBATIM
    )
endif ()

if (WIN32)
    set_target_properties(NavKit PROPERTIES WIN32_EXECUTABLE TRUE)
elseif (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_target_properties(NavKit PROPERTIES
            BUILD_RPATH "$ORIGIN"
            INSTALL_RPATH "$ORIGIN"
    )
    install(TARGETS NavKit RUNTIME DESTINATION bin)
    install(FILES $<TARGET_FILE:navkit-rpkg-lib> DESTINATION bin)
    install(FILES ${RUNTIME_FILE_DEPENDENCIES} DESTINATION bin)
    install(DIRECTORY "${ALOCGEN_RUNTIME_DIR}/" DESTINATION bin/alocgen)
    install(DIRECTORY "${FFDEC_RUNTIME_DIR}/" DESTINATION bin/ffdec USE_SOURCE_PERMISSIONS)
elseif (APPLE)
    install(TARGETS NavKit BUNDLE DESTINATION .)
    install(DIRECTORY "${FFDEC_RUNTIME_DIR}/"
            DESTINATION "NavKit.app/Contents/Resources/ffdec"
    )
    install(TARGETS NavKitUpdater RUNTIME DESTINATION "NavKit.app/Contents/MacOS")

    set(NAVKIT_BUNDLE_SEARCH_DIRS)
    foreach(prefix IN LISTS CMAKE_PREFIX_PATH)
        list(APPEND NAVKIT_BUNDLE_SEARCH_DIRS "${prefix}/lib" "${prefix}/bin" "${prefix}/Frameworks")
    endforeach()
    if (VCPKG_INSTALLED_DIR AND VCPKG_TARGET_TRIPLET)
        list(APPEND NAVKIT_BUNDLE_SEARCH_DIRS
                "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib"
                "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin"
                "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/Frameworks"
        )
    endif()
    list(APPEND NAVKIT_BUNDLE_SEARCH_DIRS
            "${NAVKIT_RPKG_LIB_DIR}/$<CONFIG>"
    )
    list(REMOVE_DUPLICATES NAVKIT_BUNDLE_SEARCH_DIRS)
    install(CODE "
        include(BundleUtilities)
        fixup_bundle(
            \"\${CMAKE_INSTALL_PREFIX}/NavKit.app/Contents/MacOS/NavKit\"
            \"\"
            \"${NAVKIT_BUNDLE_SEARCH_DIRS}\"
        )
        execute_process(
            COMMAND codesign --force --deep --sign - \"\${CMAKE_INSTALL_PREFIX}/NavKit.app\"
            COMMAND_ERROR_IS_FATAL ANY
        )
    ")
endif ()

set_property(TARGET NavKit PROPERTY CXX_STANDARD 20)
#add_definitions(-DDT_POLYREF64) # TODO: Add Recast Detour 64 bit support
# Bulk generation: generating NavKit files for many vanilla missions, shared by the NavKit Bulk Generation Tool and the
# NavKit Demo Mod generator
add_library(NavKitBulk STATIC
        bulk/BulkGenerator.cpp
        bulk/LivePipeline.cpp
        bulk/MissionList.cpp
        bulk/ModResources.cpp
        bulk/BulkToolMenu.cpp
)
target_link_libraries(NavKitBulk PUBLIC
        NavKitLib
)
set_property(TARGET NavKitBulk PROPERTY CXX_STANDARD 20)

if (WIN32)
    add_executable(NavKitBulkGenerationTool WIN32
            bulk/BulkGenerationTool.cpp
            NavKit.rc
    )
    target_link_libraries(NavKitBulkGenerationTool PRIVATE NavKitBulk)
    add_dependencies(NavKitBulkGenerationTool navkit-help)
    set_property(TARGET NavKitBulkGenerationTool PROPERTY CXX_STANDARD 20)
    # The tool reads NavKit's resources (Glacier2Glb.py, hash_list_filtered.txt, res.blend) and settings from its folder.
    add_custom_command(TARGET NavKitBulkGenerationTool POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${STAGED_DLL_PATHS}
            ${RUNTIME_FILE_DEPENDENCIES}
            $<TARGET_FILE_DIR:NavKitBulkGenerationTool>
            COMMENT "Copying runtime files for NavKitBulkGenerationTool..."
            VERBATIM
    )
endif ()
