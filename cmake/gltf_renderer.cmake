# Production renderer routing is independent of the optional technical probe.
option(VECTO_GLTF_RENDERER "Enable the pinned glTF renderer (Linux, Windows)" ${VECTO_BUILD_GLTF_NATIVE_PROBE})
set(PROBE_ROOT "${PROJECT_SOURCE_DIR}")
if(VECTO_GLTF_RENDERER)
  if(WIN32)
    # Configure only consumes the verified SDK lane; tools/setup_filament.py builds it.
    set(VECTO_FILAMENT_ROOT "$ENV{VECTO_SDK_CACHE}/installed/filament/filament-1.71.5-msvc-x64-static-release"
      CACHE PATH "Verified Filament SDK")
    if(NOT EXISTS "${VECTO_FILAMENT_ROOT}/vecto-filament-sdk.json")
      message(FATAL_ERROR "The glTF renderer SDK is not provisioned: run python tools/setup_filament.py --build")
    endif()
    find_program(_filament_python NAMES python python3 REQUIRED)
    execute_process(COMMAND "${_filament_python}" "${CMAKE_SOURCE_DIR}/tools/setup_filament.py"
      --check --prefix "${VECTO_FILAMENT_ROOT}" RESULT_VARIABLE _filament_check OUTPUT_QUIET ERROR_QUIET)
    if(NOT _filament_check EQUAL 0)
      message(FATAL_ERROR "Filament SDK failed provenance verification; run tools/setup_filament.py --check")
    endif()
    set(FILAMENT_SOURCE_DIR "${VECTO_FILAMENT_ROOT}/source")
    set(FILAMENT_BINARY_DIR "${VECTO_FILAMENT_ROOT}/lib")
    set(FILAMENT_MATC "${VECTO_FILAMENT_ROOT}/bin/matc.exe")
    set(_filament_archive_prefix "")
    set(_filament_archive_suffix ".lib")
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(_filament_archive_prefix "lib")
    set(_filament_archive_suffix ".a")
  else()
    message(FATAL_ERROR "glTF raster rendering is qualified on Linux and Windows only")
  endif()
  if(NOT EXISTS "${FILAMENT_SOURCE_DIR}/filament/include/filament/Engine.h" OR NOT EXISTS "${FILAMENT_MATC}")
    message(FATAL_ERROR "Provide the approved Filament v1.71.5 source, runtime and matc")
  endif()
  file(READ "${FILAMENT_SOURCE_DIR}/filament/backend/include/backend/platforms/VulkanPlatform.h" _filament_platform)
  if(NOT _filament_platform MATCHES "VkImageLayout initialLayout")
    message(FATAL_ERROR "Apply tools/gltf_probe/patch_import_layout.py to Filament v1.71.5 and rebuild its backend before configuring Vecto")
  endif()
  set(_archives)
  foreach(_name filament backend filaflat filabridge utils bluevk smol-v zstd filament-iblprefilter)
    file(GLOB_RECURSE _matches "${FILAMENT_BINARY_DIR}/${_filament_archive_prefix}${_name}${_filament_archive_suffix}")
    list(LENGTH _matches _count)
    if(NOT _count EQUAL 1)
      message(FATAL_ERROR "Expected exactly one matching Filament archive: ${_name}")
    endif()
    if(WIN32)
      # The SDK lane is built with its VMA names already private (COFF objects cannot be
      # renamed afterwards); tools/setup_filament.py verifies that before it writes the receipt.
      list(APPEND _archives ${_matches})
    elseif(_name STREQUAL "backend")
      # Skia embeds a different VMA ABI. Static archive resolution otherwise binds
      # Filament calls to Skia's allocator (including its C++ implementation).
      set(_isolated_backend "${CMAKE_BINARY_DIR}/gltf-runtime/libbackend-isolated.a")
      add_custom_command(OUTPUT "${_isolated_backend}"
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/gltf_probe/isolate_vma.py"
          --nm "${CMAKE_NM}" --objcopy "${CMAKE_OBJCOPY}" "${_matches}" "${_isolated_backend}"
        DEPENDS "${_matches}" "${PROJECT_SOURCE_DIR}/tools/gltf_probe/isolate_vma.py"
        VERBATIM)
      add_custom_target(vecto-gltf-runtime DEPENDS "${_isolated_backend}")
      list(APPEND _archives "${_isolated_backend}")
    else()
      list(APPEND _archives ${_matches})
    endif()
  endforeach()
  find_package(Threads REQUIRED)
