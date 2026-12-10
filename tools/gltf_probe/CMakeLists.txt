cmake_minimum_required(VERSION 3.25)
project(vecto_gltf_probe LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_COMPILE_WARNING_AS_ERROR ON)
set(FILAMENT_SOURCE_DIR "" CACHE PATH "Unmodified approved v1.71.5 source")
set(FILAMENT_BINARY_DIR "" CACHE PATH "Matching libstdc++ / RTTI-enabled build")
if(NOT EXISTS "${FILAMENT_SOURCE_DIR}/filament/include/filament/Engine.h")
  message(FATAL_ERROR "Provide the approved Filament source directory")
endif()
add_executable(vecto-gltf-ring main.cpp ring_platform.cpp gpu_resources.cpp skia_consumer.cpp fixture_pose.cpp fixture_scene.cpp)
if(NOT TARGET vecto_model)
  target_sources(vecto-gltf-ring PRIVATE ../../src/gltf/cgltf.cpp)
endif()
target_include_directories(vecto-gltf-ring PRIVATE
  "${FILAMENT_SOURCE_DIR}/filament/include"
  "${FILAMENT_SOURCE_DIR}/filament/backend/include"
  "${FILAMENT_SOURCE_DIR}/libs/utils/include"
  "${FILAMENT_SOURCE_DIR}/libs/math/include"
  "${FILAMENT_SOURCE_DIR}/libs/filabridge/include"
  "${FILAMENT_SOURCE_DIR}/libs/bluevk/include")
set(_archives)
foreach(_name filament backend filaflat filabridge utils bluevk smol-v zstd)
  file(GLOB_RECURSE _matches "${FILAMENT_BINARY_DIR}/lib${_name}.a")
  list(LENGTH _matches _count)
  if(NOT _count EQUAL 1)
    message(FATAL_ERROR "Expected exactly one matching archive: ${_name}")
  endif()
  if(_name STREQUAL "backend")
    if(NOT TARGET vecto-gltf-runtime)
      find_package(Python3 REQUIRED COMPONENTS Interpreter)
      set(_isolated_backend "${CMAKE_BINARY_DIR}/gltf-runtime/libbackend-isolated.a")
      add_custom_command(OUTPUT "${_isolated_backend}"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/isolate_vma.py"
          --nm "${CMAKE_NM}" --objcopy "${CMAKE_OBJCOPY}" "${_matches}" "${_isolated_backend}"
        DEPENDS "${_matches}" "${CMAKE_CURRENT_SOURCE_DIR}/isolate_vma.py" VERBATIM)
      add_custom_target(vecto-gltf-runtime DEPENDS "${_isolated_backend}")
    endif()
    list(APPEND _archives "${_isolated_backend}")
  else()
    list(APPEND _archives ${_matches})
  endif()
endforeach()
add_dependencies(vecto-gltf-ring vecto-gltf-runtime)
find_package(Threads REQUIRED)
target_link_libraries(vecto-gltf-ring PRIVATE
  "-Wl,--start-group" ${_archives} "-Wl,--end-group" Threads::Threads ${CMAKE_DL_LIBS})

set(VECTO_SKIA_ROOT "" CACHE PATH "Existing pinned Skia source")
set(VECTO_SKIA_LIBRARY "" CACHE FILEPATH "Existing matching libskia.a")
if(NOT EXISTS "${VECTO_SKIA_ROOT}/include/core/SkSurface.h" OR NOT EXISTS "${VECTO_SKIA_LIBRARY}")
  message(FATAL_ERROR "Provide the existing Vecto Skia SDK source and library")
endif()
target_include_directories(vecto-gltf-ring PRIVATE "${VECTO_SKIA_ROOT}")
target_compile_definitions(vecto-gltf-ring PRIVATE SK_GANESH SK_VULKAN SK_RELEASE)
target_link_libraries(vecto-gltf-ring PRIVATE "${VECTO_SKIA_LIBRARY}" vulkan z)

target_include_directories(vecto-gltf-ring PRIVATE "${FILAMENT_SOURCE_DIR}/third_party/cgltf")

