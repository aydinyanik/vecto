# Window components that the UI tests use too. Each compiles once, into a static library
# that Vecto and those tests link, instead of being listed in each executable.

# vecto_add_desktop_component(<name> <sources>... [LIBS <libraries>...])
# Compiled like the Vecto window (-O2 in GCC Release builds, the renderer definitions, the
# desktop widgets), with the -O2 Qt precompiled header (cmake/precompiled_headers.cmake).
function(vecto_add_desktop_component name)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "LIBS")
  add_library(${name} STATIC ${arg_UNPARSED_ARGUMENTS})
  target_include_directories(${name} PUBLIC include src PRIVATE "${VECTO_SKIA_ROOT}")
  target_compile_features(${name} PUBLIC cxx_std_20)
  target_compile_definitions(${name} PRIVATE ${VECTO_SKIA_PLATFORM_DEFINITIONS} VECTO_PRODUCT_SCENE)
  target_link_libraries(${name} PUBLIC vecto_desktop_widgets ${arg_LIBS})
  target_compile_options(${name} PRIVATE "$<$<AND:$<CONFIG:Release>,$<COMPILE_LANG_AND_ID:CXX,GNU>>:-O2>")
  set_property(TARGET ${name} PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
  if(MSVC)
    target_compile_options(${name} PRIVATE /EHsc)
    target_compile_definitions(${name} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  endif()
  target_link_libraries(Vecto PRIVATE ${name})
endfunction()

# Font downloads, through the desktop widgets' HTTPS download (Qt Network on Linux, WinHTTP on Windows).
add_library(vecto_font_network STATIC src/ui/windows/font_manager_network_common.cpp)
target_link_libraries(vecto_font_network PUBLIC Qt6::Core PRIVATE vecto_desktop_widgets)
target_include_directories(vecto_font_network PUBLIC include src)
target_compile_features(vecto_font_network PUBLIC cxx_std_20)
target_compile_definitions(vecto_font_network PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _ITERATOR_DEBUG_LEVEL=0)
set_property(TARGET vecto_font_network PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
if(MSVC)
  target_compile_options(vecto_font_network PRIVATE /EHsc)
endif()
target_link_libraries(Vecto PRIVATE vecto_font_network)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  vecto_add_desktop_component(vecto_window_chrome src/ui/linux/window_background.cpp
    src/ui/linux/window_move.cpp LIBS X11::X11)
  # The window header and native canvas call back into the Linux window chrome.
  target_link_libraries(vecto_desktop_widgets PRIVATE vecto_window_chrome)
endif()
vecto_add_desktop_component(vecto_workspace_docks src/ui/windows/workspace_docks.cpp
  src/ui/windows/workspace_panel_drag.cpp)

if(TARGET vecto_image_io)
  # Path controls live in the shared inspector and use the same linked media worker as the desktop.
  set_source_files_properties(src/ui/windows/setup_path_controls.cpp PROPERTIES
    COMPILE_DEFINITIONS VECTO_LINKED_IMAGES SKIP_PRECOMPILE_HEADERS ON)
  target_link_libraries(vecto_desktop_widgets PUBLIC vecto_output_resources)
  # Linked media jobs and file thumbnails, built with linked images and video media like Vecto.
  vecto_add_desktop_component(vecto_linked_media_ui src/ui/windows/file_thumbnails.cpp
    LIBS vecto_output_resources vecto::image_io vecto_svg vecto::color vecto_file_browser)
  target_compile_definitions(vecto_linked_media_ui PRIVATE VECTO_LINKED_IMAGES)
  if(TARGET vecto_video_media)
    target_link_libraries(vecto_linked_media_ui PUBLIC vecto_video_media)
    target_compile_definitions(vecto_linked_media_ui PRIVATE VECTO_VIDEO_MEDIA)
  endif()
  vecto_add_desktop_component(vecto_reference_ui
    src/ui/windows/references_panel.cpp src/ui/windows/reference_tree.cpp
    src/ui/windows/reference_tree_rows.cpp src/ui/windows/reference_folders.cpp
    src/ui/windows/reference_actions.cpp src/ui/windows/reference_data_sources.cpp
    src/ui/windows/reference_health.cpp src/ui/windows/reference_asset_jobs.cpp
    src/ui/windows/reference_preview.cpp
    src/ui/windows/reference_preview_data.cpp src/ui/windows/reference_preview_paint.cpp
    LIBS vecto_linked_media_ui vecto_audio_preview)
  target_compile_definitions(vecto_reference_ui PRIVATE VECTO_LINKED_IMAGES)
  if(TARGET vecto_alembic)
    target_link_libraries(vecto_reference_ui PUBLIC vecto::alembic)
    target_compile_definitions(vecto_reference_ui PRIVATE VECTO_ALEMBIC)
  endif()
  # The image tests link a stills-only build of the linked media job (no video media).
  add_library(vecto_image_link_stills STATIC src/ui/windows/image_link_job.cpp src/ui/windows/clipboard_image.cpp
    src/ui/windows/gltf_link_job.cpp src/ui/windows/splat_link_job.cpp src/ui/windows/scan_still_source.cpp)
  target_include_directories(vecto_image_link_stills PUBLIC src)
  target_compile_features(vecto_image_link_stills PUBLIC cxx_std_20)
  target_link_libraries(vecto_image_link_stills PUBLIC vecto::application vecto::image_io vecto_media_source_resources
    vecto_file_browser Qt6::Core Qt6::Gui Qt6::Widgets)
  target_compile_definitions(vecto_image_link_stills PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  set_property(TARGET vecto_image_link_stills PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
  if(MSVC)
    target_compile_options(vecto_image_link_stills PRIVATE /EHsc)
  endif()
endif()

if(TARGET vecto_skottie_renderer)
  # Lottie export window and preview, with the bundled offline player (lottie.cmake).
  vecto_add_desktop_component(vecto_lottie_ui src/ui/windows/lottie_export_window.cpp
    src/ui/windows/lottie_export_report.cpp src/ui/windows/skottie_preview_window.cpp
    src/ui/windows/lottie_export_layout.cpp src/ui/windows/lottie_export_widgets.cpp
    src/ui/windows/lottie_export_recipes.cpp
    LIBS vecto_lottie vecto_skottie_renderer vecto_file_browser)
  get_target_property(_vecto_lottie_player vecto_lottie VECTO_HELP_PLAYER)
  qt_add_resources(vecto_lottie_ui vecto_lottie_viewer PREFIX /lottie
    FILES "${_vecto_lottie_player}" assets/lottie/viewer.html assets/lottie/viewer.js
      licenses/lottie-web-LICENSE.txt)
endif()

# GAME-004: Game Character export: the Attributes section, the export window and the bridge's
# export job (automation_export.cpp) on the same native plan, atlas and writer.
if(TARGET vecto_game_character)
  target_link_libraries(Vecto PRIVATE vecto_game_character)
  target_sources(vecto_desktop_widgets PRIVATE src/ui/windows/game_character_controls.cpp)
  if(TARGET vecto_lottie_ui)
    vecto_add_desktop_component(vecto_game_character_ui src/ui/windows/game_character_export_window.cpp
      src/ui/windows/game_character_export_report.cpp
      src/ui/windows/game_character_export_preview.cpp src/ui/windows/game_character_preview_page.cpp  # GAME-041
      src/ui/windows/game_character_preview_canvas.cpp src/renderer/skia_game_character_preview.cpp  # GAME-041
      LIBS vecto_game_character vecto_lottie_ui vecto_file_browser)
  endif()
endif()

# The panels need the renderer objects from the executable that links them.
if(TARGET vecto_output_renderer)
  vecto_add_desktop_component(vecto_output_panel src/ui/windows/output_panel.cpp src/ui/windows/branch_rasterizer.cpp
    src/ui/windows/frame_image_export.cpp
    src/ui/windows/document_thumbnails.cpp
    src/ui/windows/output_pdf_job.cpp
    src/ui/windows/output_pixel_art_controls.cpp
    src/ui/windows/output_channel_picker.cpp
    src/ui/windows/print_window.cpp
    src/ui/windows/print_preset_dialog.cpp
    src/ui/windows/print_artboard_thumbnails.cpp
    src/ui/desktop/print_controller.cpp
    src/ui/desktop/print_settings.cpp
    src/ui/desktop/print_presets.cpp
    src/ui/desktop/print_provenance.cpp
    src/ui/desktop/print_device.cpp
    LIBS vecto_output_renderer vecto_output_naming vecto_svg vecto::image_io vecto_file_browser)
endif()
if(TARGET vecto_recording)
  qt6_wrap_cpp(vecto_recording_portal_moc src/ui/linux/portal_screen_cast.hpp src/ui/linux/portal_shortcut.hpp src/ui/linux/recording_kwin_window.hpp)
  vecto_add_desktop_component(vecto_recording_panel src/ui/windows/recording_panel.cpp
    src/ui/linux/portal_screen_cast.cpp src/ui/linux/portal_shortcut.cpp
    src/ui/linux/recording_click_filter.cpp src/ui/linux/recording_kwin_window.cpp ${vecto_recording_portal_moc}
    LIBS vecto_recording vecto_file_browser Qt6::DBus)
endif()