endif()
if(VECTO_GLTF_RENDERER AND TARGET vecto_product_presenter AND TARGET vecto_image_io)
  add_library(vecto_gltf_raster STATIC
    "${PROBE_ROOT}/src/renderer/gltf/geometry.cpp"
    "${PROBE_ROOT}/src/renderer/gltf/materials.cpp"
    "${PROBE_ROOT}/src/renderer/gltf/reference_scene.cpp"
    "${PROBE_ROOT}/src/renderer/gltf/dicing_mesh.cpp"
    "${PROBE_ROOT}/src/renderer/gltf/dicing_scheduler.cpp")
  # Displacement dicing (shader-graph.md SG-007) shares the path tracer's CPU plan; without it
  # displaced meshes draw undiced.
  if(TARGET vecto_solid_dicing)
    target_link_libraries(vecto_gltf_raster PRIVATE vecto_solid_dicing)
    target_compile_definitions(vecto_gltf_raster PRIVATE VECTO_GLTF_DICING)
  endif()
  if(TARGET vecto-gltf-runtime)
    add_dependencies(vecto_gltf_raster vecto-gltf-runtime)
  endif()
  target_include_directories(vecto_gltf_raster PUBLIC "${PROBE_ROOT}/include" PRIVATE "${PROBE_ROOT}/src")
  target_include_directories(vecto_gltf_raster SYSTEM PRIVATE
    "${FILAMENT_SOURCE_DIR}/filament/include" "${FILAMENT_SOURCE_DIR}/filament/backend/include"
    "${FILAMENT_SOURCE_DIR}/libs/utils/include" "${FILAMENT_SOURCE_DIR}/libs/math/include"
    "${FILAMENT_SOURCE_DIR}/libs/filabridge/include" "${FILAMENT_SOURCE_DIR}/libs/geometry/include")
  file(GLOB_RECURSE _geometry_archive
    "${FILAMENT_BINARY_DIR}/${_filament_archive_prefix}geometry${_filament_archive_suffix}")
  list(LENGTH _geometry_archive _geometry_count)
  if(NOT _geometry_count EQUAL 1)
    message(FATAL_ERROR "Matching Filament geometry archive required")
  endif()
  if(WIN32)
    target_compile_options(vecto_gltf_raster PRIVATE /W4 /permissive- /EHsc)
    # Filament's headers select their Windows paths on WIN32, which CMake only defines
    # through its default flags (the MSVC presets clear those).
    target_compile_definitions(vecto_gltf_raster PUBLIC WIN32)
    # The Windows linkers resolve across archives in any order; utils needs Shlwapi.
    target_link_libraries(vecto_gltf_raster PUBLIC vecto_model vecto_image_io PRIVATE
      ${_geometry_archive} ${_archives} Shlwapi Threads::Threads)
  else()
    target_compile_options(vecto_gltf_raster PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(vecto_gltf_raster PUBLIC vecto_model vecto_image_io PRIVATE
      "-Wl,--start-group" ${_geometry_archive} ${_archives} "-Wl,--end-group" Threads::Threads ${CMAKE_DL_LIBS})
  endif()
  set(_gltf_material_dir "${CMAKE_BINARY_DIR}/gltf-materials")
  foreach(_shading lit unlit)
    foreach(_alpha opaque mask blend)
      set(_name "${_shading}_${_alpha}")
      set(_package "${_gltf_material_dir}/${_name}.filamat")
      add_custom_command(OUTPUT "${_package}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_gltf_material_dir}"
        COMMAND "${FILAMENT_MATC}" -p desktop -a vulkan -o "${_package}" "${PROBE_ROOT}/src/renderer/gltf/materials/${_name}.mat"
        DEPENDS "${PROBE_ROOT}/src/renderer/gltf/materials/${_name}.mat" "${FILAMENT_MATC}" VERBATIM)
      list(APPEND _gltf_material_packages "${_package}")
    endforeach()
  endforeach()
  foreach(_name primary_capture primary_clear artwork_conversion)
    set(_package "${_gltf_material_dir}/${_name}.filamat")
    add_custom_command(OUTPUT "${_package}"
      COMMAND "${CMAKE_COMMAND}" -E make_directory "${_gltf_material_dir}"
      COMMAND "${FILAMENT_MATC}" -p desktop -a vulkan -o "${_package}" "${PROBE_ROOT}/src/renderer/gltf/materials/${_name}.mat"
      DEPENDS "${PROBE_ROOT}/src/renderer/gltf/materials/${_name}.mat" "${FILAMENT_MATC}" VERBATIM)
    list(APPEND _gltf_material_packages "${_package}")
  endforeach()
  # Material graph packages (docs/features/shader-graph.md 7.3): generated from the opcode
  # table and the GLSL interpreter, since Filament materials cannot #include.
  set(_shader_graph_sources "${CMAKE_BINARY_DIR}/shader-graph-materials")
  set(_shader_graph_inputs
    "${PROBE_ROOT}/tools/shader_graph/generate_materials.py"
    "${PROBE_ROOT}/include/vecto/core/shader_program_opcodes.hpp"
    "${PROBE_ROOT}/src/renderer/gltf/shader_program.glsl"
    "${PROBE_ROOT}/src/renderer/gltf/shader_program_flakes.glsl"
    "${PROBE_ROOT}/src/renderer/gltf/shader_program_noise.glsl"
    "${PROBE_ROOT}/src/renderer/linux/particles_3d_kernels/field_program.glsl")
  foreach(_shading lit unlit)
    foreach(_alpha opaque mask blend)
      set(_name "shader_${_shading}_${_alpha}")
      set(_package "${_gltf_material_dir}/${_name}.filamat")
      add_custom_command(OUTPUT "${_package}"
        COMMAND "${Python3_EXECUTABLE}" "${PROBE_ROOT}/tools/shader_graph/generate_materials.py"
          "${PROBE_ROOT}/include/vecto/core/shader_program_opcodes.hpp"
          "${PROBE_ROOT}/src/renderer/gltf/shader_program.glsl"
          "${PROBE_ROOT}/src/renderer/linux/particles_3d_kernels/field_program.glsl" "${_shader_graph_sources}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_gltf_material_dir}"
        COMMAND "${FILAMENT_MATC}" -p desktop -a vulkan -o "${_package}" "${_shader_graph_sources}/${_name}.mat"
        DEPENDS ${_shader_graph_inputs} "${FILAMENT_MATC}" VERBATIM)
      list(APPEND _gltf_material_packages "${_package}")
    endforeach()
  endforeach()
  add_custom_target(vecto-gltf-materials DEPENDS ${_gltf_material_packages})
  add_dependencies(vecto_gltf_raster vecto-gltf-materials)
  # SG-000 (docs/features/shader-graph.md 7.3): throwaway interpreter probe and its gate
  # harness. Built only on request, never installed.
  if(WIN32)
    set(_sg000_package "${CMAKE_BINARY_DIR}/sg000-gate/sg000_probe.filamat")
    add_custom_command(OUTPUT "${_sg000_package}"
      COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/sg000-gate"
      COMMAND "${FILAMENT_MATC}" -p desktop -a vulkan -o "${_sg000_package}" "${PROBE_ROOT}/src/renderer/gltf/materials/sg000_probe.mat"
      COMMAND "${CMAKE_COMMAND}" -E copy "${_gltf_material_dir}/lit_opaque.filamat" "${CMAKE_BINARY_DIR}/sg000-gate/lit_opaque.filamat"
      DEPENDS "${PROBE_ROOT}/src/renderer/gltf/materials/sg000_probe.mat" "${_gltf_material_dir}/lit_opaque.filamat" "${FILAMENT_MATC}" VERBATIM)
    add_custom_target(vecto-sg000-probe-material DEPENDS "${_sg000_package}")
    add_executable(vecto-sg000-gate EXCLUDE_FROM_ALL "${PROBE_ROOT}/tools/shader_graph_gate/sg000_gate.cpp")
    add_dependencies(vecto-sg000-gate vecto-sg000-probe-material)
    target_include_directories(vecto-sg000-gate SYSTEM PRIVATE
      "${FILAMENT_SOURCE_DIR}/filament/include" "${FILAMENT_SOURCE_DIR}/filament/backend/include"
      "${FILAMENT_SOURCE_DIR}/libs/utils/include" "${FILAMENT_SOURCE_DIR}/libs/math/include"
      "${FILAMENT_SOURCE_DIR}/libs/filabridge/include" "${FILAMENT_SOURCE_DIR}/libs/bluevk/include")
    target_compile_definitions(vecto-sg000-gate PRIVATE WIN32)
    target_compile_options(vecto-sg000-gate PRIVATE /W4 /permissive- /EHsc)
    target_link_libraries(vecto-sg000-gate PRIVATE ${_archives} Shlwapi Psapi Threads::Threads)
  endif()
  target_sources(vecto_skia_renderer PRIVATE
    "${PROBE_ROOT}/src/renderer/gltf/vulkan_resources.cpp"
    "${PROBE_ROOT}/src/renderer/gltf/external_import.cpp"
    "${PROBE_ROOT}/src/renderer/gltf/canvas_bridge.cpp"
    "${PROBE_ROOT}/src/renderer/gltf/frame_platform.cpp"
    "${PROBE_ROOT}/src/renderer/gltf/artwork_import.cpp"
    "${PROBE_ROOT}/src/renderer/gltf/artwork_conversion.cpp"
    "${PROBE_ROOT}/src/renderer/gltf/render_session.cpp"
    "${PROBE_ROOT}/src/renderer/gltf/canvas_service.cpp")
  if(TARGET vecto_solid_render)
    target_sources(vecto_skia_renderer PRIVATE
      "${PROBE_ROOT}/src/renderer/gltf/layer_scene.cpp"
      "${PROBE_ROOT}/src/renderer/gltf/layer_environment.cpp"
      "${PROBE_ROOT}/src/renderer/gltf/catcher_shadow_images.cpp"
      "${PROBE_ROOT}/src/renderer/gltf/participant_capture.cpp"
      "${PROBE_ROOT}/src/renderer/gltf/layer_participant_resolve.cpp"
      "${PROBE_ROOT}/src/renderer/gltf/layer_lens_resolve.cpp"
      "${PROBE_ROOT}/src/renderer/gltf/card_partition.cpp"
      "${PROBE_ROOT}/src/renderer/gltf/layer_session.cpp"
      "${PROBE_ROOT}/src/renderer/gltf/layer_preview.cpp")
    target_link_libraries(vecto_skia_renderer PRIVATE vecto_solid_render)
    # GltfFrame environment presets (3D Preview panel) reuse the layer environment.
    target_compile_definitions(vecto_skia_renderer PRIVATE VECTO_GLTF_ENVIRONMENT)
  endif()
  target_include_directories(vecto_skia_renderer SYSTEM PRIVATE
    "${FILAMENT_SOURCE_DIR}/filament/include" "${FILAMENT_SOURCE_DIR}/filament/backend/include"
    "${FILAMENT_SOURCE_DIR}/libs/utils/include" "${FILAMENT_SOURCE_DIR}/libs/math/include"
    "${FILAMENT_SOURCE_DIR}/libs/iblprefilter/include"
    "${FILAMENT_SOURCE_DIR}/libs/filabridge/include" "${FILAMENT_SOURCE_DIR}/libs/bluevk/include")
  target_link_libraries(vecto_skia_renderer PRIVATE vecto_gltf_raster vecto_linux_output_context)
  target_compile_definitions(vecto_skia_renderer PRIVATE VECTO_GLTF_CANVAS)
  install(DIRECTORY "${_gltf_material_dir}/" DESTINATION "${CMAKE_INSTALL_BINDIR}/gltf-materials" COMPONENT gltf-runtime
    FILES_MATCHING PATTERN "*.filamat")
endif()

# A focused workflow executable shares the actual production window/startup.
# It does not depend on unrelated historical desktop smoke implementations.
if(TARGET vecto_desktop_widgets AND TARGET vecto_solid_render AND VECTO_GLTF_RENDERER)
  target_compile_definitions(vecto_desktop_widgets PRIVATE VECTO_GLTF_CANVAS)
  target_sources(vecto_desktop_widgets PRIVATE src/ui/windows/product_canvas_filament.cpp
    src/ui/windows/playback_layer_fill.cpp)
endif()
if(TARGET Vecto AND VECTO_GLTF_RENDERER)
  target_compile_definitions(Vecto PRIVATE VECTO_GLTF_CANVAS)
  get_property(_gltf_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
  if(_gltf_multi_config AND TARGET vecto-gltf-materials)
    # The renderer loads its packages from beside the executable, which a multi-config
    # generator places in a per-configuration folder.
    add_custom_command(TARGET Vecto POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_directory
      "${CMAKE_BINARY_DIR}/gltf-materials" "$<TARGET_FILE_DIR:Vecto>/gltf-materials")
  endif()
  add_executable(vecto-gltf-workflow EXCLUDE_FROM_ALL
    src/ui/windows/desktop_main.cpp src/ui/windows/gltf_workflow_entry.cpp
    src/ui/windows/gltf_workflow_smoke.cpp src/ui/windows/gltf_card_workflow.cpp
    src/ui/windows/gltf_particle_workflow.cpp src/ui/windows/gltf_alpha_workflow.cpp
    src/ui/windows/gltf_catcher_workflow.cpp src/ui/windows/gltf_lens_workflow.cpp src/ui/windows/gltf_performance_workflow.cpp src/ui/windows/gltf_participant_workflow.cpp)
  foreach(_property IN ITEMS INCLUDE_DIRECTORIES COMPILE_DEFINITIONS COMPILE_OPTIONS COMPILE_FEATURES
      LINK_LIBRARIES LINK_OPTIONS LINK_DIRECTORIES MSVC_RUNTIME_LIBRARY BUILD_RPATH)
    get_target_property(_value Vecto ${_property})
    if(_value)
      set_property(TARGET vecto-gltf-workflow PROPERTY ${_property} "${_value}")
    endif()
  endforeach()
  if(TARGET vecto_solid_render)
    target_link_libraries(vecto-gltf-workflow PRIVATE vecto_solid_render)
  endif()
  target_precompile_headers(vecto-gltf-workflow REUSE_FROM vecto_desktop_app)
  add_dependencies(vecto-gltf-workflow Vecto)
endif()

if(TARGET vecto_gltf_raster AND TARGET vecto-gltf-reference-tests)
  target_sources(vecto-gltf-reference-tests PRIVATE tests/gltf_filament_material_tests.cpp)
  target_link_libraries(vecto-gltf-reference-tests PRIVATE vecto_skia_renderer vecto_skia_binary vecto_gltf_raster vecto_solid_render)
  target_include_directories(vecto-gltf-reference-tests SYSTEM PRIVATE
    "${FILAMENT_SOURCE_DIR}/filament/include" "${FILAMENT_SOURCE_DIR}/filament/backend/include"
    "${FILAMENT_SOURCE_DIR}/libs/utils/include" "${FILAMENT_SOURCE_DIR}/libs/math/include"
    "${FILAMENT_SOURCE_DIR}/libs/filabridge/include" "${FILAMENT_SOURCE_DIR}/libs/bluevk/include")
  target_compile_definitions(vecto-gltf-reference-tests PRIVATE VECTO_FILAMENT_MATERIAL_TEST
    VECTO_GLTF_MATERIAL_DIRECTORY="${CMAKE_BINARY_DIR}/gltf-materials")
  add_test(NAME vecto.gltf.filament_material COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_SOURCE_DIR}/tests/gltf_filament_material_test.py" "$<TARGET_FILE:vecto-gltf-reference-tests>"
    "${CMAKE_BINARY_DIR}/gltf-material-test")
endif()

if(TARGET vecto_gltf_raster AND TARGET vecto-swatch-ui-tests)
  vecto_add_test_executable(vecto-material-panel-tests UI tests/material_panel_tests.cpp
    INCLUDES include src "${VECTO_SKIA_ROOT}"
    # The views reach the shared Vulkan presenter header; Windows has no system Vulkan
    # headers on the default include path.
    LIBS vecto_workspace_docks vecto_desktop_widgets vecto_audio_preview vecto_gltf_raster
      Vulkan::Headers)
  add_test(NAME vecto.material.panel COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_SOURCE_DIR}/tests/material_panel_test.py" "$<TARGET_FILE:vecto-material-panel-tests>"
    "${CMAKE_BINARY_DIR}/material-panel-evidence")
  set_tests_properties(vecto.material.panel PROPERTIES TIMEOUT 600)
endif()

# MAT-007: the 3D Preview panel renders the selected Material's channels in Filament.
if(TARGET vecto_gltf_raster AND TARGET vecto-swatch-ui-tests)
  vecto_add_test_executable(vecto-material-preview-tests UI tests/material_preview_tests.cpp
    INCLUDES include src "${VECTO_SKIA_ROOT}"
    LIBS vecto_workspace_docks vecto_desktop_widgets vecto_audio_preview vecto_gltf_raster
      Vulkan::Headers)
  # MAT-013: the test draws a channel capture through PathTracerArtwork (solid headers).
  if(TARGET vecto_solid_render)
    target_link_libraries(vecto-material-preview-tests PRIVATE vecto_solid_render)
  endif()
  add_test(NAME vecto.material.preview COMMAND vecto-material-preview-tests)
  set_tests_properties(vecto.material.preview PROPERTIES TIMEOUT 300)
endif()
