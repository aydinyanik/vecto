# 3D solids (docs/features/solids-3d.md).
# vecto_solid_geometry turns a filled path and its SolidIntent into a closed mesh. It is
# part of the model layer and always built.
add_library(vecto_solid_geometry STATIC
  src/solid/geometry/parametric_mesh.cpp
  src/solid/geometry/parametric_surface.cpp
  src/solid/geometry/parametric_sweep.cpp
  src/solid/geometry/parametric_convex.cpp
  src/solid/geometry/parametric_revolution.cpp
  src/solid/geometry/parametric_box.cpp
  src/solid/geometry/parametric_curves.cpp
  src/solid/geometry/parametric_solids.cpp
  src/solid/geometry/parametric_implicit.cpp
  src/solid/geometry/solid_extrude.cpp
  src/solid/geometry/mesh_wire_edges.cpp
  src/solid/geometry/solid_geometry.cpp
  src/solid/geometry/solid_surface.cpp
  src/solid/geometry/solid_surface_basis.cpp)
target_include_directories(vecto_solid_geometry PUBLIC include src)
target_link_libraries(vecto_solid_geometry PUBLIC vecto_model)
target_compile_features(vecto_solid_geometry PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(vecto_solid_geometry PRIVATE /W4 /permissive- /EHsc)
  set_property(TARGET vecto_solid_geometry PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
else()
  target_compile_options(vecto_solid_geometry PRIVATE -Wall -Wextra -Wpedantic)
endif()
# Editor commands measure solids exactly (catcher placement presets).
target_link_libraries(vecto_application PRIVATE vecto_solid_geometry)
# 3D particle Object emitters birth on Solid meshes (particles-3d.md 4.2). Same model layer;
# the static libraries depend on each other, which CMake links as one cycle.
target_link_libraries(vecto_model PRIVATE vecto_solid_geometry)

# vecto_solid_render is the OptiX/CUDA and Embree path tracer (renderer layer; no Qt
# or Skia). Linux x86_64 and Windows x64. Like the other SDK-backed options it is ON by
# default and configure fails with a hint when its verified SDK is missing; configure
# with -DVECTO_ENABLE_SOLID_RENDER=OFF to build without it. Other platforms skip it.
option(VECTO_ENABLE_SOLID_RENDER "Build the OptiX/Embree path tracer for 3D solids (Linux x86_64, Windows x64)" ON)
set(VECTO_HAS_SOLID_RENDER FALSE)
# Without the tracer, the Windows output context still needs the shared GPU budget (plain
# C++) and ExternalArtwork, which only names the export the tracer would import.
macro(_vecto_solid_render_unavailable)
  if(WIN32 AND TARGET vecto_linux_output_context)
    target_sources(vecto_linux_output_context PRIVATE src/solid/render/render_budget.cpp
      src/solid/render/external_artwork_unavailable.cpp)
  endif()
endmacro()
if(NOT VECTO_ENABLE_SOLID_RENDER)
  _vecto_solid_render_unavailable()
  return()
endif()
if(NOT CMAKE_SYSTEM_NAME MATCHES "^(Linux|Windows)$" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
  message(STATUS "3D path tracer unavailable: it is qualified on Linux x86_64 and Windows x64 only")
  _vecto_solid_render_unavailable()
  return()
endif()
if(WIN32 AND NOT VECTO_SOLID_SDK_DEFAULT)
  # Windows SDKs share .vecto-sdk-cache (cmake/linux_sdk.cmake sets the Linux default).
  if(DEFINED ENV{VECTO_SDK_CACHE})
    file(TO_CMAKE_PATH "$ENV{VECTO_SDK_CACHE}" _solid_cache)
  else()
    get_filename_component(_solid_cache "${CMAKE_SOURCE_DIR}/../.vecto-sdk-cache" ABSOLUTE)
  endif()
  set(VECTO_SOLID_SDK_DEFAULT "${_solid_cache}/installed/solid-lab") # tools/setup_solid.py
endif()
set(VECTO_SOLID_SDK "${VECTO_SOLID_SDK_DEFAULT}" CACHE PATH "Verified path-tracer SDK (tools/setup_solid.py)")
execute_process(COMMAND "${VECTO_PYTHON_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/setup_solid.py" --check
    --cache "${VECTO_SOLID_SDK}/../.."
  RESULT_VARIABLE _solid_check OUTPUT_QUIET ERROR_VARIABLE _solid_check_error)
if(NOT _solid_check EQUAL 0)
  message(FATAL_ERROR "The 3D path-tracer SDK is missing or unverified (${_solid_check_error}). "
    "Run python tools/setup_solid.py, or configure without it using -DVECTO_ENABLE_SOLID_RENDER=OFF. "
    "Configure never downloads dependencies.")
endif()
if(NOT TARGET vecto_image_io)
  message(FATAL_ERROR "The 3D path tracer decodes its HDR lighting with image I/O: enable VECTO_ENABLE_IMAGE_IO "
    "or configure with -DVECTO_ENABLE_SOLID_RENDER=OFF")
endif()
find_package(Threads REQUIRED)
include(GNUInstallDirs)

# Runtime files resolved next to the executable: the CPU Embree/oneTBB and OIDN
# libraries (loaded on first use; OIDN without its GPU plugins), the OptiX traversal
# PTX, the native CUDA shading fatbin and the studio lighting. Linux stages them in the
# build directory, which holds the executables. The Visual Studio generator puts each
# configuration's executables in <build>/<config>, so Windows stages them in
# <build>/solid-runtime and vecto-solid-runtime copies that beside the executables.
if(WIN32)
  set(_solid_stage "${CMAKE_BINARY_DIR}/solid-runtime")
  foreach(_lib embree4.dll tbb12.dll tbbmalloc.dll)
    configure_file("${VECTO_SOLID_SDK}/embree/bin/${_lib}" "${_solid_stage}/embree-cpu/${_lib}" COPYONLY)
  endforeach()
  set(_solid_oidn_runtime "${_solid_stage}/oidn-cpu")
  foreach(_lib OpenImageDenoise.dll OpenImageDenoise_core.dll OpenImageDenoise_device_cpu.dll tbb12.dll)
    configure_file("${VECTO_SOLID_SDK}/oidn/bin/${_lib}" "${_solid_oidn_runtime}/${_lib}" COPYONLY)
  endforeach()
  set(_solid_oidn_library "oidn-cpu/OpenImageDenoise.dll")
else()
  set(_solid_stage "${CMAKE_BINARY_DIR}")
  file(GLOB _solid_embree_runtime "${VECTO_SOLID_SDK}/embree/lib64/libembree4.so*"
    "${VECTO_SOLID_SDK}/embree/lib64/libtbb.so*" "${VECTO_SOLID_SDK}/embree/lib64/libtbbmalloc.so*")
  file(COPY ${_solid_embree_runtime} DESTINATION "${CMAKE_BINARY_DIR}/embree-cpu/lib")
  set(_solid_oidn_runtime "${CMAKE_BINARY_DIR}/oidn-cpu/lib")
  foreach(_lib libOpenImageDenoise.so.2.5.1 libOpenImageDenoise_core.so.2.5.1 libOpenImageDenoise_device_cpu.so.2.5.1)
    configure_file("${VECTO_SOLID_SDK}/oidn/lib/${_lib}" "${_solid_oidn_runtime}/${_lib}" COPYONLY)
  endforeach()
  file(GLOB _solid_oidn_tbb "${VECTO_SOLID_SDK}/oidn/lib/libtbb.so.12*")
  file(COPY ${_solid_oidn_tbb} DESTINATION "${_solid_oidn_runtime}")
  set(_solid_oidn_library "oidn-cpu/lib/libOpenImageDenoise.so.2.5.1")
endif()
foreach(_license LICENSE.txt third-party-programs.txt third-party-programs-oneTBB.txt)
  configure_file("${VECTO_SOLID_SDK}/oidn/doc/${_license}" "${_solid_oidn_runtime}/${_license}" COPYONLY)
endforeach()
# The bundled environment presets (src/solid/render/environment_presets.hpp; user-supplied
# panoramas, see the lab's NOTICES).
set(_solid_environment_presets fly-studio-03 fluorescent-lit-machinery-room neogothic-church-exterior
  rock-theatre-viewpoint)
foreach(_preset IN LISTS _solid_environment_presets)
  configure_file("${CMAKE_SOURCE_DIR}/assets/environment-presets/${_preset}_1K.exr"
    "${_solid_stage}/environment-presets/${_preset}_1K.exr" COPYONLY)
  install(FILES "${CMAKE_SOURCE_DIR}/assets/environment-presets/${_preset}_1K.exr"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/vecto/environment-presets")
endforeach()

# The OpenPBR BSDF is compiled into native CUDA shading at build time; OptiX compiles
# only the small traversal PTX at startup.
set(_solid_ptx "${_solid_stage}/solid_kernel.ptx")
set(_solid_shading "${_solid_stage}/solid_shading.fatbin")
set(_solid_openpbr "${CMAKE_BINARY_DIR}/openpbr-cuda")
set(_solid_nvcc "${VECTO_SOLID_SDK}/cuda/bin/nvcc${CMAKE_EXECUTABLE_SUFFIX}")
set(_solid_nvcc_command "${_solid_nvcc}")
set(_solid_nvcc_host)
if(MSVC)
  # nvcc runs a host cl.exe and parses its STL. CUDA 13.0 cannot parse the STL of MSVC
  # 14.5x (it asks for CUDA 13.2, which driver 581 cannot JIT), so the kernels use a
  # supported MSVC 14.4x (VS 2022 or its v143 toolset) with its own STL and the target
  # Windows SDK headers. Only the device code is compiled; nothing links against it.
  set(_solid_x86_programs "ProgramFiles(x86)")
  file(GLOB _solid_cuda_hosts LIST_DIRECTORIES true
    "$ENV{ProgramFiles}/Microsoft Visual Studio/*/*/VC/Tools/MSVC/14.4*"
    "$ENV{${_solid_x86_programs}}/Microsoft Visual Studio/*/*/VC/Tools/MSVC/14.4*")
  list(SORT _solid_cuda_hosts COMPARE NATURAL ORDER DESCENDING)
  set(_solid_cuda_host "")
  foreach(_candidate IN LISTS _solid_cuda_hosts)
    if(EXISTS "${_candidate}/bin/Hostx64/x64/cl.exe" AND EXISTS "${_candidate}/include/yvals_core.h")
      set(_solid_cuda_host "${_candidate}")
      break()
    endif()
  endforeach()
  if(NOT _solid_cuda_host)
    message(FATAL_ERROR "The 3D path tracer's CUDA 13.0 kernels need an MSVC 14.4x host compiler: install "
      "the VS 2022 Build Tools (MSVC v143) or configure with -DVECTO_ENABLE_SOLID_RENDER=OFF")
  endif()
  if(CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION)
    set(_solid_sdk_version "${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}")
  else()
    set(_solid_sdk_version "${CMAKE_SYSTEM_VERSION}")
  endif()
  set(_solid_sdk_include "$ENV{${_solid_x86_programs}}/Windows Kits/10/Include/${_solid_sdk_version}")
  if(NOT EXISTS "${_solid_sdk_include}/ucrt/stddef.h")
    message(FATAL_ERROR "Windows SDK headers for the CUDA kernels are missing: ${_solid_sdk_include}")
  endif()
  file(TO_NATIVE_PATH "${_solid_cuda_host}/include" _solid_host_include)
  file(TO_NATIVE_PATH "${_solid_sdk_include}" _solid_sdk_native)
  # nvcc takes the STL of the Visual Studio named by VSINSTALLDIR (set by vcvars for the
  # clang-cl presets) over INCLUDE, so the kernels must not see it.
  set(_solid_nvcc_command "${CMAKE_COMMAND}" -E env --unset=VSINSTALLDIR
    "INCLUDE=${_solid_host_include}$<SEMICOLON>${_solid_sdk_native}\\ucrt$<SEMICOLON>${_solid_sdk_native}\\shared$<SEMICOLON>${_solid_sdk_native}\\um"
    "${_solid_nvcc}")
  # /Zc:__cplusplus reports C++20 to the CUDA front end and GLM (its constexpr vectors).
  set(_solid_nvcc_host -ccbin "${_solid_cuda_host}/bin/Hostx64/x64" -Xcompiler=/Zc:__cplusplus)
  message(STATUS "3D path tracer CUDA host compiler: ${_solid_cuda_host}")
endif()
# OpenPBR's and GLM's asserts store __FILE__ in the kernels, which ship with the application.
# The kernel commands run in the build folder, so relative folders keep its path out.
cmake_path(RELATIVE_PATH _solid_openpbr BASE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
  OUTPUT_VARIABLE _solid_openpbr_include)
set(_solid_glm "${VECTO_SOLID_SDK}/glm")
cmake_path(RELATIVE_PATH _solid_glm BASE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
  OUTPUT_VARIABLE _solid_glm_include)
if(NOT _solid_glm_include)  # another drive
  set(_solid_glm_include "${_solid_glm}")
endif()
set(_solid_nvcc_includes -DGLM_FORCE_CTOR_INIT "-I${VECTO_SOLID_SDK}/optix/include" "-I${_solid_openpbr_include}" "-I${_solid_glm_include}"
  "-I${CMAKE_SOURCE_DIR}/include" "-I${CMAKE_SOURCE_DIR}/src")
add_custom_command(OUTPUT "${_solid_openpbr}/.ready"
  COMMAND "${VECTO_PYTHON_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/prepare_openpbr_cuda.py"
    "${VECTO_SOLID_SDK}/openpbr" "${_solid_openpbr}"
  DEPENDS tools/prepare_openpbr_cuda.py VERBATIM)
file(GLOB_RECURSE _solid_kernel_headers CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/solid/*.hpp")
# The Material graph interpreter (shader-graph.md 7.1) is compiled into the kernels too: an
# opcode or noise change must rebuild them, or the path tracer runs the old interpreter.
set(_solid_kernel_depends ${_solid_kernel_headers} include/vecto/color/rgb_space.hpp
  include/vecto/core/rendering_space.hpp include/vecto/core/lens_model.hpp
  include/vecto/core/shader_interpreter.hpp include/vecto/core/shader_program_opcodes.hpp
  include/vecto/core/shader_noise_volume.hpp include/vecto/core/shader_brick.hpp
  include/vecto/core/shader_flakes.hpp
  include/vecto/core/shader_camera.hpp
  include/vecto/core/shader_bevel.hpp)
# Visual Studio runs one project's custom rules one after another, so there each CUDA
# architecture is its own project (built in parallel), after the OpenPBR adapter's own
# project; a rule's output named by several projects would run once per project.
if(CMAKE_GENERATOR MATCHES "Visual Studio")
  set(_solid_kernel_projects TRUE)
  add_custom_target(vecto-solid-openpbr DEPENDS "${_solid_openpbr}/.ready")
else()
  set(_solid_kernel_projects FALSE)
  list(APPEND _solid_kernel_depends "${_solid_openpbr}/.ready")
endif()
add_custom_command(OUTPUT "${_solid_ptx}"
  COMMAND ${_solid_nvcc_command} --ptx -std=c++20 -O3 -arch=compute_75 --expt-relaxed-constexpr --Werror all-warnings
    ${_solid_nvcc_host} ${_solid_nvcc_includes} "${CMAKE_SOURCE_DIR}/src/solid/render/optix_kernel.cu" -o "${_solid_ptx}"
  DEPENDS src/solid/render/optix_kernel.cu ${_solid_kernel_depends} VERBATIM)
set(VECTO_SOLID_CUDA_ARCHITECTURES "75;80;86;89;90;100;120" CACHE STRING "Native CUDA shading architectures")
set(_solid_cubins)
set(_solid_images)
set(_solid_arch_targets)
foreach(_arch IN LISTS VECTO_SOLID_CUDA_ARCHITECTURES)
  set(_cubin "${CMAKE_BINARY_DIR}/solid_shading_sm_${_arch}.cubin")
  list(APPEND _solid_cubins "${_cubin}")
  list(APPEND _solid_images "--image3=kind=elf,sm=${_arch},file=${_cubin}")
  # Each architecture is one outer build job; nested compiler threads must not
  # multiply the facade's detected CPU budget.
  add_custom_command(OUTPUT "${_cubin}"
    COMMAND ${_solid_nvcc_command} --cubin -std=c++20 -O3 --threads 1 "-arch=sm_${_arch}" --expt-relaxed-constexpr
      --Werror all-warnings ${_solid_nvcc_host} ${_solid_nvcc_includes} "${CMAKE_SOURCE_DIR}/src/solid/render/shading_kernel.cu"
      -o "${_cubin}"
    DEPENDS src/solid/render/shading_kernel.cu ${_solid_kernel_depends} VERBATIM)
  if(_solid_kernel_projects)
    add_custom_target(vecto-solid-shading-sm${_arch} DEPENDS "${_cubin}")
    add_dependencies(vecto-solid-shading-sm${_arch} vecto-solid-openpbr)
    list(APPEND _solid_arch_targets vecto-solid-shading-sm${_arch})
  endif()
endforeach()
if(_solid_kernel_projects)
  # Bundling the architectures takes well under a second; it runs on every build.
  add_custom_target(vecto-solid-kernel
    COMMAND "${VECTO_SOLID_SDK}/cuda/bin/fatbinary${CMAKE_EXECUTABLE_SUFFIX}" --64 "--create=${_solid_shading}"
      ${_solid_images}
    DEPENDS "${_solid_ptx}" BYPRODUCTS "${_solid_shading}" VERBATIM)
  add_dependencies(vecto-solid-kernel vecto-solid-openpbr ${_solid_arch_targets})
else()
  add_custom_command(OUTPUT "${_solid_shading}"
    COMMAND "${VECTO_SOLID_SDK}/cuda/bin/fatbinary${CMAKE_EXECUTABLE_SUFFIX}" --64 "--create=${_solid_shading}" ${_solid_images}
    DEPENDS ${_solid_cubins} VERBATIM)
  add_custom_target(vecto-solid-kernel DEPENDS "${_solid_ptx}" "${_solid_shading}")
endif()
if(WIN32)
  # Beside the executables: <build>/<config> under Visual Studio, <build> itself under
  # Ninja (the clang-cl lane), where a <config> folder holds no executable at all.
  get_property(_solid_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
  if(_solid_multi_config)
    set(_solid_runtime_destination "${CMAKE_BINARY_DIR}/$<CONFIG>")
  else()
    set(_solid_runtime_destination "${CMAKE_BINARY_DIR}")
  endif()
  add_custom_target(vecto-solid-runtime
    COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different "${_solid_stage}" "${_solid_runtime_destination}"
    VERBATIM)
  add_dependencies(vecto-solid-runtime vecto-solid-kernel)
endif()

# Adaptive dicing plan (shader-graph.md SG-007): plain C++ and glm, shared by the path tracer
# and the Filament viewport (src/renderer/gltf/dicing_mesh.cpp) without linking either renderer.
add_library(vecto_solid_dicing STATIC src/solid/render/dicing_plan.cpp)
target_include_directories(vecto_solid_dicing PRIVATE include src)
target_include_directories(vecto_solid_dicing SYSTEM PUBLIC "${VECTO_SOLID_SDK}/glm")
target_compile_features(vecto_solid_dicing PUBLIC cxx_std_20)
target_compile_definitions(vecto_solid_dicing PUBLIC GLM_FORCE_CTOR_INIT)
if(MSVC)
  target_compile_options(vecto_solid_dicing PRIVATE /W4 /permissive- /EHsc)
  set_property(TARGET vecto_solid_dicing PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
else()
  target_compile_options(vecto_solid_dicing PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_library(vecto_solid_render STATIC
  src/solid/render/cpu_denoiser.cpp
  src/solid/render/cuda_artwork.cpp
  src/solid/render/dynamic_library.cpp
  src/solid/render/external_handle.cpp
  src/solid/render/cuda_openpbr_luts.cpp
  src/solid/render/cuda_wavefront.cpp
  src/solid/render/embree.cpp
  src/solid/render/environment_map.cpp
  src/solid/render/environment_presets.cpp
  src/solid/render/environment_cache.cpp
  src/solid/render/artwork_raster.cpp
  src/solid/render/host_artwork.cpp
  src/solid/render/offline_render.cpp
  src/solid/render/optix.cpp
  src/solid/render/ray_camera_view.cpp
  src/solid/render/runtime_files.cpp
  src/solid/render/layer_render_state.cpp
  src/solid/render/scheduler.cpp
  src/solid/render/scheduler_queue.cpp
  src/solid/render/render_identity.cpp
  src/solid/render/cpu_scene_state.cpp
  src/solid/render/cpu_film_state.cpp
  src/solid/render/gpu_scene_state.cpp
  src/solid/render/bevel_bvh.cpp
  src/solid/render/gpu_primary_replay.cpp
  src/solid/render/gpu_film_state.cpp
  src/solid/render/optix_state.cpp
  src/solid/render/optix_selection.cpp
  src/solid/render/solid_frame_identity.cpp
  src/solid/render/gltf_mesh_transport.cpp
  src/solid/render/gltf_material_transport.cpp
  src/solid/render/texture_conversion_identity.cpp
  src/solid/render/solid_frame_gather.cpp
  src/solid/render/primary_blend.cpp
  src/solid/render/solid_resource_store.cpp
  src/solid/render/render_budget.cpp
  src/solid/render/preview_memory.cpp
  src/solid/render/canvas_film.cpp
  src/solid/render/primary_replay.cpp
  src/solid/render/primary_composition.cpp
  src/solid/render/catcher_shadow_source.cpp
  src/solid/render/instance_batch_scene.cpp
  src/solid/render/displacement_groups.cpp
  src/solid/render/gpu_displacement.cpp
  src/solid/render/cpu_displacement.cpp
  src/solid/render/solid_scene_cache.cpp)
target_include_directories(vecto_solid_render PRIVATE include src)
target_include_directories(vecto_solid_render SYSTEM PUBLIC "${VECTO_SOLID_SDK}/glm")
target_include_directories(vecto_solid_render SYSTEM PRIVATE "${VECTO_SOLID_SDK}/openpbr"
  "${VECTO_SOLID_SDK}/optix/include" "${VECTO_SOLID_SDK}/cuda/include" "${VECTO_SOLID_SDK}/embree/include"
  "${VECTO_SOLID_SDK}/oidn/include")
target_link_libraries(vecto_solid_render PUBLIC vecto_solid_geometry vecto_solid_dicing Threads::Threads ${CMAKE_DL_LIBS}
  PRIVATE vecto::image_io)
target_compile_features(vecto_solid_render PUBLIC cxx_std_20)
# GLM value-initializes its vectors in every translation unit (OpenPBR requires it).
target_compile_definitions(vecto_solid_render PUBLIC GLM_FORCE_CTOR_INIT)
if(MSVC)
  target_compile_options(vecto_solid_render PRIVATE /W4 /permissive- /EHsc)
  target_compile_definitions(vecto_solid_render PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  set_property(TARGET vecto_solid_render PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
else()
  target_compile_options(vecto_solid_render PRIVATE -Wall -Wextra -Wpedantic)
endif()
target_compile_definitions(vecto_solid_render PRIVATE "VECTO_SOLID_OIDN=\"${_solid_oidn_library}\""
  "VECTO_SOLID_LIBDIR=\"${CMAKE_INSTALL_LIBDIR}\"" "VECTO_SOLID_DATADIR=\"${CMAKE_INSTALL_DATADIR}\"")
if(WIN32)
  add_dependencies(vecto_solid_render vecto-solid-runtime)
else()
  add_dependencies(vecto_solid_render vecto-solid-kernel)
endif()
install(FILES licenses/Cycles-Sampling-LICENSE.txt DESTINATION licenses)
if(WIN32)
  # Windows installs the runtimes beside the executable, as in the build tree.
  install(DIRECTORY "${_solid_stage}/embree-cpu" "${_solid_stage}/oidn-cpu" DESTINATION "${CMAKE_INSTALL_BINDIR}")
  install(FILES "${_solid_ptx}" "${_solid_shading}" DESTINATION "${CMAKE_INSTALL_BINDIR}")
else()
  # Installed layout read by src/solid/render/runtime_files.cpp: the dlopen'ed runtimes
  # keep their own lib/ directories (their RPATHs find oneTBB beside them).
  install(DIRECTORY "${CMAKE_BINARY_DIR}/embree-cpu" "${CMAKE_BINARY_DIR}/oidn-cpu"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/vecto" USE_SOURCE_PERMISSIONS)
  install(FILES "${_solid_ptx}" "${_solid_shading}" DESTINATION "${CMAKE_INSTALL_LIBDIR}/vecto")
endif()
set(_solid_licenses "${CMAKE_INSTALL_DATADIR}/vecto/licenses/solid")
file(GLOB _solid_oidn_notices "${VECTO_SOLID_SDK}/oidn/doc/third-party-programs*.txt")
install(FILES "${VECTO_SOLID_SDK}/oidn/doc/LICENSE.txt" ${_solid_oidn_notices} DESTINATION "${_solid_licenses}")
# Embree (Apache-2.0, like OIDN): prefixed because its notice names match OIDN's.
set(_solid_embree_doc "${VECTO_SOLID_SDK}/embree/share/doc/Embree_superbuild")
install(FILES "${_solid_embree_doc}/LICENSE.txt" DESTINATION "${_solid_licenses}" RENAME Embree-LICENSE.txt)
file(GLOB _solid_embree_notices "${_solid_embree_doc}/third-party-programs*.txt")
foreach(_notice IN LISTS _solid_embree_notices)
  get_filename_component(_notice_name "${_notice}" NAME)
  install(FILES "${_notice}" DESTINATION "${_solid_licenses}" RENAME "Embree-${_notice_name}")
endforeach()
install(FILES "${VECTO_SOLID_SDK}/openpbr/LICENSE" DESTINATION "${_solid_licenses}" RENAME OpenPBR-LICENSE.txt)
install(FILES "${VECTO_SOLID_SDK}/glm/copying.txt" DESTINATION "${_solid_licenses}" RENAME GLM-copying.txt)
install(FILES "${VECTO_SOLID_SDK}/optix/LICENSE.txt" DESTINATION "${_solid_licenses}" RENAME OptiX-LICENSE.txt)
set(VECTO_HAS_SOLID_RENDER TRUE)
if(WIN32 AND TARGET vecto_linux_output_context)
  # The output context's shared GPU budget and the artwork it exports to the tracer.
  target_link_libraries(vecto_linux_output_context PRIVATE vecto_solid_render)
endif()

# The canvas path tracer (src/ui/windows/product_canvas_path_tracer.cpp): its artwork
# planes and the real controller replace the stub built without the tracer.
# Final raster output traces 3D too (src/renderer/output_path_tracer.cpp).
if(TARGET vecto_output_renderer)
  target_sources(vecto_output_renderer PRIVATE src/renderer/skia_layer_3d_sources.cpp
    src/renderer/skia_layer_3d_body.cpp src/renderer/particles_3d_solid_casters.cpp)
  target_link_libraries(vecto_output_renderer PRIVATE vecto_solid_render)
  # Layer bodies export artwork through the Linux Vulkan interop.
  if(TARGET vecto_product_presenter)
    target_link_libraries(vecto_output_renderer PRIVATE vecto_product_presenter)
  endif()
  target_compile_definitions(vecto_output_renderer PRIVATE VECTO_HAS_SOLID_RENDER)
endif()
if(TARGET vecto_desktop_widgets)
  target_sources(vecto_desktop_widgets PRIVATE src/ui/windows/path_tracer_artwork.cpp
    src/ui/windows/path_tracer_worker.cpp src/ui/windows/layer_3d_export_frame.cpp)
  target_link_libraries(vecto_desktop_widgets PRIVATE vecto_solid_render)
  target_compile_definitions(vecto_desktop_widgets PRIVATE VECTO_HAS_SOLID_RENDER)
endif()
# The Windows 3D particle kernels build only with the tracer (cmake/renderer_effect_sources.cmake);
# the desktop offers Create > 3D Particles and the bridge's particle_create only then.
if(WIN32 AND TARGET Vecto)
  target_compile_definitions(Vecto PRIVATE VECTO_HAS_PARTICLES_3D)
endif()
