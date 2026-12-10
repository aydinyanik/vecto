# GAME-004: Game Character export v0 (docs/features/game-character-export.md).
# The marking command belongs to the application layer like the Character Definition
# commands; the exporter (plan, atlas, writer) is an output adapter above it, like Lottie.
target_sources(vecto_application PRIVATE src/application/game_character_editor.cpp)
target_sources(vecto_application PRIVATE src/application/game_character_skins_editor.cpp)  # GAME-032

if(TARGET vecto_output AND TARGET vecto::image_io)
  add_library(vecto_game_character STATIC
    src/application/game_character_snapshot.cpp
    src/application/game_character_plan.cpp
    src/application/game_character_report.cpp
    src/application/game_character_atlas.cpp
    src/application/game_character_mesh.cpp
    src/application/game_character_sequence.cpp
    src/application/game_character_live_mesh.cpp
    src/application/game_character_corrections.cpp
    src/application/game_character_fit_weights.cpp
    src/application/game_character_fit_drivers.cpp
    src/application/game_character_corrections_write.cpp
    src/application/game_character_in_front.cpp
    src/application/game_character_pack.cpp
    src/application/game_character_writer.cpp
    src/application/game_character_events.cpp
    src/application/game_character_conformance.cpp
    src/application/game_character_constraints.cpp
    src/application/game_character_controls.cpp
    src/application/game_character_controls_writer.cpp
    src/application/game_character_path_follow.cpp)
  target_sources(vecto_game_character PRIVATE src/application/game_character_secondary_motion.cpp)  # GAME-021
  target_sources(vecto_game_character PRIVATE src/application/game_character_curve_follow.cpp)  # GAME-014
  target_sources(vecto_game_character PRIVATE src/application/game_character_delta_mush.cpp)  # GAME-014
  target_sources(vecto_game_character PRIVATE src/application/game_character_classify.cpp)  # GAME-040
  target_sources(vecto_game_character PRIVATE src/application/game_character_bake.cpp)  # GAME-040
  target_sources(vecto_game_character PRIVATE src/application/game_character_pages.cpp)  # GAME-044
  target_sources(vecto_game_character PRIVATE src/application/game_character_shared_atlas.cpp)  # GAME-044
  target_sources(vecto_game_character PRIVATE src/application/game_character_skins_export.cpp)  # GAME-032
  target_sources(vecto_game_character PRIVATE src/application/game_character_clips.cpp)  # GAME-034
  target_sources(vecto_game_character PRIVATE src/application/game_character_draw_order.cpp)  # GAME-035
  target_sources(vecto_game_character PRIVATE src/application/game_character_preview.cpp)  # GAME-041
  # GAME-007: the binary output and the conformance check use the runtime core and tool library.
  target_link_libraries(vecto_game_character PUBLIC vecto_output vecto_runtime_tools PRIVATE vecto::image_io)
  target_compile_features(vecto_game_character PUBLIC cxx_std_20)
  target_compile_definitions(vecto_game_character PRIVATE VECTO_GAME_EXPORTER_VERSION="${PROJECT_VERSION}")
  if(MSVC)
    target_compile_options(vecto_game_character PRIVATE /EHsc /W4)
    set_property(TARGET vecto_game_character PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
  endif()
endif()

# The tests need cmake/tests/helpers.cmake, which the root file includes after this one.
if(BUILD_TESTING)
  cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL include "${CMAKE_SOURCE_DIR}/cmake/tests/game_character.cmake")
endif()
