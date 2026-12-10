#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace vecto::core {

enum class PatternGridMode : std::uint8_t {
  triangular, diamond, hexagonal, isometric, rhombic, kite, hat,
  octagonal, cairo, brick, polar, voronoi, trihexagonal, snub_square, penrose
};
enum class PatternGridOutput : std::uint8_t { edges, cells };
enum class PatternGridClip : std::uint8_t { frame, whole_cells };
enum class BrickBond : std::uint8_t { stack, running, english, flemish, basket, herringbone, custom };
enum class RadialGridLines : std::uint8_t { both, rings, spokes };
enum class HatGridLines : std::uint8_t { tiles, kites, both };
enum class PatternGridIndex : std::uint8_t { pattern, tile_type, orientation, sequential };

// Authored parameters only; dimensions are primitive-local, before the object
// transform. Shared family controls retain their values across modes.
struct PatternGridIntent final {
  PatternGridMode mode{PatternGridMode::triangular};
  PatternGridOutput output{PatternGridOutput::edges};
  PatternGridClip clip{PatternGridClip::frame};
  double size{40.0}, aspect{1.0}, angle{60.0}, rotation{}, shear{};
  double offset_x{}, offset_y{}, gap_x{}, gap_y{}, jitter{};
  bool constrain_gaps{};
  std::uint32_t seed{1};
  double truncation{0.2928932188134524};
  BrickBond bond{BrickBond::running};
  double brick_ratio{2.0}, stagger{0.5};
  std::uint32_t repeat{3};
  double row_offset_1{}, row_offset_2{0.5}, row_offset_3{0.25}, row_offset_4{0.75};
  RadialGridLines radial_lines{RadialGridLines::both};
  std::uint32_t rings{8}, spokes{24};
  double inner{0.0}, sweep{360.0}, growth{}, twist{};
  std::uint32_t sites{80}, relaxation{}, depth{3};
  double distribution{1.0};
  HatGridLines hat_lines{HatGridLines::tiles};
  PatternGridIndex index_mode{PatternGridIndex::pattern};
  std::uint32_t color_groups{3};
  friend bool operator==(const PatternGridIntent&, const PatternGridIntent&) = default;
};

struct PatternGridProperty final {
  std::string_view id, label;
  double minimum, maximum, step;
  bool discrete, boolean;
  // Pipe-separated enum labels; counts have no choices and remain numeric fields.
  std::string_view choices;
  double (*read)(const PatternGridIntent&);
  void (*write)(PatternGridIntent&, double);
};

[[nodiscard]] std::span<const PatternGridProperty> pattern_grid_properties() noexcept;
[[nodiscard]] const PatternGridProperty* pattern_grid_property(std::string_view id) noexcept;
[[nodiscard]] bool valid_pattern_grid_value(const PatternGridProperty& property, double value) noexcept;
[[nodiscard]] bool valid_pattern_grid(const PatternGridIntent& intent) noexcept;
[[nodiscard]] bool pattern_grid_property_visible(std::string_view id, PatternGridMode mode) noexcept;
[[nodiscard]] bool pattern_grid_property_visible(std::string_view id, const PatternGridIntent& intent) noexcept;

// Disposable ranges in the evaluated closed-cell path, never authored topology.
struct PatternGridCell final {
  std::size_t first{}, end{};
  std::uint32_t index{}, count{1};
  // Logical mesh member before gap/clipping rejection; independent of palette slots.
  std::uint32_t id{};
};
struct PrimitiveIntent;
struct CanonicalPath;
struct PatternGridMember final {
  std::shared_ptr<const CanonicalPath> path;
  std::uint32_t index{}, count{1};
  // Intrinsic barcode colors use Zint's 1..8 palette; -1 keeps authored paint.
  int barcode_color{-1};
};
struct PrimitivePointFields;
// `points` (primitive_paths.hpp) reads the lattice transform and vertex variation per
// vertex and the gaps per cell.
[[nodiscard]] CanonicalPath make_pattern_grid_path(const PrimitiveIntent& primitive,
    std::vector<PatternGridCell>* members = nullptr, const PrimitivePointFields* points = nullptr);

} // namespace vecto::core
