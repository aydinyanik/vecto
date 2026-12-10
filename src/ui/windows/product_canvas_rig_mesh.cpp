#include "product_canvas.hpp"

#include "../../modifiers/puppet_plan.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>

// The posed mesh of a Mesh Rig Binding (docs/features/painting-and-animation.md §9),
// shown while the binding, its artwork or one of its Bones is selected.
namespace vecto::ui::windows {

void ProductCanvas::append_rig_mesh_overlay(renderer::CanvasOverlay& overlay) const {
  const auto& document = editor_.session.displayed_document();
  const auto& scene = editor_.frame.scene();
  const auto& selection = editor_.session.selection().ordered;
  const auto selected = [&](const core::Uuid& id) { return std::ranges::find(selection, id) != selection.end(); };
  std::vector<std::tuple<core::Uuid, std::shared_ptr<const core::PuppetPlan>, core::AffineTransform,
                         std::shared_ptr<const renderer::RigMeshOverlay>>> meshes;
  for (const auto& [id, plan] : scene.rig_mesh_plans) {
    const auto* bend = document.find_bend(id);
    if (!plan || !bend || bend->kind != core::DeformerKind::rig_binding ||
        bend->rig_binding.method != core::RigBindingMethod::mesh)
      continue;
    bool shown = selected(id) || std::ranges::any_of(bend->rig_binding.route, [&](const core::RigBindingBone& bone) {
      return selected(bone.bone);
    });
    for (auto node = document.parent_of(id); node && !shown; node = document.parent_of(*node)) shown = selected(*node);
    const auto world = document.world_matrix(id);
    if (!shown || !world) continue;
    std::shared_ptr<const renderer::RigMeshOverlay> mesh;
    for (const auto& [owner, cached_plan, matrix, cached] : rig_mesh_overlays_)
      if (owner == id && cached_plan == plan && matrix == *world) mesh = cached;
    if (!mesh) {
      auto made = std::make_shared<renderer::RigMeshOverlay>();
      for (const auto& part : plan->parts) {
        if (!part.mesh) continue;
        const auto base = std::uint32_t(made->points.size());
        for (const auto& p : part.pose.positions) made->points.push_back(core::transform_point(*world, p));
        std::vector<std::uint64_t> edges;
        for (const auto& t : part.mesh->triangles)
          for (int e = 0; e < 3; ++e) {
            const std::uint32_t first = t[std::size_t(e)];
            const std::uint32_t second = t[std::size_t((e + 1) % 3)];
            edges.push_back((std::uint64_t(std::min(first, second)) << 32) | std::max(first, second));
          }
        std::ranges::sort(edges);
        edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
        for (const auto edge : edges) {
          made->edges.push_back(base + std::uint32_t(edge >> 32));
          made->edges.push_back(base + std::uint32_t(edge & 0xFFFFFFFFu));
        }
      }
      mesh = std::move(made);
    }
    meshes.emplace_back(id, plan, *world, mesh);
    overlay.rig_meshes.push_back(mesh);
  }
  rig_mesh_overlays_ = std::move(meshes);
}
}  // namespace vecto::ui::windows
