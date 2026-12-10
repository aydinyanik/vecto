#pragma once

#include <array>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace vecto::core {

enum class TransparencyBackground { checkerboard_light, checkerboard_dark, white, black };

[[nodiscard]] std::string_view transparency_background_name(TransparencyBackground value) noexcept;
[[nodiscard]] std::optional<TransparencyBackground> parse_transparency_background(std::string_view name) noexcept;

struct ObjectManagerViewSettings final {
  // Stable row keys distinguish shared Style/FX rows from their other occurrences.
  std::set<std::string> collapsed_rows;
  std::set<std::string> collapsed_tags;
  bool operator==(const ObjectManagerViewSettings&) const = default;
};

// The 3D Preview panel's view (docs/features/procedural-materials.md, section 10): the shown
// Material, its settings and its camera, restored when the file is opened again.
struct MaterialPreviewViewSettings final {
  std::string material;  // the shown Material's id; empty while none is shown
  std::string mesh{"builtin:2"};  // "builtin:<index>", "object:<id>" or "file"
  std::string mesh_file;  // the GLB or glTF file shown when mesh is "file"
  std::string display{"Lit"};
  std::string environment;  // the Environment choice's name; empty for the default
  std::string renderer{"filament"};  // "filament" or "path_tracer"
  double tiling{1};
  double dicing_rate{1};  // screen pixels per micro-edge of displaced meshes (shader-graph.md SG-007)
  double yaw{.6}, elevation{.35}, distance{5.5}, environment_angle{};
  std::array<double, 3> target{};
  bool operator==(const MaterialPreviewViewSettings&) const = default;
};

// File view metadata, separate from authored artwork, animation and undo history.
// An absent choice uses the application's last-selected background.
struct DocumentViewSettings final {
  std::optional<TransparencyBackground> transparency_background;
  ObjectManagerViewSettings object_manager{};
  std::optional<MaterialPreviewViewSettings> material_preview{};
  bool operator==(const DocumentViewSettings&) const = default;
};

}  // namespace vecto::core
