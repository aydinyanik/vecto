# Accepted-resource preparation is shared by the desktop and console exporter.
# This adapter needs Qt's file/font services, never Qt Widgets or the desktop shell.
if(NOT TARGET vecto_output_renderer)
  return()
endif()
add_library(vecto_output_naming STATIC src/ui/desktop/output_naming.cpp)
target_include_directories(vecto_output_naming PUBLIC include src)
target_compile_features(vecto_output_naming PUBLIC cxx_std_20)
target_link_libraries(vecto_output_naming PRIVATE Qt6::Core)
if(MSVC)
  target_compile_options(vecto_output_naming PRIVATE /EHsc /W4)
  target_compile_definitions(vecto_output_naming PRIVATE _ITERATOR_DEBUG_LEVEL=0)
  set_property(TARGET vecto_output_naming PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
endif()
add_library(vecto_media_source_resources STATIC src/ui/windows/media_source_resources.cpp)
target_include_directories(vecto_media_source_resources PUBLIC include src)
target_compile_features(vecto_media_source_resources PUBLIC cxx_std_20)
target_link_libraries(vecto_media_source_resources PUBLIC vecto::application PRIVATE Qt6::Core)
if(MSVC)
  target_compile_options(vecto_media_source_resources PRIVATE /EHsc /W4)
  set_property(TARGET vecto_media_source_resources PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
endif()
add_library(vecto_output_resources STATIC
  src/ui/desktop/output_resources.cpp
  src/ui/windows/image_link_job.cpp
  src/ui/windows/clipboard_image.cpp
  src/ui/windows/gltf_link_job.cpp
  src/ui/windows/splat_link_job.cpp
  src/ui/windows/scan_still_source.cpp
  src/ui/windows/reference_font_collection.cpp
  src/ui/windows/reference_jobs.cpp
  src/ui/windows/storyboard_voice_media.cpp)
target_include_directories(vecto_output_resources PUBLIC include src)
target_compile_features(vecto_output_resources PUBLIC cxx_std_20)
target_link_libraries(vecto_output_resources PUBLIC vecto::application vecto_media_source_resources
  PRIVATE vecto::image_io Qt6::Core Qt6::Gui)
target_compile_definitions(vecto_output_resources PRIVATE VECTO_LINKED_IMAGES NOMINMAX WIN32_LEAN_AND_MEAN)
if(TARGET vecto_video_media)
  target_link_libraries(vecto_output_resources PRIVATE vecto_video_media)
  target_compile_definitions(vecto_output_resources PRIVATE VECTO_VIDEO_MEDIA)
endif()
if(TARGET vecto_alembic)
  target_link_libraries(vecto_output_resources PRIVATE vecto::alembic)
  target_compile_definitions(vecto_output_resources PRIVATE VECTO_ALEMBIC)
endif()
if(MSVC)
  target_compile_options(vecto_output_resources PRIVATE /EHsc /W4)
  set_property(TARGET vecto_output_resources PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
endif()
