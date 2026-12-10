# Desktop widget library: the implementations behind the src/ui widget headers.
# Headers declare; these sources define. Vecto, the interface-settings library
# and every executable that links Qt Widgets directly link it, so UI tests reuse
# the compiled widgets instead of recompiling them inline.
include("${CMAKE_CURRENT_LIST_DIR}/desktop_widgets_sources.cmake")

add_library(vecto_desktop_widgets STATIC ${VECTO_DESKTOP_WIDGET_SOURCES})
qt6_wrap_cpp(vecto_hierarchy_flow_moc src/ui/windows/object_manager_flow_preferences.hpp TARGET vecto_desktop_widgets)
target_sources(vecto_desktop_widgets PRIVATE ${vecto_hierarchy_flow_moc})
qt6_wrap_cpp(vecto_node_graph_preferences_moc src/ui/windows/node_graph_preferences.hpp TARGET vecto_desktop_widgets)
target_sources(vecto_desktop_widgets PRIVATE ${vecto_node_graph_preferences_moc})
target_link_libraries(vecto_desktop_widgets PRIVATE Qt6::GuiPrivate Qt6::WidgetsPrivate)
qt_add_resources(vecto_desktop_widgets vecto_asset_tags
  PREFIX "/vecto/ai" BASE "${CMAKE_SOURCE_DIR}/assets/ai"
  FILES assets/ai/depth_models.json assets/ai/model.json assets/ai/tags.json assets/ai/tags.f16 assets/ai/MODEL-LICENSE.txt assets/ai/README.md)
if(WIN32)
  target_sources(vecto_desktop_widgets PRIVATE src/ui/windows/https_download.cpp)
  target_link_libraries(vecto_desktop_widgets PRIVATE Winhttp.lib Dbghelp.lib)
else()
  target_sources(vecto_desktop_widgets PRIVATE src/ui/linux/https_download.cpp)
  target_link_libraries(vecto_desktop_widgets PRIVATE Qt6::Network)
  # Restricted Wayland desktops use widget snapshots and the desktop color portal.
  qt6_wrap_cpp(vecto_portal_moc src/ui/linux/portal_color_picker.hpp TARGET vecto_desktop_widgets)
  target_sources(vecto_desktop_widgets PRIVATE src/ui/linux/desktop_snapshot.cpp
    src/ui/linux/portal_color_picker.cpp ${vecto_portal_moc})
  target_link_libraries(vecto_desktop_widgets PRIVATE X11::X11 Qt6::DBus)
  # Hover-opened flyouts lend Qt Wayland a popup grab serial before the first click.
  find_package(Qt6 6.8.4 EXACT REQUIRED COMPONENTS WaylandClient)
  # A held mouse drag that crosses native layers reads its real position from the seat.
  target_sources(vecto_desktop_widgets PRIVATE src/ui/linux/wayland_popup_serial.cpp
    src/ui/linux/wayland_pointer_position.cpp)
  target_link_libraries(vecto_desktop_widgets PRIVATE Qt6::WaylandClientPrivate)
