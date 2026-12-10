#include "growth_control_details.hpp"
#include "vecto/core/document_intents.hpp"

namespace vecto::ui::windows {

bool growth_has_curve_inputs(const core::Document& document,
                                    const core::GenerateModifierIntent& owner) {
  auto pending = owner.children;
  std::unordered_set<std::string> visited;
  while (!pending.empty()) {
    const auto id = pending.back(); pending.pop_back();
    if (!visited.insert(id.text()).second) continue;
    const auto kind = document.node_kind(id);
    const auto* object = document.object_of(id);
    if (!kind || !object) continue;
    if (object->geometry_output == core::GeometryOutput::points_only) continue;
    if (const auto* instance = document.find_instance(id)) {
      pending.push_back(instance->source);
    } else if (*kind == core::NodeKind::generate_modifier) {
      const auto* generate = document.find_generate_modifier(id);
      if (core::is_growth_kind(generate->kind) ||
          generate->kind == core::GenerateModifierKind::connect_nearest ||
          generate->kind == core::GenerateModifierKind::point_loom) return true;
    } else {
      switch (*kind) {
        case core::NodeKind::group: case core::NodeKind::layout: case core::NodeKind::bend:
        case core::NodeKind::point_cloud: case core::NodeKind::point_generator:
        case core::NodeKind::field: case core::NodeKind::effector:
        case core::NodeKind::physics_force: case core::NodeKind::physics_constraint:
        case core::NodeKind::image: case core::NodeKind::paint_layer: break;
        default: return true;
      }
    }
    pending.insert(pending.end(), object->children.begin(), object->children.end());
  }
  return false;
}

std::ptrdiff_t growth_section_rank(std::string_view property) {
  static constexpr std::array<std::string_view, 11> order{
      "Input", "Network", "Growth", "Branching", "Walkers", "Differential",
      "Agents", "Trails", "Domain", "Output", ""};
  return std::ranges::find(order, core::growth_property_section(property)) - order.begin();
}

QString growth_tooltip(std::string_view property) {
  if (property == "growth.sample_spacing") return QStringLiteral("Input-curve sampling distance in local units. Native points are unchanged. Use Output cleanup to reduce generated segments.");
  if (property == "growth.optimize_output") return QStringLiteral("Remove duplicate/overlapping edges, fuse shared branch vertices, and simplify continuous chains while preserving junctions and sharp corners. Disable to inspect raw simulation segments.");
  if (property == "growth.fuse_distance") return QStringLiteral("Merge output vertices and overlapping linework within this local distance. 0 only joins exact shared positions. Does not change the simulation or its source points.");
  if (property == "growth.simplify_error") return QStringLiteral("Curve-fitting error in local units. Higher values use fewer segments. 0 keeps the piecewise-linear shape, removing only redundant straight-line points. Branch junctions and sharp corners remain fixed.");
  if (property == "growth.input_limit") return QStringLiteral("Maximum sampled input points. Input order is stable: cloud points, then curve contours.");
  if (property == "growth.start_index") return QStringLiteral("Zero-based input point. Shortest Path starts here; Space Colonization uses it as the root and the other points as attractors.");
  if (property == "growth.end_index") return QStringLiteral("Zero-based destination in the sampled input.");
  if (property == "growth.neighbors") return QStringLiteral("Connect each input point to this many nearest neighbors; routes use the resulting undirected graph.");
  if (property == "growth.max_edge") return QStringLiteral("Maximum allowed edge length. 0 means unlimited. Disconnected MST inputs produce a forest.");
  if (property == "growth.edge_cost") return QStringLiteral("Distance is multiplied by the average endpoint cost. Fields can favor or discourage regions.");
  if (property == "growth.iterations") return QStringLiteral("Deterministic simulation steps. Animate this to reveal growth. DLA launches one walker per step; Eden attempts one new cell.");
  if (property == "growth.seed") return QStringLiteral("Deterministic random sequence; identical inputs and settings reproduce the same result.");
  if (property == "growth.node_limit") return QStringLiteral("Maximum generated nodes or occupied cells, including the input seeds. Growth stops at this limit.");
  if (property == "growth.rate") return QStringLiteral("Local growth multiplier or attachment probability. 0 freezes growth in the region. Supports Fields.");
  if (property == "growth.step_size") return QStringLiteral("Motion per growth step in local units. DLA limits walk strides to the particle radius to avoid tunneling.");
  if (property == "growth.attraction_radius") return QStringLiteral("Attractors influence the nearest branch node within this radius. A root outside every attraction radius cannot grow.");
  if (property == "growth.kill_radius") return QStringLiteral("Remove attractors when a branch reaches this distance.");
  if (property == "growth.tropism_angle") return QStringLiteral("Directional growth bias in degrees. −90 points upward in canvas space.");
  if (property == "growth.tropism") return QStringLiteral("Strength of the directional bias relative to attractor directions.");
  if (property == "growth.particle_radius") return QStringLiteral("Aggregating particles touch at twice this radius. Output curves connect particle centers.");
  if (property == "growth.stickiness") return QStringLiteral("Probability of attaching when a random walker touches the aggregate.");
  if (property == "growth.walk_steps") return QStringLiteral("Maximum random-walk steps per launched particle. Unattached walkers are discarded.");
  if (property == "growth.launch_margin") return QStringLiteral("Distance from the current aggregate boundary to the walker launch circle.");
  if (property == "growth.split_length") return QStringLiteral("Insert a midpoint when an edge grows beyond this length, up to Node Limit.");
  if (property == "growth.repulsion_radius") return QStringLiteral("Neighborhood radius for point separation, across all input contours.");
  if (property == "growth.repulsion") return QStringLiteral("Point separation force. Combined with smoothing and capped by Step Length.");
  if (property == "growth.smoothing") return QStringLiteral("Pull each point toward the midpoint of its two contour neighbors.");
  if (property == "growth.closed_cloud") return QStringLiteral("Join the last native cloud point to the first, using authored point order. Curve contours keep their own open/closed topology.");
  if (property == "growth.pin_ends") return QStringLiteral("Keep the first and last points of open contours fixed during growth.");
  if (property == "growth.agent_count") return QStringLiteral("Agents start cyclically at input points with seeded headings; their recent trajectories become curves.");
  if (property == "growth.sensor_distance") return QStringLiteral("Distance ahead at which each agent samples the trail field.");
  if (property == "growth.sensor_angle") return QStringLiteral("Left/right sensor offset from the forward heading, in degrees.");
  if (property == "growth.turn_angle") return QStringLiteral("Steering angle toward the stronger trail, in degrees per step.");
  if (property == "growth.trail_length") return QStringLiteral("Recent positions retained per agent, within the shared 100,000-segment output limit.");
  if (property == "growth.deposit") return QStringLiteral("Trail deposited at each agent position per step.");
  if (property == "growth.decay") return QStringLiteral("Fraction of the trail evaporated per step.");
  if (property == "growth.diffusion") return QStringLiteral("Blend toward neighboring trail cells per step.");
  if (property == "growth.cell_size") return QStringLiteral("Local size of an Eden cell or Physarum trail cell. Physarum's grid is bounded to 256 × 256.");
  if (property == "growth.padding") return QStringLiteral("Add this margin around input bounds for the Physarum simulation domain. Agents turn at its boundary.");
  return {};
}

}  // namespace vecto::ui::windows
