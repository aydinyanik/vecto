# Immutable glTF source extraction and sampling are platform/renderer independent.
target_sources(vecto_model PRIVATE
  src/document/gltf_intent.cpp
  src/document/gltf_hierarchy.cpp
  src/document/surface_material.cpp
  src/document/shader_program_ref.cpp
  src/document/gltf_mapping.cpp
  src/document/surface_material_lifecycle.cpp
  src/document/surface_material_graphs.cpp
  src/document/surface_material_properties.cpp
  src/document/surface_material_codec.cpp
  src/document/gltf_time_map.cpp
  src/document/gltf_authored_properties.cpp
  src/gltf/cgltf.cpp
  src/gltf/import.cpp
  src/gltf/import_context.cpp
  src/gltf/import_meshes.cpp
  src/gltf/import_materials.cpp
  src/gltf/import_splats.cpp
  src/gltf/import_structure.cpp
  src/evaluation/gltf_sampling.cpp
  src/evaluation/gltf_bounds.cpp
  src/evaluation/gltf_camera.cpp
  src/evaluation/gltf_frame.cpp
  src/evaluation/material_field_map.cpp
  src/evaluation/gltf_spatial.cpp)
target_include_directories(vecto_model SYSTEM PRIVATE "${CMAKE_SOURCE_DIR}/vendor/cgltf")

target_link_libraries(vecto_model PUBLIC vecto_content_hash)

target_sources(vecto_model PRIVATE src/application/gltf_property_definitions.cpp)
