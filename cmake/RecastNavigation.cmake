# Builds Recast & Detour from the extern/recastnavigation submodule (NavKit's fork, branch "navkit"), following the
# upstream advice to add the library sources directly to the project. The targets use the same names as the
# recastnavigation CMake package, so they can be linked as RecastNavigation::<Library>.
set(RECASTNAVIGATION_DIR "${PROJECT_SOURCE_DIR}/extern/recastnavigation")
if (NOT EXISTS "${RECASTNAVIGATION_DIR}/Recast/Include/Recast.h")
    message(FATAL_ERROR "extern/recastnavigation is missing. Run: git submodule update --init --recursive")
endif ()

function(navkit_add_recast_library name)
    file(GLOB sources CONFIGURE_DEPENDS "${RECASTNAVIGATION_DIR}/${name}/Source/*.cpp")
    add_library(${name} STATIC ${sources})
    add_library(RecastNavigation::${name} ALIAS ${name})
    target_include_directories(${name} PUBLIC "${RECASTNAVIGATION_DIR}/${name}/Include")
    # Match upstream: Recast's own asserts are only enabled in debug builds.
    target_compile_definitions(${name} PUBLIC "$<$<NOT:$<CONFIG:Debug>>:RC_DISABLE_ASSERTS>")
    set_target_properties(${name} PROPERTIES FOLDER "extern/recastnavigation")
endfunction()

navkit_add_recast_library(Recast)
navkit_add_recast_library(Detour)
navkit_add_recast_library(DetourCrowd)
navkit_add_recast_library(DetourTileCache)

target_link_libraries(DetourCrowd PUBLIC Detour)
target_link_libraries(DetourTileCache PUBLIC Detour)
