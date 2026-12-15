# VectoThumbnails.dll (Windows): Explorer thumbnails of saved .vecto files. It reads
# the Thumbnail.png a save stores in the project and is written beside Vecto.exe,
# where Settings > Interface and the Store manifest register it.
if(WIN32 AND TARGET Vecto)
  add_library(VectoThumbnails MODULE
    src/shell/vecto_thumbnails_win.cpp
    src/shell/vecto_thumbnails.def
    src/document/project_thumbnail.cpp)
  target_compile_features(VectoThumbnails PRIVATE cxx_std_20)
  target_compile_definitions(VectoThumbnails PRIVATE NOMINMAX UNICODE _UNICODE)
  target_link_libraries(VectoThumbnails PRIVATE Shlwapi.lib Ole32.lib Windowscodecs.lib Gdi32.lib)
  if(MSVC)
    target_compile_options(VectoThumbnails PRIVATE /W4 /permissive- /EHsc)
  endif()
  set_target_properties(VectoThumbnails PROPERTIES
    MSVC_RUNTIME_LIBRARY MultiThreaded
    LIBRARY_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:Vecto>")
  add_dependencies(Vecto VectoThumbnails)
endif()
