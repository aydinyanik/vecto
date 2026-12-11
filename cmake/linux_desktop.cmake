find_package(X11 REQUIRED)
find_package(Qt6 6.8.4 EXACT REQUIRED COMPONENTS Network DBus)

# HDR-001: native Wayland canvases tag their surfaces through color-management-v1.
# wayland-scanner emits the protocol tables as C.
enable_language(C)
find_package(PkgConfig REQUIRED)
pkg_check_modules(VECTO_WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
pkg_get_variable(VECTO_WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)
find_program(VECTO_WAYLAND_SCANNER wayland-scanner REQUIRED)
set(vecto_color_management_xml "${VECTO_WAYLAND_PROTOCOLS_DIR}/staging/color-management/color-management-v1.xml")
if(NOT EXISTS "${vecto_color_management_xml}")
  message(FATAL_ERROR "wayland-protocols with staging/color-management is required: ${vecto_color_management_xml}")
endif()
set(vecto_wayland_generated "${CMAKE_CURRENT_BINARY_DIR}/generated/wayland")
add_custom_command(
  OUTPUT "${vecto_wayland_generated}/color-management-v1-client-protocol.h"
         "${vecto_wayland_generated}/color-management-v1-protocol.c"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${vecto_wayland_generated}"
  COMMAND "${VECTO_WAYLAND_SCANNER}" client-header "${vecto_color_management_xml}"
          "${vecto_wayland_generated}/color-management-v1-client-protocol.h"
  COMMAND "${VECTO_WAYLAND_SCANNER}" private-code "${vecto_color_management_xml}"
          "${vecto_wayland_generated}/color-management-v1-protocol.c"
  DEPENDS "${vecto_color_management_xml}"
  VERBATIM)
# The shared precompiled header is C++ only.
set_source_files_properties("${vecto_wayland_generated}/color-management-v1-protocol.c"
  PROPERTIES SKIP_PRECOMPILE_HEADERS ON)

include("${CMAKE_CURRENT_LIST_DIR}/vulkan_presenter.cmake")
target_sources(vecto_product_presenter PRIVATE "${vecto_wayland_generated}/color-management-v1-protocol.c")
target_include_directories(vecto_product_presenter PRIVATE "${vecto_wayland_generated}")
target_link_libraries(vecto_product_presenter PRIVATE X11::X11 PkgConfig::VECTO_WAYLAND_CLIENT)

include("${CMAKE_CURRENT_LIST_DIR}/desktop_window_sources.cmake")
add_executable(Vecto
  ${VECTO_DESKTOP_WINDOW_SOURCES}
  src/ui/windows/font_manager_window.cpp
  src/ui/windows/font_manager_dialogs.cpp
  src/ui/windows/font_manager_service.cpp
  src/ui/linux/font_manager_settings_linux.cpp
  src/ui/linux/font_manager_platform_linux.cpp
  src/ui/linux/interface_font.cpp)
target_link_libraries(Vecto PRIVATE vecto_product_presenter vecto_skia_renderer)
target_include_directories(Vecto PRIVATE include src "${VECTO_SKIA_ROOT}")
target_compile_features(Vecto PRIVATE cxx_std_20)
target_compile_definitions(Vecto PRIVATE ${VECTO_SKIA_PLATFORM_DEFINITIONS} VECTO_PRODUCT_SCENE)
target_link_libraries(Vecto PRIVATE vecto::color vecto::application vecto::qt_boundary
  vecto_skia_binary Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network
  Vulkan::Vulkan X11::X11 X11::xcb X11::xcb_randr PkgConfig::VECTO_FONTCONFIG ${CMAKE_DL_LIBS})
qt_add_resources(Vecto vecto_brand
  PREFIX "/vecto" BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets/app"
  FILES assets/app/brand/vecto-icon.png
    assets/app/fonts/selawik/selawk.ttf
    assets/app/fonts/selawik/selawksb.ttf
    assets/app/fonts/selawik/selawkb.ttf)
configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/packaging/linux/vecto.desktop.in"
  "${CMAKE_CURRENT_BINARY_DIR}/vecto.desktop"
  @ONLY)
include(GNUInstallDirs)
install(TARGETS Vecto RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/vecto.desktop"
  DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/assets/app/brand/vecto-icon.png"
  DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps"
  RENAME vecto.png)
if(TARGET vecto_image_io)
  target_link_libraries(Vecto PRIVATE vecto::image_io)
  target_compile_definitions(Vecto PRIVATE VECTO_LINKED_IMAGES)
endif()
# Use the verified SDK libraries/plugins when running this development build.
# The install closure is handled separately by linux_runtime_install.cmake.
file(GENERATE OUTPUT "$<TARGET_FILE_DIR:Vecto>/qt.conf" CONTENT
  "[Paths]\nPrefix=${VECTO_QT_ROOT}\nPlugins=${VECTO_QT_ROOT}/plugins\n")
set_property(TARGET Vecto PROPERTY BUILD_RPATH
  "${VECTO_QT_ROOT}/lib;${VECTO_OCIO_ROOT}/lib;${VECTO_OIIO_ROOT}/lib")
