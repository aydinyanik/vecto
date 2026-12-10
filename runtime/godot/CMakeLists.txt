# Vecto Character: the Godot 4 GDExtension of the Vecto game runtime.
#
# Standalone project (configure this directory as the top level). godot-cpp is the only
# dependency; it is fetched from the official repository at a pinned commit at
# configure time and never vendored.
#
#   cmake -S runtime/godot -B <build> -G Ninja -DCMAKE_BUILD_TYPE=Release
#         -DGODOTCPP_TARGET=template_debug|template_release
#
# The build tree holds a complete addon at <build>/addons/vecto_character/ (the
# .gdextension file, icons and this configuration's library under bin/).
cmake_minimum_required(VERSION 3.24)

# Emscripten has no shared libraries in CMake's model; Godot loads web extensions as
# side modules. This hook runs right after project() (see cmake/web_side_module.cmake).
set(CMAKE_PROJECT_vecto_character_godot_INCLUDE "${CMAKE_CURRENT_LIST_DIR}/cmake/web_side_module.cmake")

project(vecto_character_godot VERSION 0.1.0 LANGUAGES CXX)

# --- godot-cpp ---------------------------------------------------------------------
# 10.0.0-stable (independently versioned since 10; targets Godot 4.3 or later).
set(VECTO_GODOT_CPP_REPOSITORY "https://github.com/godotengine/godot-cpp.git")
set(VECTO_GODOT_CPP_COMMIT "507ed9d840c01a3c5b2a39af8bb4000bfac30bf5")

# Decision D4: the extension API of Godot 4.4 is the minimum; it loads in 4.4 and newer.
set(GODOTCPP_API_VERSION "4.4" CACHE STRING "Godot extension API version to build against")
set(GODOTCPP_TARGET "template_debug" CACHE STRING "template_debug or template_release")
# Expose godot-cpp headers as system headers so the extension's own sources can use
# strict warnings without inheriting warnings from godot-cpp's headers.
set(GODOTCPP_SYSTEM_HEADERS ON CACHE BOOL "Expose godot-cpp headers as SYSTEM")

include(FetchContent)
FetchContent_Declare(
    godot_cpp
    GIT_REPOSITORY "${VECTO_GODOT_CPP_REPOSITORY}"
    GIT_TAG "${VECTO_GODOT_CPP_COMMIT}"
)
FetchContent_MakeAvailable(godot_cpp)

# The threaded web build links with shared memory, which needs every object compiled with
# atomics. godot-cpp passes the flag only to targets that link it, so set it here for the
# runtime libraries added below as well.
if(EMSCRIPTEN AND GODOTCPP_THREADS)
    add_compile_options(-pthread)
endif()