option(VECTO_PROBE_REAL_PAINT "Link the existing Vecto paint-layer draw implementation" OFF)
if(VECTO_PROBE_REAL_PAINT)
  get_filename_component(VECTO_PROBE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
  if(TARGET vecto_product_presenter)
    add_library(vecto_probe_vecto INTERFACE)
    target_link_libraries(vecto_probe_vecto INTERFACE vecto_product_presenter vecto_skia_renderer vecto_skia_binary)
  else()
  add_library(vecto_probe_vecto STATIC
    "${VECTO_PROBE_ROOT}/src/renderer/linux/linux_output_context.cpp"
    "${VECTO_PROBE_ROOT}/src/renderer/linux/solid_vulkan_interop.cpp"
    "${VECTO_PROBE_ROOT}/src/renderer/linux/vulkan_transfer_reuse.cpp"
    "${VECTO_PROBE_ROOT}/src/renderer/linux/thickness_vulkan.cpp"
    "${VECTO_PROBE_ROOT}/src/renderer/linux/thickness_kernels_spirv.cpp"
    "${VECTO_PROBE_ROOT}/src/renderer/skia_image_draw.cpp"
    "${VECTO_PROBE_ROOT}/src/renderer/skia_render_caches.cpp"
    "${VECTO_PROBE_ROOT}/src/renderer/skia_raster_warp_draw.cpp"
    "${VECTO_PROBE_ROOT}/src/renderer/skia_resampling.cpp"
    "${VECTO_PROBE_ROOT}/src/renderer/skia_paint_mix_display.cpp"
    "${VECTO_PROBE_ROOT}/src/document/paint_layer.cpp"
    "${VECTO_PROBE_ROOT}/src/application/work_pool.cpp"
    "${VECTO_PROBE_ROOT}/src/application/cpu_budget.cpp"
    "${VECTO_PROBE_ROOT}/src/application/resource_budget.cpp"
    "${VECTO_PROBE_ROOT}/src/application/playback_cache.cpp"
    "${VECTO_PROBE_ROOT}/src/application/playback_cache_release.cpp"
    "${VECTO_PROBE_ROOT}/src/document/document_types.cpp")
  target_include_directories(vecto_probe_vecto PRIVATE "${VECTO_PROBE_ROOT}/include" "${VECTO_PROBE_ROOT}/src" "${VECTO_SKIA_ROOT}")
  target_compile_definitions(vecto_probe_vecto PRIVATE SK_GANESH SK_VULKAN SK_RELEASE)
  target_compile_options(vecto_probe_vecto PRIVATE -ffunction-sections -fdata-sections
    -include "${CMAKE_CURRENT_SOURCE_DIR}/document_types.hpp")
  target_link_libraries(vecto_probe_vecto PUBLIC "${VECTO_SKIA_LIBRARY}" vulkan z Threads::Threads ${CMAKE_DL_LIBS})
  endif()
  target_sources(vecto-gltf-ring PRIVATE vecto_paint.cpp vecto_device.cpp probe_budget.cpp external_bridge.cpp request_scheduler.cpp scheduler_proof.cpp)
  target_link_libraries(vecto-gltf-ring PRIVATE vecto_probe_vecto)
  target_include_directories(vecto-gltf-ring PRIVATE "${VECTO_PROBE_ROOT}/include" "${VECTO_PROBE_ROOT}/src")
  target_compile_definitions(vecto-gltf-ring PRIVATE VECTO_PROBE_REAL_PAINT)
  target_compile_options(vecto-gltf-ring PRIVATE -ffunction-sections -fdata-sections
    -include "${CMAKE_CURRENT_SOURCE_DIR}/document_types.hpp")
  target_link_options(vecto-gltf-ring PRIVATE -Wl,--gc-sections)
endif()

# Keep shader packages fresh and compiled by the matching, pinned public SDK tool.
set(FILAMENT_MATC "${FILAMENT_BINARY_DIR}/../sdk-1.71.5/filament/bin/matc" CACHE FILEPATH "Matching v1.71.5 matc")
if(NOT EXISTS "${FILAMENT_MATC}")
  message(FATAL_ERROR "Provide matching v1.71.5 FILAMENT_MATC")
endif()
get_filename_component(PROBE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
foreach(MATERIAL fixture fixture_masked fixture_transparent)
  set(PACKAGE "${PROBE_ROOT}/out/gltf-probe/scene/${MATERIAL}.filamat")
  add_custom_command(OUTPUT "${PACKAGE}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${PROBE_ROOT}/out/gltf-probe/scene"
    COMMAND "${FILAMENT_MATC}" -p desktop -a vulkan -o "${PACKAGE}" "${CMAKE_CURRENT_SOURCE_DIR}/${MATERIAL}.mat"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${MATERIAL}.mat" "${FILAMENT_MATC}"
    VERBATIM)
  list(APPEND FIXTURE_PACKAGES "${PACKAGE}")
endforeach()
add_custom_target(gltf-fixture-materials DEPENDS ${FIXTURE_PACKAGES})
add_dependencies(vecto-gltf-ring gltf-fixture-materials)
target_sources(vecto-gltf-ring PRIVATE material_verify.cpp)

if(TARGET vecto_product_presenter)
  target_sources(vecto-gltf-ring PRIVATE native_proof.cpp stress_proof.cpp production_proof.cpp production_bounds.cpp composition_timing.cpp)
  target_compile_definitions(vecto-gltf-ring PRIVATE VECTO_PROBE_NATIVE)
  target_link_libraries(vecto-gltf-ring PRIVATE vecto_product_presenter vecto_output_renderer Qt6::Gui)
endif()

if(TARGET vecto_gltf_raster)
  set(_gltf_material_dir "${CMAKE_BINARY_DIR}/gltf-materials")
  add_custom_command(TARGET vecto-gltf-ring POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${_gltf_material_dir}" "$<TARGET_FILE_DIR:vecto-gltf-ring>/gltf-materials")
  target_link_libraries(vecto-gltf-ring PRIVATE vecto_gltf_raster)
  target_compile_definitions(vecto-gltf-ring PRIVATE VECTO_GLTF_GENERAL_SCENE VECTO_GLTF_MATERIAL_DIRECTORY="${_gltf_material_dir}")
endif()
