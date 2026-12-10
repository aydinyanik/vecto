# Linux developer build throughput. Archive and link steps sit on the critical
# path of every incremental rebuild; neither setting changes generated code.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  return()
endif()

# Thin archives record object paths instead of copying ~2.4 GB of debug objects
# into each static library. Vecto never installs these archives.
foreach(_vecto_lang C CXX)
  set(CMAKE_${_vecto_lang}_ARCHIVE_CREATE "<CMAKE_AR> qcT <TARGET> <LINK_FLAGS> <OBJECTS>")
  set(CMAKE_${_vecto_lang}_ARCHIVE_APPEND "<CMAKE_AR> qT <TARGET> <LINK_FLAGS> <OBJECTS>")
endforeach()

# mold links the debug desktop in ~1 s versus ~20 s for GNU ld.
option(VECTO_USE_MOLD "Link with mold when it is installed" ON)
if(VECTO_USE_MOLD AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  find_program(VECTO_MOLD_EXECUTABLE NAMES ld.mold mold)
  if(VECTO_MOLD_EXECUTABLE)
    add_link_options(-fuse-ld=mold)
    message(STATUS "Vecto linker: mold (${VECTO_MOLD_EXECUTABLE})")
  else()
    message(STATUS "Vecto linker: system default; install mold for much faster links")
  endif()
endif()

# ccache returns unchanged objects without compiling them: after a lost .ninja_deps,
# a branch switch or an edit-and-revert, and across build directories of the same
# depth under base_dir (out/build/<dir> and agent worktrees in the parent folder).
# pch_defines,time_macros is required for hits on precompiled-header objects.
option(VECTO_USE_CCACHE "Compile through ccache when it is installed" ON)
if(VECTO_USE_CCACHE AND NOT CMAKE_CXX_COMPILER_LAUNCHER)
  find_program(VECTO_CCACHE_EXECUTABLE ccache)
  if(VECTO_CCACHE_EXECUTABLE)
    cmake_path(GET CMAKE_SOURCE_DIR PARENT_PATH _vecto_ccache_base)
    set(_vecto_ccache ${VECTO_CCACHE_EXECUTABLE} base_dir=${_vecto_ccache_base}
      sloppiness=pch_defines,time_macros max_size=40G)
    set(CMAKE_C_COMPILER_LAUNCHER ${_vecto_ccache})
    set(CMAKE_CXX_COMPILER_LAUNCHER ${_vecto_ccache})
    message(STATUS "Vecto compiler cache: ccache (${VECTO_CCACHE_EXECUTABLE})")
  else()
    message(STATUS "Vecto compiler cache: none; install ccache to skip unchanged recompiles")
  endif()
endif()

# Links are memory-bound: a Debug test executable is ~2 GB and one mold link
# peaks near 3 GB. Unpooled, the tail of a full rebuild starts ~150 links at
# once, each mold link with a thread per core, and exhausts RAM and swap. Pool
# links by memory and split the core budget among them instead of multiplying it.
if(CMAKE_GENERATOR MATCHES "Ninja")
  cmake_host_system_information(RESULT _vecto_memory_mib QUERY TOTAL_PHYSICAL_MEMORY)
  cmake_host_system_information(RESULT _vecto_cores QUERY NUMBER_OF_LOGICAL_CORES)
  math(EXPR _vecto_links "${_vecto_memory_mib} / 16384")
  if(_vecto_links LESS 1)
    set(_vecto_links 1)
  elseif(_vecto_links GREATER _vecto_cores)
    set(_vecto_links ${_vecto_cores})
  endif()
  set_property(GLOBAL APPEND PROPERTY JOB_POOLS vecto_link=${_vecto_links})
  set(CMAKE_JOB_POOL_LINK vecto_link)
  if(VECTO_USE_MOLD AND VECTO_MOLD_EXECUTABLE)
    math(EXPR _vecto_link_threads "${_vecto_cores} / ${_vecto_links}")
    add_link_options(-Wl,--threads=${_vecto_link_threads})
  endif()
  message(STATUS "Vecto links: at most ${_vecto_links} concurrent")
endif()
