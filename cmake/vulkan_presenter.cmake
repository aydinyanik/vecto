# The Vulkan canvas presenter and the process Vulkan device, shared by Linux and
# Windows (both run Skia Ganesh on Vulkan). Only the window-system surface differs:
# X11/Wayland on Linux, a Win32 HWND on Windows.
find_package(Vulkan REQUIRED)

add_library(vecto_product_presenter STATIC
  src/renderer/linux/linux_acquire_timeout.cpp
  src/renderer/linux/linux_composition_presenter.cpp
  src/renderer/linux/linux_presenter_log.cpp
  src/renderer/linux/linux_presenter_resources.cpp
  src/renderer/linux/linux_presentation_feedback.cpp
  src/renderer/linux/linux_hdr_output.cpp
  src/renderer/linux/presenter_interaction_trace.cpp
  src/renderer/skia_solid_artwork.cpp
  src/renderer/skia_traced_layer.cpp)
target_include_directories(vecto_product_presenter PRIVATE include src "${VECTO_SKIA_ROOT}")
target_compile_features(vecto_product_presenter PRIVATE cxx_std_20)
target_compile_definitions(vecto_product_presenter PRIVATE
  ${VECTO_SKIA_PLATFORM_DEFINITIONS} VECTO_PRODUCT_SCENE)
target_link_libraries(vecto_product_presenter PRIVATE vecto::color vecto::application
  vecto_skia_renderer vecto_skia_binary Vulkan::Vulkan)

# The process Vulkan device and the output contexts on it, for the output renderer,
# the GPU render tests and the SVG benchmark.
add_library(vecto_linux_output_context STATIC src/renderer/linux/linux_output_context.cpp
  src/renderer/linux/solid_vulkan_interop.cpp
  src/renderer/linux/thickness_vulkan.cpp src/renderer/linux/thickness_kernels_spirv.cpp
  src/renderer/linux/vulkan_transfer_reuse.cpp)
target_include_directories(vecto_linux_output_context PRIVATE include src "${VECTO_SKIA_ROOT}")
target_compile_features(vecto_linux_output_context PRIVATE cxx_std_20)
target_compile_definitions(vecto_linux_output_context PRIVATE ${VECTO_SKIA_PLATFORM_DEFINITIONS})
target_link_libraries(vecto_linux_output_context PUBLIC vecto_skia_binary Vulkan::Vulkan PRIVATE vecto_skia_renderer)
target_link_libraries(vecto_product_presenter PRIVATE vecto_linux_output_context)
# Export and FX-bake entry points use the platform-owned output context.
target_link_libraries(vecto_skia_renderer PRIVATE vecto_linux_output_context Vulkan::Vulkan)
target_sources(vecto_skia_renderer PRIVATE src/renderer/skia_layer_3d_export.cpp)
target_sources(vecto_skia_renderer PRIVATE src/renderer/skia_material_field.cpp)

if(WIN32)
  # The path tracer's shared GPU budget and ExternalArtwork come from vecto_solid_render,
  # or from fallbacks when it is not built (cmake/solid.cmake).
  # HDR reads the canvas monitor through DXGI; the swapchain color space tags pixels.
  # DWM composes every refresh, so no playback heartbeat is needed.
  target_sources(vecto_product_presenter PRIVATE
    src/renderer/linux/win32_color_surface.cpp
    src/renderer/linux/wayland_playback_heartbeat_unavailable.cpp)
  target_link_libraries(vecto_product_presenter PRIVATE dxgi)
  foreach(_vecto_vulkan_target vecto_product_presenter vecto_linux_output_context)
    target_compile_definitions(${_vecto_vulkan_target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    if(MSVC)
      # The project warning level (the Linux-born sources compile clean at /W4).
      target_compile_options(${_vecto_vulkan_target} PRIVATE /W4 /permissive- /EHsc)
      set_property(TARGET ${_vecto_vulkan_target} PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
    endif()
  endforeach()
else()
  target_sources(vecto_product_presenter PRIVATE
    src/renderer/linux/wayland_color_surface.cpp
    src/renderer/linux/wayland_playback_heartbeat.cpp)
endif()
