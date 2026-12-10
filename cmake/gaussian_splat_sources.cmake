# Gaussian Splat capture decoding is platform and renderer independent.
target_sources(vecto_model PRIVATE
  src/document/gaussian_splat_intent.cpp
  src/document/splat_point_mask.cpp
  src/evaluation/gaussian_splat_frame.cpp
  src/evaluation/layer_3d_frame_lights.cpp
  src/splat/gltf_splat_decode.cpp
  src/splat/ply_compressed_decode.cpp
  src/splat/ply_decode.cpp
  src/splat/ply_layout.cpp
  src/splat/splat_file_decode.cpp
  src/splat/splat_pack.cpp
  src/splat/splat_point_filter.cpp
  src/splat/splat_relighting.cpp
  src/splat/spz_decode.cpp)

# `.spz` versions 1-3 are gzip streams: the verified static zlib of the OCIO SDK that the
# image codecs already use (image_io.cmake); version 4 uses the locked zstd.
target_include_directories(vecto_model SYSTEM PRIVATE "${VECTO_ZLIB_INCLUDE_DIR}")
target_link_libraries(vecto_model PRIVATE "${VECTO_ZLIB_LIBRARY}")

target_sources(vecto_model PRIVATE src/application/splat_property_definitions.cpp)

# Point commands (gaussian-splats.md section 12): point selection, Delete Points and Mesh.
target_sources(vecto_application PRIVATE
  src/application/spatial_similarity.cpp
  src/application/splat_mesh_job.cpp
  src/application/splat_point_commands.cpp
  src/application/surface_mesh_glb.cpp)
