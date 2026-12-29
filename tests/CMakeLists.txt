enable_testing()

add_executable(ReasoningGridTests
        reasoning_grid_tests.cpp
)
target_link_libraries(ReasoningGridTests PRIVATE
        NavKitLib
)
target_compile_definitions(ReasoningGridTests PRIVATE
        NAVKIT_REASONING_GRID_RESOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/resources"
)
add_test(NAME ReasoningGridTests
        COMMAND ReasoningGridTests "${CMAKE_CURRENT_SOURCE_DIR}/resources/intro.airg"
                "${CMAKE_CURRENT_SOURCE_DIR}/resources/intelcpudemo_official.airg"
)
set_tests_properties(ReasoningGridTests PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")

add_executable(NavKitTests
        tests.cpp
        domain_tests.cpp
        offline_tests.cpp
)
target_link_libraries(NavKitTests PRIVATE
        NavKitLib
)
if(MSVC)
    # A debug build of domain_tests.cpp has more sections than an object file otherwise holds.
    target_compile_options(NavKitTests PRIVATE /bigobj)
endif()

# The NavKit Bulk Generation Tool's logic that runs without HITMAN or Blender.
add_executable(BulkGenerationTests
        bulk_generation_tests.cpp
)
target_link_libraries(BulkGenerationTests PRIVATE
        NavKitBulk
)
set_property(TARGET BulkGenerationTests PROPERTY CXX_STANDARD 20)
target_compile_definitions(BulkGenerationTests PRIVATE
        NAVKIT_TEST_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
)

# The help books, the menus they document, and HelpViewer, which opens them. The books are copied beside the tests, as
# they are beside NavKit and the tool.
add_executable(HelpTests
        help_tests.cpp
)
target_link_libraries(HelpTests PRIVATE
        NavKitBulk
)
set_property(TARGET HelpTests PROPERTY CXX_STANDARD 20)
add_dependencies(HelpTests navkit-help)
add_custom_command(
        TARGET HelpTests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${NAVKIT_HELP_FILES}
        $<TARGET_FILE_DIR:HelpTests>
        COMMENT "Copying the help books for HelpTests..."
        VERBATIM
)

add_executable(GfxBuilderTests
        gfx_map_layer_tests.cpp
        ../src/util/GfxMapAlignment.cpp
        ../src/util/GfxMapLayerSwf.cpp
        ../src/util/GfxMapStyle.cpp
        ../src/util/GfxMapSvg.cpp
)
target_include_directories(GfxBuilderTests PRIVATE "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(GfxBuilderTests PRIVATE pugixml::pugixml glm::glm simdjson::simdjson NanoSVG::nanosvg
        NanoSVG::nanosvgrast)
target_compile_definitions(GfxBuilderTests PRIVATE
        NAVKIT_TEST_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
)
if (WIN32)
    set(PUGIXML_RUNTIME_PATH "${PROJECT_BINARY_DIR}/vcpkg_installed/${VCPKG_TARGET_TRIPLET}")
    add_custom_command(
            TARGET GfxBuilderTests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<IF:$<CONFIG:Debug>,${PUGIXML_RUNTIME_PATH}/debug/bin/pugixml.dll,${PUGIXML_RUNTIME_PATH}/bin/pugixml.dll>"
            "$<TARGET_FILE_DIR:GfxBuilderTests>"
            COMMENT "Copying runtime dependencies for GfxBuilderTests..."
            VERBATIM
    )
endif ()

option(NAVKIT_BUILD_INTEGRATION_TESTS "Build the manually run live game integration test" OFF)
option(NAVKIT_BUILD_OFFLINE_SCENE_TOOL "Build the prototype that reads a level's scene from a game's files" OFF)
if (NAVKIT_BUILD_OFFLINE_SCENE_TOOL)
    add_executable(NavKitOfflineScene
            offline_scene_tool.cpp
    )
    target_link_libraries(NavKitOfflineScene PRIVATE
            NavKitLib
    )
endif ()

option(NAVKIT_BUILD_DEMO_MOD_GENERATOR "Build the NavKit Demo Mod generator and its generate-demo-mod target" OFF)
if (NAVKIT_BUILD_INTEGRATION_TESTS)
    add_executable(NavKitIntegrationTests
            pipeline_tests.cpp
            brick_mod_checks.cpp
    )
    target_link_libraries(NavKitIntegrationTests PRIVATE
            NavKitBulk
    )
    target_compile_definitions(NavKitIntegrationTests PRIVATE
            NAVKIT_TEST_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
            NAVKIT_TEST_ALOCGEN_DIR="${ALOCGEN_RUNTIME_DIR}"
    )

    # The same end-to-end run for Hitman: Absolution: the scene, GLB, .blend and NMSH, and
    # the scene as a HITMAN 3 mod.
    add_executable(NavKitAbsolutionIntegrationTests
            absolution_pipeline_tests.cpp
            brick_mod_checks.cpp
    )
    target_link_libraries(NavKitAbsolutionIntegrationTests PRIVATE
            NavKitBulk
    )
    target_compile_definitions(NavKitAbsolutionIntegrationTests PRIVATE
            NAVKIT_TEST_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
            NAVKIT_TEST_ALOCGEN_DIR="${ALOCGEN_RUNTIME_DIR}"
    )
endif ()
if (NAVKIT_BUILD_DEMO_MOD_GENERATOR)
    set(NAVKIT_DEMO_MOD_DIR "" CACHE PATH
            "NavKitDemoMod folder to regenerate (default: <Hitman folder>/Simple Mod Framework/Mods/NavKitDemoMod)")
    set(NAVKIT_DEMO_MOD_ARGS "" CACHE STRING
            "Extra NavKitDemoModGenerator arguments for generate-demo-mod, such as --mission arrival;--smoketest;false")
    add_executable(NavKitDemoModGenerator
            demo_mod_generator.cpp
    )
    target_link_libraries(NavKitDemoModGenerator PRIVATE
            NavKitBulk
    )
    target_compile_definitions(NavKitDemoModGenerator PRIVATE
            NAVKIT_TEST_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
            NAVKIT_DEMO_MOD_DIR="${NAVKIT_DEMO_MOD_DIR}"
            NAVKIT_DEMO_MOD_WORK_DIR="${CMAKE_CURRENT_BINARY_DIR}/demo-mod-work"
    )
    # Builds the generator, then regenerates the demo mod: launches HITMAN for each mission, builds the NAVP, AIRG and
    # CRMDs, writes them into the mod, deploys it with SMF, verifies the deployed RPKGs and loads each mission.
    add_custom_target(generate-demo-mod
            COMMAND NavKitDemoModGenerator ${NAVKIT_DEMO_MOD_ARGS}
            DEPENDS NavKitDemoModGenerator
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
            COMMENT "Regenerating the NavKit Demo Mod"
            USES_TERMINAL
            VERBATIM
    )
endif ()

set(TEST_DLLS)
set(TEST_TARGETS NavKitTests ReasoningGridTests BulkGenerationTests HelpTests)
if (WIN32)
    set(TEST_DLLS
            ${THIRD_PARTY_DLL_PATHS}
            "$<TARGET_FILE:navkit-rpkg-lib>"
    )
endif ()
if (NAVKIT_BUILD_INTEGRATION_TESTS)
    list(APPEND TEST_TARGETS NavKitIntegrationTests NavKitAbsolutionIntegrationTests)
endif ()
if (NAVKIT_BUILD_OFFLINE_SCENE_TOOL)
    list(APPEND TEST_TARGETS NavKitOfflineScene)
endif ()
if (NAVKIT_BUILD_DEMO_MOD_GENERATOR)
    list(APPEND TEST_TARGETS NavKitDemoModGenerator)
endif ()
if (TEST_DLLS)
    foreach (TEST_TARGET ${TEST_TARGETS})
        add_custom_command(
                TARGET ${TEST_TARGET} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${TEST_DLLS}
                $<TARGET_FILE_DIR:${TEST_TARGET}>
                COMMENT "Copying runtime dependencies for ${TEST_TARGET}..."
                VERBATIM
        )
    endforeach ()
endif ()

add_test(NAME NavKitTests COMMAND NavKitTests)
set_tests_properties(NavKitTests PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")

add_test(NAME BulkGenerationTests COMMAND BulkGenerationTests)
set_tests_properties(BulkGenerationTests PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")

add_test(NAME HelpTests COMMAND HelpTests)
add_test(NAME HelpTestsDarkMode COMMAND HelpTests --dark-mode)

add_test(NAME GfxBuilderTests COMMAND GfxBuilderTests)
set_tests_properties(GfxBuilderTests PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")

add_executable(UpdaterTests updater_tests.cpp)
target_include_directories(UpdaterTests PRIVATE "${PROJECT_SOURCE_DIR}/include")
target_compile_definitions(UpdaterTests PRIVATE NAVKIT_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME UpdaterTests COMMAND UpdaterTests)