# --- runtime core and tool library -------------------------------------------------
# The extension poses characters with vecto_runtime_core. The JSON form (.vchar.json)
# is read with vecto_runtime_tools, the same reader `vchar` uses. JSON is a debugging
# form, so it is compiled in on the Windows and Linux editors only. macOS stays without
# it for now: the tool library's std::from_chars for floats needs macOS 13.3, above
# Godot 4.4's deployment target of 10.13.
if(WIN32 OR (CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    set(VECTO_GODOT_JSON_DEFAULT ON)
else()
    set(VECTO_GODOT_JSON_DEFAULT OFF)
endif()
option(VECTO_GODOT_JSON "Read .vchar.json characters (links vecto_runtime_tools)" ${VECTO_GODOT_JSON_DEFAULT})

set(VECTO_RUNTIME_DIR "${CMAKE_CURRENT_LIST_DIR}/..")
# GAME-011: the shared Mesh solver, which vecto_runtime_core links for Live Mesh, on every
# platform; its standalone tests are not part of the extension build.
if(NOT TARGET vecto_runtime_solver)
    set(VECTO_RUNTIME_SOLVER_TESTS OFF)
    add_subdirectory("${VECTO_RUNTIME_DIR}/solver" "${PROJECT_BINARY_DIR}/runtime/solver" EXCLUDE_FROM_ALL)
endif()
if(NOT TARGET vecto_runtime_core)
    add_subdirectory("${VECTO_RUNTIME_DIR}/core" "${PROJECT_BINARY_DIR}/runtime/core" EXCLUDE_FROM_ALL)
endif()
if(VECTO_GODOT_JSON AND NOT TARGET vecto_runtime_tools)
    add_subdirectory("${VECTO_RUNTIME_DIR}/tools" "${PROJECT_BINARY_DIR}/runtime/tools" EXCLUDE_FROM_ALL)
endif()
# The static libraries end up inside a shared library.
set_property(TARGET vecto_runtime_core PROPERTY POSITION_INDEPENDENT_CODE ON)
set_property(TARGET vecto_runtime_solver PROPERTY POSITION_INDEPENDENT_CODE ON)  # GAME-011
if(VECTO_GODOT_JSON)
    set_property(TARGET vecto_runtime_tools PROPERTY POSITION_INDEPENDENT_CODE ON)
endif()

# --- extension library -----------------------------------------------------------
# iOS links extensions statically into the exported game (shipped as xcframeworks).
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    add_library(vecto_character STATIC)
else()
    add_library(vecto_character SHARED)
endif()

target_sources(
    vecto_character
    PRIVATE
        src/character_mesh.cpp
        src/character_mesh.hpp
        src/import_plugin.cpp
        src/import_plugin.hpp
        src/json_loader.cpp
        src/json_loader.hpp
        src/mesh_render.cpp
        src/mesh_render.hpp
        src/mesh_order_render.cpp
        src/vecto_character_order.cpp
        src/register_types.cpp
        src/sequence_render.cpp
        src/sequence_render.hpp
        src/vecto_character.cpp
        src/vecto_character.hpp
    src/vecto_character_targets.cpp
    src/vecto_character_secondary.cpp  # GAME-021
        src/vecto_character_controls.cpp
        src/vecto_character_mixer.cpp
        src/vecto_character_events.cpp
        src/vecto_character_data.cpp
        src/vecto_character_data.hpp
        src/animation_library.cpp
        src/animation_library.hpp
        src/driven_layers.cpp
        src/driven_layers.hpp
        src/vecto_character_driven.cpp
        src/vecto_character_deformation.cpp
        src/vecto_character_queries.cpp  # GAME-052
        src/vecto_character_bones.cpp  # GAME-052
        src/vecto_character_lod.cpp  # GAME-052
        src/mesh_render_lod.cpp  # GAME-052
        src/vecto_character_atlas.cpp  # GAME-044
        src/vecto_character_skins.cpp  # GAME-032
        src/clip_render.cpp  # GAME-034
        src/clip_render.hpp  # GAME-034
        src/vecto_character_points.cpp  # GAME-034
        src/vecto_bone_follower.cpp  # GAME-034
        src/vecto_bone_follower.hpp  # GAME-034
        src/draw_order_render.cpp  # GAME-035
        src/draw_order_render.hpp  # GAME-035
        src/vecto_character_mix_table.cpp  # GAME-050
        src/vecto_character_player.cpp  # GAME-050
        src/vecto_character_preview.cpp  # GAME-050 (debug and editor libraries only)
        src/vecto_character_debug_draw.cpp  # GAME-050 (drawing in debug and editor libraries only)
)

target_link_libraries(vecto_character PRIVATE godot-cpp vecto_runtime_core)
if(VECTO_GODOT_JSON)
    target_link_libraries(vecto_character PRIVATE vecto_runtime_tools)
    target_compile_definitions(vecto_character PRIVATE VECTO_GODOT_JSON=1)
else()
    target_compile_definitions(vecto_character PRIVATE VECTO_GODOT_JSON=0)
endif()
target_compile_features(vecto_character PRIVATE cxx_std_20)

include("${CMAKE_CURRENT_LIST_DIR}/cmake/strict_flags.cmake")
vecto_godot_strict_flags(vecto_character)

# GAME-052: the class documentation the editor's help shows, compiled into debug and editor
# builds by godot-cpp's doc source generator (release templates have no editor help).
file(GLOB VECTO_GODOT_DOC_XML CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/doc_classes/*.xml")
if(VECTO_GODOT_DOC_XML AND GODOTCPP_TARGET MATCHES "editor|template_debug")
    # godot-cpp finds Python in its own directory scope; its generator command runs from here.
    find_package(Python3 3.4 REQUIRED)
    target_doc_sources(vecto_character "${VECTO_GODOT_DOC_XML}")
endif()

get_target_property(VECTO_GODOT_SUFFIX godot-cpp GODOTCPP_SUFFIX)
set(VECTO_ADDON_DIR "${PROJECT_BINARY_DIR}/addons/vecto_character")

set_target_properties(
    vecto_character
    PROPERTIES
        CXX_EXTENSIONS OFF
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        POSITION_INDEPENDENT_CODE ON
        PREFIX "lib"
        OUTPUT_NAME "vecto_character${VECTO_GODOT_SUFFIX}"
        # The generator expressions keep multi-config generators from adding a
        # per-configuration subdirectory.
        LIBRARY_OUTPUT_DIRECTORY "$<1:${VECTO_ADDON_DIR}/bin>"
        RUNTIME_OUTPUT_DIRECTORY "$<1:${VECTO_ADDON_DIR}/bin>"
        ARCHIVE_OUTPUT_DIRECTORY "$<1:${PROJECT_BINARY_DIR}/lib>"
        PDB_OUTPUT_DIRECTORY "$<1:${PROJECT_BINARY_DIR}/pdb>"
)

if(EMSCRIPTEN)
    set_target_properties(vecto_character PROPERTIES SUFFIX ".wasm")
endif()

# Complete the addon in the build tree: what ships besides the binaries.
add_custom_command(
    TARGET vecto_character
    POST_BUILD
    COMMAND
        "${CMAKE_COMMAND}" -E copy_if_different
        "${CMAKE_CURRENT_LIST_DIR}/addons/vecto_character/vecto_character.gdextension"
        "${VECTO_ADDON_DIR}/vecto_character.gdextension"
    COMMAND
        "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_CURRENT_LIST_DIR}/addons/vecto_character/icons"
        "${VECTO_ADDON_DIR}/icons"
    # GAME-052: the class documentation's source, for reading and for check_docs.gd.
    COMMAND
        "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_CURRENT_LIST_DIR}/doc_classes"
        "${VECTO_ADDON_DIR}/doc_classes"
    VERBATIM
)
