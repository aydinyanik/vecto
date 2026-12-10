#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace vecto::core {

// One shared grouping of modifiers and generators, used by the creation toolbar
// menus and the node-graph Add menu. Entry ids are hierarchy kinds
// ("modifier.generate.<kind>", "modifier.deformer.<kind>", "object.<kind>");
// graph_node names the dedicated graph node implementing the entry, when the
// graph does not expose the generic modifier node for it.
enum class ModifierMenuSection : std::uint8_t { modifiers, generators };

struct ModifierMenuGroup {
  std::string_view id, title, object_name;
  ModifierMenuSection section;
};

struct ModifierMenuEntry {
  std::string_view group, id, graph_node{};
  bool separator_before{};
};

inline constexpr std::array kModifierMenuGroups{
    ModifierMenuGroup{"deformation", "Deformation", "DeformationMenu", ModifierMenuSection::modifiers},
    ModifierMenuGroup{"path", "Path", "PathModifiersMenu", ModifierMenuSection::modifiers},
    ModifierMenuGroup{"structure", "Structure", "StructureModifiersMenu", ModifierMenuSection::modifiers},
    ModifierMenuGroup{"cloning", "Cloning & Layout", "CloningGeneratorsMenu", ModifierMenuSection::generators},
    ModifierMenuGroup{"shapes", "Shapes & Paths", "ShapeGeneratorsMenu", ModifierMenuSection::generators},
    ModifierMenuGroup{"points", "Points & Connections", "PointGeneratorsMenu", ModifierMenuSection::generators},
    ModifierMenuGroup{"images", "Patterns & Images", "ImageGeneratorsMenu", ModifierMenuSection::generators},
    ModifierMenuGroup{"motion", "Simulation & Motion", "MotionGeneratorsMenu", ModifierMenuSection::generators},
    ModifierMenuGroup{"growth", "Growth & Networks", "GrowthGeneratorsMenu", ModifierMenuSection::generators},
    ModifierMenuGroup{"games", "Games", "GameGeneratorsMenu", ModifierMenuSection::generators},
};

