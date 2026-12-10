# Included right after project() through CMAKE_PROJECT_<name>_INCLUDE.
#
# CMake's Emscripten platform builds no shared libraries. Godot loads web extensions
# as Emscripten side modules, so allow SHARED targets and link them as side modules.
# godot-cpp applies the same override to its own directory (cmake/emsdkHack.cmake).
if(EMSCRIPTEN)
    set_property(GLOBAL PROPERTY TARGET_SUPPORTS_SHARED_LIBS TRUE)
    set(CMAKE_SHARED_LIBRARY_CREATE_CXX_FLAGS "-sSIDE_MODULE=1")
    set(CMAKE_SHARED_LIBRARY_SUFFIX ".wasm")
    set(CMAKE_STRIP FALSE)
endif()