endif()
# Drawing Layer timeline thumbnails rasterize through the renderer.
# Sample All Layers renders the backdrop below a Paint Layer the same way.
target_sources(vecto_skia_renderer PRIVATE src/renderer/skia_drawing_thumbnail.cpp src/renderer/skia_paint_backdrop.cpp)
file(GLOB VECTO_ATTRIBUTE_TOOLTIP_FILES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/docs/help/content/tooltips/*.json")
qt_add_resources(vecto_desktop_widgets vecto_attribute_tooltips
  PREFIX "/vecto/help/tooltips" BASE "${CMAKE_SOURCE_DIR}/docs/help/content/tooltips"
  FILES ${VECTO_ATTRIBUTE_TOOLTIP_FILES})
foreach(index RANGE 0 11)
  list(APPEND VECTO_LENS_PRESETS "${CMAKE_SOURCE_DIR}/assets/lens_blur/${index}.png")
endforeach()
qt_add_resources(vecto_desktop_widgets vecto_lens_presets
  PREFIX "/vecto/lens" BASE "${CMAKE_SOURCE_DIR}/assets/lens_blur"
  FILES ${VECTO_LENS_PRESETS})
# Export Storyboard HTML: the page the export fills with the board's shots.
qt_add_resources(vecto_desktop_widgets vecto_storyboard_page
  PREFIX "/vecto/storyboard" BASE "${CMAKE_SOURCE_DIR}/assets/storyboard"
  FILES assets/storyboard/storyboard-export.html)
file(GLOB VECTO_SVG_ICON_FILES CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/assets/app/icons/*.svg"
  "${CMAKE_SOURCE_DIR}/assets/app/icons/rail/*.svg"
  "${CMAKE_SOURCE_DIR}/assets/app/icons/rail/light/*.svg")
qt_add_resources(vecto_desktop_widgets vecto_svg_icons
  PREFIX "/vecto/icons" BASE "${CMAKE_SOURCE_DIR}/assets/app/icons"
  FILES ${VECTO_SVG_ICON_FILES})
# About > Open-source licenses: the manifest and every license text it lists.
set(_third_party_manifest "${CMAKE_SOURCE_DIR}/licenses/third-party.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_third_party_manifest}")
file(READ "${_third_party_manifest}" _third_party_json)
set(VECTO_THIRD_PARTY_LICENSE_FILES "${_third_party_manifest}")
string(JSON _third_party_count LENGTH "${_third_party_json}")
math(EXPR _third_party_last "${_third_party_count} - 1")
foreach(_component RANGE ${_third_party_last})
  string(JSON _file_count LENGTH "${_third_party_json}" ${_component} files)
  math(EXPR _file_last "${_file_count} - 1")
  foreach(_file RANGE ${_file_last})
    string(JSON _path GET "${_third_party_json}" ${_component} files ${_file})
    list(APPEND VECTO_THIRD_PARTY_LICENSE_FILES "${CMAKE_SOURCE_DIR}/licenses/${_path}")
  endforeach()
endforeach()
list(REMOVE_DUPLICATES VECTO_THIRD_PARTY_LICENSE_FILES)
qt_add_resources(vecto_desktop_widgets vecto_third_party_licenses
  PREFIX "/vecto/licenses" BASE "${CMAKE_SOURCE_DIR}/licenses"
  FILES ${VECTO_THIRD_PARTY_LICENSE_FILES})
# Per-source definitions must not meet the target's precompiled header (clang-cl rejects it).
set_source_files_properties(src/ui/windows/about_dialog.cpp src/ui/windows/startup_splash.cpp PROPERTIES
  COMPILE_DEFINITIONS "VECTO_VERSION=\"${PROJECT_VERSION}\"" SKIP_PRECOMPILE_HEADERS ON)
target_include_directories(vecto_desktop_widgets PUBLIC include src PRIVATE "${VECTO_SKIA_ROOT}")
target_compile_features(vecto_desktop_widgets PUBLIC cxx_std_20)
target_compile_definitions(vecto_desktop_widgets PRIVATE
  ${VECTO_SKIA_PLATFORM_DEFINITIONS} VECTO_PRODUCT_SCENE)
# The file dialogs install their title bars through the shared window header.
target_link_libraries(vecto_file_browser PRIVATE vecto_desktop_widgets)
target_link_libraries(vecto_desktop_widgets PUBLIC
  vecto::application vecto::color vecto_file_browser vecto_interface_settings
  Qt6::Core Qt6::Gui Qt6::Widgets)
# Lucide and authored multi-color UI SVGs rasterize through the resvg bridge.
target_link_libraries(vecto_desktop_widgets PRIVATE vecto_svg_rust vecto_product_presenter vecto_skia_renderer)
set_property(TARGET vecto_desktop_widgets PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
# Same Release tradeoff as the Vecto desktop target: -O2 instead of GCC's costly -O3.
target_compile_options(vecto_desktop_widgets PRIVATE
  "$<$<AND:$<CONFIG:Release>,$<COMPILE_LANG_AND_ID:CXX,GNU>>:-O2>")
if(MSVC)
  target_compile_options(vecto_desktop_widgets PRIVATE /EHsc /bigobj)
  target_compile_definitions(vecto_desktop_widgets PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
# Settings pages use shared widget controls; the static libraries reference
# each other, which CMake resolves by repeating them on the link line.
target_link_libraries(vecto_interface_settings PUBLIC vecto_desktop_widgets)
if(TARGET Vecto)
  include("${CMAKE_CURRENT_LIST_DIR}/help.cmake")
  target_link_libraries(Vecto PRIVATE vecto_desktop_widgets)
  # Explorer previews use the application image/SVG codecs (VECTO_LINKED_IMAGES).
  target_sources(Vecto PRIVATE src/ui/windows/file_explorer_panel.cpp
    src/ui/windows/assets_panel.cpp src/ui/windows/assets_panel_folders.cpp
    src/ui/windows/assets_panel_tagging.cpp
    src/ui/windows/assets_panel_packs.cpp src/ui/windows/assets_panel_browsing.cpp
    src/ui/windows/assets_panel_organization.cpp src/ui/windows/assets_panel_artwork.cpp
    src/ui/windows/assets_panel_exchange.cpp src/ui/windows/asset_library_resources.cpp
    src/ui/windows/assets_panel_native.cpp src/ui/windows/native_asset_controller.cpp src/ui/windows/native_asset_resources.cpp
    src/ui/windows/native_asset_templates.cpp
    src/ui/windows/setup_preset_dialogs.cpp)
endif()

# Called once all targets exist: link the widgets into every executable that
# links Qt Widgets directly (UI tests, benchmarks). Unused objects are not pulled.
function(vecto_link_desktop_widget_consumers)
  get_property(_targets DIRECTORY "${CMAKE_SOURCE_DIR}" PROPERTY BUILDSYSTEM_TARGETS)
  foreach(_target IN LISTS _targets)
    get_target_property(_type ${_target} TYPE)
    if(NOT _type STREQUAL "EXECUTABLE" OR _target STREQUAL "Vecto")
      continue()
    endif()
    get_target_property(_libs ${_target} LINK_LIBRARIES)
    if(_libs AND ("Qt6::Widgets" IN_LIST _libs OR "vecto_desktop_widgets" IN_LIST _libs))
      target_link_libraries(${_target} PRIVATE vecto_desktop_widgets)
      # The shared window header moves and resizes frameless windows through it.
      if(TARGET vecto_window_chrome)
        target_link_libraries(${_target} PRIVATE vecto_window_chrome)
      endif()
      # Asset tagging in shared widgets decodes previews through the media UI.
      if(TARGET vecto_linked_media_ui)
        target_link_libraries(${_target} PRIVATE vecto_linked_media_ui)
      endif()
    endif()
  endforeach()
endfunction()
