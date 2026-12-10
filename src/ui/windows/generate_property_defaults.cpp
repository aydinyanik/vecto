#include "generate_property_defaults.hpp"

#include "../../application/generate_property_eligibility.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/fluid_intent.hpp"

namespace vecto::ui::windows {

QString maze_tooltip(std::string_view id) {
  if (id == "maze.solution_source") return QStringLiteral("Live maze-local winning path, including when Show Winning Line is off. Uses its own Stroke appearance and transform. Wrap in Trim to animate without regenerating maze walls.");
  if (id == "maze.cutters") return QStringLiteral("Pick a closed shape or a group of cutter shapes. A cutter group can live inside the Maze; its children cut the tiles instead of becoming maze input cells.");
  if (id == "maze.cut_mode") return QStringLiteral("Subtract removes cutter shapes to make holes. Keep Inside crops tiles to their combined outline. Boundary cells are clipped to a continuous usable border.");
  if (id == "maze.solution_smoothing") return QStringLiteral("Reduce zigzags on irregular tiles using safe line-of-sight shortcuts inside the carved corridor. 0 keeps the cell-center route; 1 removes the most jitter. Uncut square grids keep their orthogonal route.");
  if (id == "maze.border_stub_length") return QStringLiteral("Remove dangling wall chains attached to the outer or hole border up to this length in Maze-local units. Never removes the border itself. 0 disables cleanup.");
  if (id == "maze.layout") return QStringLiteral("Square Grid fits full cells inside shapes, preserving holes. Input Cells removes full shared walls of Delaunay triangles or gap-free Pattern Grid tiles.");
  if (id == "maze.algorithm") return QStringLiteral("Recursive Backtracker uses randomized depth-first search and favors long winding solutions. Automatic openings select the longest route between wide-enough exterior walls.");
  if (id == "maze.width" || id == "maze.height") return QStringLiteral("Rectangle fallback dimensions, used when the Maze has no input children.");
  if (id == "maze.cell_size") return QStringLiteral("Square cell spacing in generator-local units. Smaller cells make denser mazes. Input Cells uses the source tile sizes.");
  if (id == "maze.seed") return QStringLiteral("Deterministic random seed. Change it to generate a different maze with the same settings.");
  if (id == "maze.automatic_openings") return QStringLiteral("Choose the longest exterior-boundary solution automatically, avoiding tiny clipped edges. Drag the S/E canvas handles to switch to manual placement, or turn this off to edit the coordinates.");
  if (id == "maze.show_solution") return QStringLiteral("Show the winning route in red without changing the maze walls.");
  return QStringLiteral("Manual endpoint in Maze-local coordinates. Uses a wide-enough outer opening, or connects through the containing cutter/input hole when placed inside it. Also editable with the S/E canvas handles.");
}

QString repeat_tooltip(std::string_view id) {
  if (id == "repeat.iterations")
    return QStringLiteral("How many times the modifiers placed directly under Repeat run, in Object Manager order. "
                          "Use an Index Field set to Counts: Repeat Iterations to vary a parameter per iteration.");
  if (id == "repeat.mode")
    return QStringLiteral("From Source runs every iteration on the original children, so results differ only where "
                          "an iteration Field varies a parameter. Accumulate runs each iteration on the previous result.");
  if (id == "repeat.output")
    return QStringLiteral("All Iterations keeps every result as its own generated member for Effectors. "
                          "Last Only keeps the final result.");
  if (id == "repeat.draw_order")
    return QStringLiteral("Stacking of the iterations: Last Behind draws later iterations below earlier ones, so "
                          "growing outlines stay visible as bands. Last on Top draws them above. Draw Order can "
                          "sort them further.");
  return QStringLiteral("Also output the unmodified source children, ordered as the iteration before the first.");
}

std::optional<core::PropertyValue> generate_default_value(
    std::string_view id, std::optional<core::GenerateModifierKind> kind, bool granular) {
  using namespace core;
  struct Defaults final {
    Document document;
    std::vector<Uuid> generators;
    Uuid fluid, granular;
  };
  static const auto defaults = [] {
    Defaults result;
    const HierarchyTarget target{result.document.artboards().front().id};
    for (int index = 0; index <= static_cast<int>(GenerateModifierKind::transform); ++index)
      if (const auto value = static_cast<GenerateModifierKind>(index); value != GenerateModifierKind::cloner)
        result.generators.push_back(result.document.create_generate_modifier(value, target));
    for (const auto material : {FluidMaterial::liquid, FluidMaterial::granular}) {
      const auto owner = result.document.create_point_generator(target);
      auto fluid = default_fluid_intent(material);
      fluid.owner = owner;
      (void)result.document.physics.set_fluid(fluid);
      (material == FluidMaterial::granular ? result.granular : result.fluid) = owner;
    }
    return result;
  }();
  // Structural selectors have no descriptor.
  if (id == kGenerateKind) return std::string{generate_modifier_kind_name(GenerateModifierIntent{}.kind)};
  if (id == "particle.prototypes") return std::string{};
  const auto* definition = find_property_definition(id);
  const auto binding = bind_authored_property(id);
  if (!definition || !binding) return std::nullopt;
  const auto read = [&](const Uuid& owner) -> std::optional<PropertyValue> {
    const auto value = bound_value(binding, defaults.document, owner);
    return value ? presented_property_value(*definition, *value) : std::nullopt;
  };
  if (id.starts_with("fluid.")) return read(granular ? defaults.granular : defaults.fluid);
  const auto eligible = [&](const Uuid& owner) {
    const auto* generate = defaults.document.find_generate_modifier(owner);
    return generate && generate_property_eligible(*generate, id) && (!kind || generate->kind == *kind);
  };
  for (const auto& owner : defaults.generators)
    if (eligible(owner))
      if (auto value = read(owner)) return value;
  for (const auto& owner : defaults.generators)
    if (auto value = read(owner)) return value;
  return std::nullopt;
}

}  // namespace vecto::ui::windows
