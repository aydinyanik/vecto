#pragma once
// CPU planning for adaptive dicing (shader-graph.md SG-007 "Dicing"): edge factors from the
// base mesh and the dicing camera, edge splits, patch records and the micro-vertex and
// micro-triangle counts, all known before a renderer allocates anything. Both renderers use
// the same plan, so their outlines match. The pattern itself is in dicing.hpp.
#include "dicing.hpp"

#include <cstdint>
#include <vector>

namespace vecto::solid {

struct DicingCamera {
  glm::mat4 clip_from_world{1.0f};
  float film_width{1.0f};  // film pixels
  float film_height{1.0f};
  glm::vec3 position{0.0f}; // world space
  bool orthographic{false};
};

struct DicingInput {
  const glm::vec3* positions{}; // base mesh, local space; borrowed for the call
  std::uint32_t position_count{0};
  const std::uint32_t* indices{}; // three per triangle
  std::uint32_t index_count{0};
  // Every instance sharing this diced mesh; the finest one sets each edge factor. Empty
  // means one instance at the identity.
  std::vector<glm::mat4> world_from_local;
  DicingCamera camera{};
  float rate{1.0f};           // Dicing Rate, film pixels per micro-edge
  float offscreen_scale{4.0f}; // rate multiplier for edges outside the view
  std::uint32_t max_segments{kDicingMaxFactor};
  // Budget for the diced geometry; the rate is raised uniformly until the estimate fits.
  std::uint64_t byte_budget{~0ull};
  // What the renderer stores per micro-vertex (position + normal) and per micro-triangle
  // (indices, patch id, acceleration structure share); used only for the estimate.
  std::uint32_t bytes_per_micro_vertex{24};
  std::uint32_t bytes_per_micro_triangle{48};
};

struct DicingPlan {
  std::vector<std::uint32_t> welded_vertex; // per base vertex: its welded corner id
  std::vector<DicingCorner> corners;
  std::vector<DicingSide> sides;
  std::vector<DicingEdge> edges;
  std::vector<DicingPatch> patches;
  std::uint32_t edge_point_offset{0};     // == corners.size()
  std::uint32_t interior_point_offset{0}; // edge_point_offset + all edge points
  std::uint64_t micro_vertex_count{0};
  std::uint64_t micro_triangle_count{0};
  std::uint64_t estimated_bytes{0};
  float requested_rate{1.0f};
  float effective_rate{1.0f};
  bool limited_by_memory{false}; // effective_rate > requested_rate
  bool fits{true};               // false when even one segment per edge exceeds the budget

  // Borrows this plan's arrays; valid while the plan is alive and unchanged.
  [[nodiscard]] DicingView view() const;
};

[[nodiscard]] DicingPlan plan_dicing(const DicingInput& input);

// The plan expanded to an explicit micro-mesh, for the Embree tracer, Filament and tests.
struct DicingMicroMesh {
  std::vector<MicroVertexSource> vertices; // by global micro-vertex id
  std::vector<std::uint32_t> indices;      // three per micro-triangle
  std::vector<std::uint32_t> triangle_patch;
};

[[nodiscard]] DicingMicroMesh expand_dicing(const DicingPlan& plan);

// Undisplaced position of a barycentric point on a base triangle.
[[nodiscard]] glm::vec3 dicing_base_position(const DicingInput& input, std::uint32_t triangle,
                                             glm::vec3 barycentric);

} // namespace vecto::solid
