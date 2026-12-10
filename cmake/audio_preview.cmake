# miniaudio 0.11.22, pinned and hashed; low-level device I/O only (public domain/MIT-0).
include(FetchContent)
FetchContent_Declare(vecto_miniaudio
  URL https://codeload.github.com/mackron/miniaudio/tar.gz/2da2b23eb2fc2966e76196b7dce98766e219c257
  URL_HASH SHA256=7df198479dbf4c9280079b1a2e8a1fb4360df505bfa2cb6816c4826bc8130ec9
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR vecto_header_only
)
FetchContent_MakeAvailable(vecto_miniaudio)
add_library(vecto_audio_preview STATIC src/audio/sound_audio_output.cpp)
target_include_directories(vecto_audio_preview PRIVATE "${vecto_miniaudio_SOURCE_DIR}")
target_link_libraries(vecto_audio_preview PUBLIC vecto::application PRIVATE ${CMAKE_DL_LIBS})
target_compile_features(vecto_audio_preview PRIVATE cxx_std_20)
target_compile_definitions(vecto_audio_preview PRIVATE
  MA_NO_DECODING MA_NO_ENCODING MA_NO_RESOURCE_MANAGER MA_NO_NODE_GRAPH MA_NO_ENGINE MA_NO_GENERATION MA_NO_NULL)
if(MSVC)
  target_compile_options(vecto_audio_preview PRIVATE /EHsc)
  # miniaudio includes windows.h; keep its min/max macros out of the shared headers.
  target_compile_definitions(vecto_audio_preview PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  set_property(TARGET vecto_audio_preview PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
elseif(UNIX AND NOT APPLE)
  target_link_libraries(vecto_audio_preview PRIVATE m)
endif()
target_link_libraries(Vecto PRIVATE vecto_audio_preview)
# Timeline and editorial previews in the desktop widgets play sound through it.
if(TARGET vecto_desktop_widgets)
  target_link_libraries(vecto_desktop_widgets PRIVATE vecto_audio_preview)
endif()
