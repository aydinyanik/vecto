#pragma once
#include "vecto/core/gltf_frame.hpp"
#include "include/core/SkImage.h"
#include <vector>
class SkCanvas;
namespace vecto::solid {struct SolidMaterialArtwork;}
namespace vecto::renderer::gltf {
// Live requests only publish on the shared canvas context. Other contexts use
// explicit offline rendering and never receive a texture owned by the UI device.
[[nodiscard]] core::ResourceBudget::Usage canvas_budget_usage();
// Diagnostic snapshot for the current worker generation; accepted identifies the available image; sampled the last image supplied for drawing.
// `dicing`: displaced meshes are being diced for the current view (SG-007); a redraw follows.
struct CanvasFrameStatus {std::uint64_t requested{},accepted{},rendered{},sampled{};bool dicing{};};
[[nodiscard]] CanvasFrameStatus canvas_frame_status(const core::Uuid& owner);
// "Displacement detail limited by memory: 2.6 px" while the budget coarsens the Dicing Rate.
[[nodiscard]] std::string canvas_frame_notice(const core::Uuid& owner);
void shutdown_canvas(); // Explicit application/test shutdown; drains worker retirement.
// A private preview whose GltfFrame owner is no document image (the 3D Preview panel,
// procedural-materials.md 10). poll_gltf_frames() keeps its worker and reports nothing for it:
// the holder redraws until canvas_frame_status() shows the request accepted, reads errors
// here and releases the worker when it closes. UI thread.
void hold_canvas_frame(const core::Uuid& owner);
void release_canvas_frame(const core::Uuid& owner);
[[nodiscard]] std::string canvas_frame_error(const core::Uuid& owner);
// Live textures of a held frame's `artboard` bindings, keyed by the binding's `artboard`:
// Material channel captures rasterized on the canvas device (procedural-materials.md 10),
// imported by its Filament worker without a readback. The next canvas_image() of the frame
// renders with them. UI thread.
void set_canvas_frame_artwork(const core::Uuid& owner, std::vector<solid::SolidMaterialArtwork> artwork);
sk_sp<SkImage> canvas_image(SkCanvas&,std::shared_ptr<const core::GltfFrame>,bool interactive);
}
