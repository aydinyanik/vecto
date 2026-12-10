#pragma once
#include "solid_frame_input.hpp"
#include "solid/geometry/solid_mesh.hpp"
#include "vecto/core/content_fingerprint.hpp"
namespace vecto::solid {
[[nodiscard]] core::ContentFingerprint gltf_mesh_fingerprint(const SolidFrameObject&);
[[nodiscard]] Mesh make_gltf_mesh(const SolidFrameObject&);
[[nodiscard]] Material gltf_surface_material(const SolidFrameObject&,core::RenderingSpace);
}