inline constexpr std::array kModifierMenuEntries{
    ModifierMenuEntry{"deformation", "modifier.generate.transform"},
    ModifierMenuEntry{"deformation", "modifier.deformer.bend", "bend", true},
    ModifierMenuEntry{"deformation", "modifier.deformer.twist"},
    ModifierMenuEntry{"deformation", "modifier.deformer.taper"},
    ModifierMenuEntry{"deformation", "modifier.deformer.bulge-pinch"},
    ModifierMenuEntry{"deformation", "modifier.deformer.inflate"},
    ModifierMenuEntry{"deformation", "modifier.deformer.wave"},
    ModifierMenuEntry{"deformation", "modifier.deformer.noise"},
    ModifierMenuEntry{"deformation", "modifier.deformer.curl"},
    ModifierMenuEntry{"deformation", "modifier.deformer.envelope", {}, true},
    ModifierMenuEntry{"deformation", "modifier.deformer.perspective"},
    ModifierMenuEntry{"deformation", "modifier.deformer.grid-warp"},
    ModifierMenuEntry{"deformation", "modifier.deformer.spline"},
    ModifierMenuEntry{"deformation", "modifier.deformer.fit-to-curve"},
    ModifierMenuEntry{"deformation", "modifier.deformer.circle-inversion"},
    ModifierMenuEntry{"deformation", "modifier.deformer.mobius"},
    ModifierMenuEntry{"deformation", "modifier.deformer.julia"},
    ModifierMenuEntry{"deformation", "modifier.deformer.spirograph"},
    ModifierMenuEntry{"deformation", "modifier.deformer.grid-snap", {}, true},
    ModifierMenuEntry{"deformation", "modifier.deformer.angle-snap"},
    ModifierMenuEntry{"deformation", "modifier.deformer.stroke-width"},
    ModifierMenuEntry{"deformation", "modifier.deformer.slice-extend"},
    ModifierMenuEntry{"deformation", "modifier.deformer.rig-binding", {}, true},
    ModifierMenuEntry{"path", "modifier.generate.path-offset", "path_offset"},
    ModifierMenuEntry{"path", "modifier.generate.path-outline"},
    ModifierMenuEntry{"path", "modifier.generate.rounding", "rounding"},
    ModifierMenuEntry{"path", "modifier.generate.vertex-bevel"},
    ModifierMenuEntry{"path", "modifier.generate.extend-curve"},
    ModifierMenuEntry{"path", "modifier.generate.trim", "trim_curve"},
    ModifierMenuEntry{"path", "modifier.generate.overlap-trim"},
    ModifierMenuEntry{"path", "modifier.generate.cross-cut"},
    ModifierMenuEntry{"path", "modifier.generate.subdivide", "subdivide", true},
    ModifierMenuEntry{"path", "modifier.generate.segmentize"},
    ModifierMenuEntry{"path", "modifier.generate.interpolate"},
    ModifierMenuEntry{"path", "modifier.generate.resampler", "resampler"},
    ModifierMenuEntry{"path", "modifier.generate.weld", "weld"},
    ModifierMenuEntry{"path", "modifier.generate.bridge", "bridge"},
    ModifierMenuEntry{"path", "modifier.generate.close-gaps", "close_gaps"},
    ModifierMenuEntry{"structure", "modifier.generate.symmetry", "symmetry"},
    ModifierMenuEntry{"structure", "modifier.generate.extrude"},
    ModifierMenuEntry{"structure", "modifier.generate.sdf-blend"},
    ModifierMenuEntry{"structure", "modifier.generate.grid-split"},
    ModifierMenuEntry{"structure", "modifier.generate.edge-highlight"},
    ModifierMenuEntry{"structure", "modifier.generate.flow-trails"},
    ModifierMenuEntry{"structure", "modifier.generate.triangulate", {}, true},
    ModifierMenuEntry{"structure", "modifier.generate.delaunay"},
    ModifierMenuEntry{"structure", "modifier.generate.convex-hull"},
    ModifierMenuEntry{"cloning", "modifier.generate.cloner", "cloner"},
    ModifierMenuEntry{"cloning", "modifier.generate.repeat"},
    ModifierMenuEntry{"cloning", "modifier.generate.packing"},
    ModifierMenuEntry{"cloning", "modifier.generate.circle-packing"},
    ModifierMenuEntry{"shapes", "object.boolean", "boolean_geometry"},
    ModifierMenuEntry{"shapes", "object.live-paint"},
    ModifierMenuEntry{"shapes", "object.blend", "blend_geometry"},
    ModifierMenuEntry{"shapes", "modifier.generate.morph"},
    ModifierMenuEntry{"shapes", "modifier.generate.bezier-handles"},
    ModifierMenuEntry{"points", "object.point-cloud"},
    ModifierMenuEntry{"points", "object.point-generator"},
    ModifierMenuEntry{"points", "modifier.generate.point-loom"},
    ModifierMenuEntry{"points", "modifier.generate.connect-nearest"},
    ModifierMenuEntry{"images", "object.pattern"},
    ModifierMenuEntry{"images", "modifier.generate.halftone"},
    ModifierMenuEntry{"images", "modifier.generate.speed-lines"},
    ModifierMenuEntry{"images", "modifier.generate.image_trace"},
    ModifierMenuEntry{"motion", "modifier.generate.automata", "automata"},
    ModifierMenuEntry{"motion", "modifier.generate.particle-system"},
    ModifierMenuEntry{"motion", "modifier.generate.trail"},
    ModifierMenuEntry{"growth", "modifier.generate.minimum-spanning-tree"},
    ModifierMenuEntry{"growth", "modifier.generate.shortest-path"},
    ModifierMenuEntry{"growth", "modifier.generate.space-colonization"},
    ModifierMenuEntry{"growth", "modifier.generate.diffusion-limited-aggregation"},
    ModifierMenuEntry{"growth", "modifier.generate.differential-growth"},
    ModifierMenuEntry{"growth", "modifier.generate.physarum"},
    ModifierMenuEntry{"growth", "modifier.generate.eden-growth"},
    ModifierMenuEntry{"games", "modifier.generate.maze"},
    ModifierMenuEntry{"games", "modifier.generate.maze-solution"},
    ModifierMenuEntry{"games", "modifier.generate.puzzle"},
};

// Index into kModifierMenuEntries of the entry whose id or graph node is `key`.
[[nodiscard]] constexpr std::size_t modifier_menu_entry_index(std::string_view key) noexcept {
  for (std::size_t i = 0; i < kModifierMenuEntries.size(); ++i)
    if (kModifierMenuEntries[i].id == key || (!kModifierMenuEntries[i].graph_node.empty() && kModifierMenuEntries[i].graph_node == key)) return i;
  return kModifierMenuEntries.size();
}

[[nodiscard]] constexpr const ModifierMenuGroup* modifier_menu_group(std::string_view id) noexcept {
  for (const auto& group : kModifierMenuGroups)
    if (group.id == id) return &group;
  return nullptr;
}

}  // namespace vecto::core
