#include "vecto/core/document.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "transform_validation.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <memory>
#include <mutex>
#include <numbers>
#include <random>
#include <shared_mutex>
#include <sstream>
#include <unordered_map>

namespace vecto::core {
namespace {
std::uint64_t uuid_entropy() noexcept {
  static const std::uint64_t seed = [] {
    std::random_device random;
    return (static_cast<std::uint64_t>(random()) << 32U) ^ random();
  }();
  static std::atomic_uint64_t sequence{};
  std::uint64_t value = seed + sequence.fetch_add(1, std::memory_order_relaxed) +
                        0x9e3779b97f4a7c15ULL;
  value ^= value >> 30U; value *= 0xbf58476d1ce4e5b9ULL;
  value ^= value >> 27U; value *= 0x94d049bb133111ebULL;
  return value ^ (value >> 31U);
}
bool hex_digit(char value) noexcept {
  return (value >= '0' && value <= '9') || (value >= 'a' && value <= 'f') ||
         (value >= 'A' && value <= 'F');
}
using detail::finite_transform;

// Append-only id text storage. Texts live in fixed chunks that never move, so
// text() reads a published entry without locking; interning takes a shared lock
// for known texts and an exclusive one to append.
class UuidTable {
public:
  static UuidTable& instance() {
    static auto* table = new UuidTable;  // Never destroyed: ids may be read during static teardown.
    return *table;
  }
  std::uint32_t intern(std::string_view text) {
    {
      const std::shared_lock lock(mutex_);
      if (const auto found = handles_.find(text); found != handles_.end()) return found->second;
    }
    const std::unique_lock lock(mutex_);
    if (const auto found = handles_.find(text); found != handles_.end()) return found->second;
    const auto handle = next_++;
    if (handle == kChunkSize * kChunks) std::abort();
    auto& chunk = chunks_[handle >> kChunkBits];
    auto* entries = chunk.load(std::memory_order_relaxed);
    if (!entries) {
      owned_.push_back(std::make_unique<std::string[]>(kChunkSize));
      entries = owned_.back().get();
      chunk.store(entries, std::memory_order_release);
    }
    auto& stored = entries[handle & (kChunkSize - 1)];
    stored.assign(text);
    handles_.emplace(stored, handle);
    return handle;
  }
  const std::string& text(std::uint32_t handle) const noexcept {
    return chunks_[handle >> kChunkBits].load(std::memory_order_acquire)[handle & (kChunkSize - 1)];
  }

private:
  static constexpr std::uint32_t kChunkBits = 12, kChunkSize = 1U << kChunkBits, kChunks = 1U << 16;
  UuidTable() = default;
  std::array<std::atomic<std::string*>, kChunks> chunks_{};
  std::vector<std::unique_ptr<std::string[]>> owned_;
  std::unordered_map<std::string_view, std::uint32_t> handles_;
  mutable std::shared_mutex mutex_;
  std::uint32_t next_{1};  // Handle 0 is the empty id.
};
}  // namespace

Uuid::Uuid(std::string_view text) : handle_(text.empty() ? 0 : UuidTable::instance().intern(text)) {}

const std::string& Uuid::text() const noexcept {
  static const std::string empty;
  return handle_ ? UuidTable::instance().text(handle_) : empty;
}

bool LockScopes::contains(LockScope scope) const noexcept {
  if (scope == LockScope::none) return false;
  return (bits & static_cast<std::uint8_t>(scope)) != 0 ||
         (bits & static_cast<std::uint8_t>(LockScope::full_branch)) != 0;
}
void LockScopes::set(LockScope scope, bool enabled) noexcept {
  const auto mask = static_cast<std::uint8_t>(scope);
  bits = enabled ? static_cast<std::uint8_t>(bits | mask)
                 : static_cast<std::uint8_t>(bits & ~mask);
}

Uuid make_uuid_v7() {
  std::array<std::uint8_t, 16> bytes{};
  const auto milliseconds = static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::system_clock::now().time_since_epoch()).count());
  for (int index = 5; index >= 0; --index) bytes[static_cast<std::size_t>(index)] =
      static_cast<std::uint8_t>(milliseconds >> (8U * (5U - index)));
  const auto first = uuid_entropy(), second = uuid_entropy();
  for (std::size_t index = 6; index < 16; ++index) bytes[index] =
      static_cast<std::uint8_t>((index < 8 ? first : second) >> ((index % 8U) * 8U));
  bytes[6] = static_cast<std::uint8_t>((bytes[6] & 0x0fU) | 0x70U);
  bytes[8] = static_cast<std::uint8_t>((bytes[8] & 0x3fU) | 0x80U);
  std::ostringstream stream;
  stream << std::hex << std::setfill('0');
  for (std::size_t index = 0; index < bytes.size(); ++index) {
    if (index == 4 || index == 6 || index == 8 || index == 10) stream << '-';
    stream << std::setw(2) << static_cast<unsigned>(bytes[index]);
  }
  return Uuid{stream.str()};
}

bool is_uuid_v7(std::string_view value) noexcept {
  if (value.size() != 36 || value[8] != '-' || value[13] != '-' ||
      value[18] != '-' || value[23] != '-' || value[14] != '7' ||
      std::string_view("89abAB").find(value[19]) == std::string_view::npos) return false;
  for (std::size_t index = 0; index < value.size(); ++index) {
    if (index == 8 || index == 13 || index == 18 || index == 23) continue;
    if (!hex_digit(value[index])) return false;
  }
  return true;
}

bool is_finite(double value) noexcept { return std::isfinite(value); }

std::string color_hex(Color color) {
  color = color_in_space(color, ColorSpace::srgb);
  std::ostringstream stream;
  stream << '#' << std::uppercase << std::hex << std::setfill('0') << std::setw(2)
         << static_cast<unsigned>(sdr_byte(color.red)) << std::setw(2)
         << static_cast<unsigned>(sdr_byte(color.green)) << std::setw(2)
         << static_cast<unsigned>(sdr_byte(color.blue));
  if (color.alpha != 1.0) stream << std::setw(2) << static_cast<unsigned>(sdr_byte(color.alpha));
  return stream.str();
}

std::optional<Color> parse_color_hex(std::string_view value) noexcept {
  if ((value.size() != 7 && value.size() != 9) || value.front() != '#') return std::nullopt;
  auto component = [&](std::size_t offset) -> std::optional<std::uint8_t> {
    if (!hex_digit(value[offset]) || !hex_digit(value[offset + 1])) return std::nullopt;
    try { return static_cast<std::uint8_t>(
        std::stoul(std::string(value.substr(offset, 2)), nullptr, 16)); }
    catch (...) { return std::nullopt; }
  };
  const auto red = component(1), green = component(3), blue = component(5);
  const auto alpha = value.size() == 9 ? component(7)
      : std::optional<std::uint8_t>{static_cast<std::uint8_t>(255)};
  if (!red || !green || !blue || !alpha) return std::nullopt;
  return Color{*red, *green, *blue, *alpha};
}

AffineTransform affine_from(const TransformIntent& value) noexcept {
  if (value.animation_space || !value.prefixes.empty()) {
    TransformIntent local;
    local.position = value.position; local.rotation = value.rotation;
    local.scale = value.scale; local.origin = value.origin; local.affine = value.affine;
    return compose(transform_input_matrix(value), affine_from(local));
  }
  if (value.affine) {
    return {(*value.affine)[0], (*value.affine)[1], (*value.affine)[2],
            (*value.affine)[3], (*value.affine)[4], (*value.affine)[5]};
  }
  const double radians = value.rotation * std::numbers::pi / 180.0;
  const double cosine = std::cos(radians), sine = std::sin(radians);
  AffineTransform result{cosine * value.scale.x, sine * value.scale.x,
                         -sine * value.scale.y, cosine * value.scale.y};
  result.tx = value.position.x - result.a * value.origin.x - result.c * value.origin.y;
  result.ty = value.position.y - result.b * value.origin.x - result.d * value.origin.y;
  return result;
}
AffineTransform compose(AffineTransform parent, AffineTransform local) noexcept {
  return {parent.a * local.a + parent.c * local.b, parent.b * local.a + parent.d * local.b,
          parent.a * local.c + parent.c * local.d, parent.b * local.c + parent.d * local.d,
          parent.a * local.tx + parent.c * local.ty + parent.tx,
          parent.b * local.tx + parent.d * local.ty + parent.ty};
}
std::optional<AffineTransform> inverse(AffineTransform value) noexcept {
  const double determinant = value.a * value.d - value.b * value.c;
  if (!is_finite(determinant) || std::abs(determinant) <= 1.0e-12) return std::nullopt;
  const double reciprocal = 1.0 / determinant;
  AffineTransform result{value.d * reciprocal, -value.b * reciprocal,
                         -value.c * reciprocal, value.a * reciprocal};
  result.tx = -(result.a * value.tx + result.c * value.ty);
  result.ty = -(result.b * value.tx + result.d * value.ty);
  return result;
}
Point transform_point(AffineTransform value, Point point) noexcept {
  return {value.a * point.x + value.c * point.y + value.tx,
          value.b * point.x + value.d * point.y + value.ty};
}
std::optional<TransformIntent> decompose(AffineTransform value, Point origin) noexcept {
  const double scale_x = std::hypot(value.a, value.b);
  if (!is_finite(scale_x) || scale_x <= 1.0e-12) return std::nullopt;
  const double determinant = value.a * value.d - value.b * value.c;
  const double scale_y = determinant / scale_x;
  if (!is_finite(scale_y) || std::abs(scale_y) <= 1.0e-12) return std::nullopt;
  const double cosine = value.a / scale_x, sine = value.b / scale_x;
  const double tolerance = 1.0e-8 * std::max({1.0, std::abs(value.c), std::abs(value.d)});
  TransformIntent result;
  result.rotation = std::atan2(sine, cosine) * 180.0 / std::numbers::pi;
  result.scale = {scale_x, scale_y}; result.origin = origin;
  result.position = {value.tx + value.a * origin.x + value.c * origin.y,
                     value.ty + value.b * origin.x + value.d * origin.y};
  if (std::abs(value.c + sine * scale_y) > tolerance ||
      std::abs(value.d - cosine * scale_y) > tolerance) {
    result.affine = std::array<double, 6>{value.a, value.b, value.c, value.d,
                                          value.tx, value.ty};
  }
  return finite_transform(result) ? std::optional<TransformIntent>{result} : std::nullopt;
}

std::string_view visibility_name(Visibility value) noexcept {
  switch (value) {
    case Visibility::inherit: return "inherit";
    case Visibility::on: return "on";
    case Visibility::off: return "off";
  }
  return "inherit";
}
std::optional<Visibility> parse_visibility(std::string_view value) noexcept {
  if (value == "inherit") return Visibility::inherit;
  if (value == "on") return Visibility::on;
  if (value == "off") return Visibility::off;
  return std::nullopt;
}

std::string_view bend_axis_name(BendAxis value) noexcept {
  return value == BendAxis::horizontal ? "horizontal" : "vertical";
}

std::optional<BendAxis> parse_bend_axis(std::string_view value) noexcept {
  if (value == "horizontal") return BendAxis::horizontal;
  if (value == "vertical") return BendAxis::vertical;
  return std::nullopt;
}

std::string_view bend_mode_name(BendMode value) noexcept {
  return value == BendMode::limited ? "limited" : "unlimited";
}

std::optional<BendMode> parse_bend_mode(std::string_view value) noexcept {
  if (value == "limited") return BendMode::limited;
  if (value == "unlimited") return BendMode::unlimited;
  return std::nullopt;
}

std::string_view spline_fit_mode_name(SplineFitMode value) noexcept {
  return value == SplineFitMode::keep_size ? "keep-size" : "stretch";
}

std::optional<SplineFitMode> parse_spline_fit_mode(std::string_view value) noexcept {
  if (value == "stretch") return SplineFitMode::stretch;
  if (value == "keep-size") return SplineFitMode::keep_size;
  return std::nullopt;
}

std::string_view spline_boundary_mode_name(SplineBoundaryMode value) noexcept {
  return value == SplineBoundaryMode::extend ? "extend" : "clamp";
}

std::optional<SplineBoundaryMode> parse_spline_boundary_mode(std::string_view value) noexcept {
  if (value == "extend") return SplineBoundaryMode::extend;
  if (value == "clamp") return SplineBoundaryMode::clamp;
  return std::nullopt;
}

std::string_view deformer_kind_name(DeformerKind value) noexcept {
  switch (value) {
    case DeformerKind::bend: return "bend";
    case DeformerKind::wave: return "wave";
    case DeformerKind::twist: return "twist";
    case DeformerKind::taper: return "taper";
    case DeformerKind::envelope: return "envelope";
    case DeformerKind::perspective: return "perspective";
    case DeformerKind::grid_warp: return "grid-warp";
    case DeformerKind::noise: return "noise";
    case DeformerKind::spline: return "spline";
    case DeformerKind::curl: return "curl";
    case DeformerKind::bulge_pinch: return "bulge-pinch";
    case DeformerKind::circle_inversion: return "circle-inversion";
    case DeformerKind::mobius: return "mobius";
    case DeformerKind::julia: return "julia";
    case DeformerKind::spirograph: return "spirograph";
    case DeformerKind::stroke_width: return "stroke-width";
    case DeformerKind::grid_snap: return "grid-snap";
    case DeformerKind::inflate: return "inflate";
    case DeformerKind::angle_snap: return "angle-snap";
    case DeformerKind::slice_extend: return "slice-extend";
    case DeformerKind::fit_curve: return "fit-to-curve";
    case DeformerKind::rig_binding: return "rig-binding";
  }
  return "bend";
}

std::optional<DeformerKind> parse_deformer_kind(std::string_view value) noexcept {
  if (value == "bend") return DeformerKind::bend;
  if (value == "wave") return DeformerKind::wave;
  if (value == "twist") return DeformerKind::twist;
  if (value == "taper") return DeformerKind::taper;
  if (value == "envelope") return DeformerKind::envelope;
  if (value == "perspective") return DeformerKind::perspective;
  if (value == "grid-warp" || value == "grid_warp") return DeformerKind::grid_warp;
  if (value == "noise") return DeformerKind::noise;
  if (value == "spline") return DeformerKind::spline;
  if (value == "curl") return DeformerKind::curl;
  if (value == "bulge-pinch" || value == "bulge_pinch" || value == "bulge")
    return DeformerKind::bulge_pinch;
  if (value == "circle-inversion") return DeformerKind::circle_inversion;
  if (value == "mobius") return DeformerKind::mobius;
  if (value == "julia") return DeformerKind::julia;
  if (value == "spirograph") return DeformerKind::spirograph;
  if (value == "stroke-width") return DeformerKind::stroke_width;
  if (value == "grid-snap") return DeformerKind::grid_snap;
  if (value == "inflate") return DeformerKind::inflate;
  if (value == "angle-snap") return DeformerKind::angle_snap;
  if (value == "slice-extend") return DeformerKind::slice_extend;
  if (value == "fit-to-curve") return DeformerKind::fit_curve;
  if (value == "rig-binding") return DeformerKind::rig_binding;
  return std::nullopt;
}

std::string_view deformer_targets_name(DeformerTargets value) noexcept {
  switch (value) {
    case DeformerTargets::geometry: return "geometry";
    case DeformerTargets::material: return "material";
    case DeformerTargets::geometry_and_material: return "geometry-and-material";
  }
  return "geometry";
}

std::optional<DeformerTargets> parse_deformer_targets(
    std::string_view value) noexcept {
  if (value == "geometry") return DeformerTargets::geometry;
  if (value == "material") return DeformerTargets::material;
  if (value == "geometry-and-material")
    return DeformerTargets::geometry_and_material;
  return std::nullopt;
}

DeformerTargets default_deformer_targets(DeformerKind kind) noexcept {
  switch (kind) {
    case DeformerKind::bend:
    case DeformerKind::twist:
    case DeformerKind::taper:
    case DeformerKind::envelope:
    case DeformerKind::perspective:
    case DeformerKind::grid_warp:
    case DeformerKind::bulge_pinch:
    case DeformerKind::circle_inversion:
    case DeformerKind::mobius:
    case DeformerKind::julia:
    case DeformerKind::fit_curve:
    case DeformerKind::rig_binding:
      return DeformerTargets::geometry_and_material;
    case DeformerKind::spline:
    case DeformerKind::wave:
    case DeformerKind::noise:
    case DeformerKind::curl:
      return DeformerTargets::geometry;
    case DeformerKind::spirograph:
    case DeformerKind::stroke_width:
    case DeformerKind::grid_snap:
    case DeformerKind::inflate:
    case DeformerKind::angle_snap:
    case DeformerKind::slice_extend:
      return DeformerTargets::geometry;
  }
  return DeformerTargets::geometry;
}

bool deformer_targets_geometry(DeformerTargets value) noexcept {
  return value != DeformerTargets::material;
}

bool deformer_targets_material(DeformerTargets value) noexcept {
  return value != DeformerTargets::geometry;
}

std::string_view deformer_space_mode_name(DeformerSpaceMode value) noexcept {
  switch (value) {
    case DeformerSpaceMode::along_curve: return "along-curve";
    case DeformerSpaceMode::field_2d: return "field-2d";
    case DeformerSpaceMode::radial: return "radial";
    case DeformerSpaceMode::angular: return "angular";
  }
  return "along-curve";
}

std::optional<DeformerSpaceMode> parse_deformer_space_mode(
    std::string_view value) noexcept {
  if (value == "along-curve") return DeformerSpaceMode::along_curve;
  if (value == "field-2d") return DeformerSpaceMode::field_2d;
  if (value == "radial") return DeformerSpaceMode::radial;
  if (value == "angular") return DeformerSpaceMode::angular;
  return std::nullopt;
}

bool deformer_has_material_point_map(const BendIntent& value) noexcept {
  switch (value.kind) {
    case DeformerKind::bend:
    case DeformerKind::twist:
    case DeformerKind::taper:
    case DeformerKind::envelope:
    case DeformerKind::perspective:
    case DeformerKind::grid_warp:
    case DeformerKind::spline:
    case DeformerKind::bulge_pinch:
    case DeformerKind::circle_inversion:
    case DeformerKind::mobius:
    case DeformerKind::julia:
    case DeformerKind::fit_curve:
    case DeformerKind::rig_binding:
      return true;
    case DeformerKind::wave:
      // Loop folds the map back over itself, so no interior map is one-to-one.
      return value.space_mode != DeformerSpaceMode::along_curve &&
             value.wave.waveform != WaveWaveform::loop;
    case DeformerKind::noise:
      return value.noise_direction_mode == NoiseDirection::angle;
    case DeformerKind::curl:
    case DeformerKind::spirograph:
    case DeformerKind::stroke_width:
    case DeformerKind::grid_snap:
    case DeformerKind::inflate:
    case DeformerKind::angle_snap:
    case DeformerKind::slice_extend:
      return false;
  }
  return false;
}

std::string_view deformer_material_mapping_reason(
    const BendIntent& value) noexcept {
  if (deformer_has_material_point_map(value)) return {};
  switch (value.kind) {
    case DeformerKind::wave:
      return value.wave.waveform == WaveWaveform::loop
          ? "Loop folds the shape over itself and does not support Material"
          : "Along Curve deformation does not support Material; choose Linear, Radial or Angular";
    case DeformerKind::noise:
      return "Contour normals do not define an unambiguous interior 2D field";
    case DeformerKind::curl:
      return "Curl rebuilds open-contour portions and has no closed 2D interior map";
    case DeformerKind::spirograph:
      return "Spirograph traces a new curve and has no continuous interior 2D point map";
    default:
      return "This deformer has no continuous interior 2D point map";
  }
}

std::string_view noise_direction_name(NoiseDirection value) noexcept {
  return value == NoiseDirection::normal ? "normal" : "angle";
}
std::optional<NoiseDirection> parse_noise_direction(std::string_view value) noexcept {
  if (value == "normal") return NoiseDirection::normal;
  if (value == "angle") return NoiseDirection::angle;
  return std::nullopt;
}
std::vector<GridWarpKnot> make_identity_grid_warp(
    std::uint32_t columns, std::uint32_t rows) {
  if (columns < 2 || columns > 16 || rows < 2 || rows > 16) return {};
  std::vector<GridWarpKnot> result;
  result.reserve(static_cast<std::size_t>(columns) * rows);
  for (std::uint32_t row = 0; row < rows; ++row) {
    for (std::uint32_t column = 0; column < columns; ++column) {
      GridWarpKnot knot;
      knot.id = make_uuid_v7();
      knot.position = {static_cast<double>(column) / (columns - 1),
                       static_cast<double>(row) / (rows - 1)};
      knot.handle_u = {1.0 / (columns - 1), 0.0};
      knot.handle_v = {0.0, 1.0 / (rows - 1)};
      result.push_back(std::move(knot));
    }
  }
  return result;
}

std::string_view boolean_mode_name(BooleanMode value) noexcept {
  switch (value) {
    case BooleanMode::union_: return "union";
    case BooleanMode::difference: return "difference";
    case BooleanMode::intersection: return "intersection";
    case BooleanMode::xor_: return "xor";
    case BooleanMode::compound: return "compound";
    case BooleanMode::punch: return "punch";
  }
  return "union";
}

std::optional<BooleanMode> parse_boolean_mode(std::string_view value) noexcept {
  if (value == "union") return BooleanMode::union_;
  if (value == "difference") return BooleanMode::difference;
  if (value == "intersection") return BooleanMode::intersection;
  // "xor" remains a persistence-compatible alias; the product-facing name is Exclude.
  if (value == "xor" || value == "exclude") return BooleanMode::xor_;
  if (value == "compound") return BooleanMode::compound;
  if (value == "punch") return BooleanMode::punch;
  return std::nullopt;
}

std::string_view punch_exit_name(PunchExit value) noexcept {
  return value == PunchExit::through ? "through" : "first";
}

std::optional<PunchExit> parse_punch_exit(std::string_view value) noexcept {
  if (value == "first") return PunchExit::first;
  if (value == "through") return PunchExit::through;
  return std::nullopt;
}

std::string_view punch_output_name(PunchOutput value) noexcept {
  return value == PunchOutput::slug ? "slug" : "bulge";
}

std::optional<PunchOutput> parse_punch_output(std::string_view value) noexcept {
  if (value == "bulge") return PunchOutput::bulge;
  if (value == "slug") return PunchOutput::slug;
  return std::nullopt;
}

std::string_view compound_winding_rule_name(CompoundWindingRule value) noexcept {
  return value == CompoundWindingRule::even_odd ? "even-odd" : "non-zero";
}

std::optional<CompoundWindingRule> parse_compound_winding_rule(
    std::string_view value) noexcept {
  if (value == "non-zero") return CompoundWindingRule::non_zero;
  if (value == "even-odd") return CompoundWindingRule::even_odd;
  return std::nullopt;
}

std::string_view generate_modifier_kind_name(GenerateModifierKind value) noexcept {
  switch (value) {
    case GenerateModifierKind::path_offset: return "path-offset";
    case GenerateModifierKind::path_outline: return "path-outline";
    case GenerateModifierKind::edge_highlight: return "edge-highlight";
    case GenerateModifierKind::sdf_blend: return "sdf-blend";
    case GenerateModifierKind::morph: return "morph";
    case GenerateModifierKind::trail: return "trail";
    case GenerateModifierKind::particle_system: return "particle-system";
    case GenerateModifierKind::knife: return "knife";
    case GenerateModifierKind::extrude: return "extrude";
    case GenerateModifierKind::grid_split: return "grid-split";
    case GenerateModifierKind::resampler: return "resampler";
    case GenerateModifierKind::rounding: return "rounding";
    case GenerateModifierKind::vertex_bevel: return "vertex-bevel";
    case GenerateModifierKind::bezier_handles: return "bezier-handles";
    case GenerateModifierKind::trim: return "trim";
    case GenerateModifierKind::overlap_trim: return "overlap-trim";
    case GenerateModifierKind::extend_curve: return "extend-curve";
    case GenerateModifierKind::cross_cut: return "cross-cut";
    case GenerateModifierKind::symmetry: return "symmetry";
    case GenerateModifierKind::subdivide: return "subdivide";
    case GenerateModifierKind::segmentize: return "segmentize";
    case GenerateModifierKind::interpolate: return "interpolate";
    case GenerateModifierKind::weld: return "weld";
    case GenerateModifierKind::bridge: return "bridge";
    case GenerateModifierKind::close_gaps: return "close-gaps";
    case GenerateModifierKind::triangulate: return "triangulate";
    case GenerateModifierKind::delaunay: return "delaunay";
    case GenerateModifierKind::flow_trails: return "flow-trails";
    case GenerateModifierKind::convex_hull: return "convex-hull";
    case GenerateModifierKind::connect_nearest: return "connect-nearest";
    case GenerateModifierKind::point_loom: return "point-loom";
    case GenerateModifierKind::cloner: return "cloner";
    case GenerateModifierKind::automata: return "automata";
    case GenerateModifierKind::packing: return "packing";
    case GenerateModifierKind::circle_packing: return "circle-packing";
    case GenerateModifierKind::puzzle: return "puzzle";
    case GenerateModifierKind::halftone: return "halftone";
    case GenerateModifierKind::speed_lines: return "speed-lines";
    case GenerateModifierKind::image_trace: return "image_trace";
    case GenerateModifierKind::maze: return "maze";
    case GenerateModifierKind::maze_solution: return "maze-solution";
    case GenerateModifierKind::minimum_spanning_tree: return "minimum-spanning-tree";
    case GenerateModifierKind::shortest_path: return "shortest-path";
    case GenerateModifierKind::space_colonization: return "space-colonization";
    case GenerateModifierKind::diffusion_limited_aggregation: return "diffusion-limited-aggregation";
    case GenerateModifierKind::differential_growth: return "differential-growth";
    case GenerateModifierKind::physarum: return "physarum";
    case GenerateModifierKind::eden_growth: return "eden-growth";
    case GenerateModifierKind::repeat: return "repeat";
    case GenerateModifierKind::repeat_step: return "repeat-step";
    case GenerateModifierKind::transform: return "transform";
  }
  return "path-offset";
}

std::optional<GenerateModifierKind> parse_generate_modifier_kind(
    std::string_view value) noexcept {
  if (value == "path-offset") return GenerateModifierKind::path_offset;
  if (value == "path-outline") return GenerateModifierKind::path_outline;
  if (value == "edge-highlight") return GenerateModifierKind::edge_highlight;
  if (value == "sdf-blend") return GenerateModifierKind::sdf_blend;
  if (value == "morph") return GenerateModifierKind::morph;
  if (value == "trail") return GenerateModifierKind::trail;
  if (value == "particle-system") return GenerateModifierKind::particle_system;
  if (value == "knife") return GenerateModifierKind::knife;
  if (value == "extrude") return GenerateModifierKind::extrude;
  if (value == "grid-split") return GenerateModifierKind::grid_split;
  if (value == "resampler") return GenerateModifierKind::resampler;
  if (value == "rounding") return GenerateModifierKind::rounding;
  if (value == "vertex-bevel") return GenerateModifierKind::vertex_bevel;
  if (value == "bezier-handles") return GenerateModifierKind::bezier_handles;
  if (value == "trim") return GenerateModifierKind::trim;
  if (value == "overlap-trim") return GenerateModifierKind::overlap_trim;
  if (value == "extend-curve") return GenerateModifierKind::extend_curve;
  if (value == "cross-cut") return GenerateModifierKind::cross_cut;
  if (value == "symmetry") return GenerateModifierKind::symmetry;
  if (value == "subdivide") return GenerateModifierKind::subdivide;
  if (value == "segmentize") return GenerateModifierKind::segmentize;
  if (value == "interpolate") return GenerateModifierKind::interpolate;
  if (value == "weld") return GenerateModifierKind::weld;
  if (value == "bridge") return GenerateModifierKind::bridge;
  if (value == "close-gaps") return GenerateModifierKind::close_gaps;
  if (value == "triangulate") return GenerateModifierKind::triangulate;
  if (value == "delaunay") return GenerateModifierKind::delaunay;
  if (value == "flow-trails") return GenerateModifierKind::flow_trails;
  if (value == "convex-hull") return GenerateModifierKind::convex_hull;
  if (value == "connect-nearest") return GenerateModifierKind::connect_nearest;
  if (value == "point-loom") return GenerateModifierKind::point_loom;
  if (value == "cloner") return GenerateModifierKind::cloner;
  if (value == "automata") return GenerateModifierKind::automata;
  if (value == "packing") return GenerateModifierKind::packing;
  if (value == "circle-packing") return GenerateModifierKind::circle_packing;
  if (value == "puzzle") return GenerateModifierKind::puzzle;
  if (value == "halftone") return GenerateModifierKind::halftone;
  if (value == "speed-lines") return GenerateModifierKind::speed_lines;
  if (value == "image_trace") return GenerateModifierKind::image_trace;
  if (value == "maze") return GenerateModifierKind::maze;
  if (value == "maze-solution") return GenerateModifierKind::maze_solution;
  if (value == "minimum-spanning-tree") return GenerateModifierKind::minimum_spanning_tree;
  if (value == "shortest-path") return GenerateModifierKind::shortest_path;
  if (value == "space-colonization") return GenerateModifierKind::space_colonization;
  if (value == "diffusion-limited-aggregation") return GenerateModifierKind::diffusion_limited_aggregation;
  if (value == "differential-growth") return GenerateModifierKind::differential_growth;
  if (value == "physarum") return GenerateModifierKind::physarum;
  if (value == "eden-growth") return GenerateModifierKind::eden_growth;
  if (value == "repeat") return GenerateModifierKind::repeat;
  if (value == "repeat-step") return GenerateModifierKind::repeat_step;
  if (value == "transform") return GenerateModifierKind::transform;
  return std::nullopt;
}

std::string_view extend_curve_mode_name(ExtendCurveMode value) noexcept {
  switch (value) {
    case ExtendCurveMode::natural: return "natural";
    case ExtendCurveMode::linear: return "linear";
    case ExtendCurveMode::soft: return "soft";
    case ExtendCurveMode::reflective: return "reflective";
    case ExtendCurveMode::arc: return "arc";
  }
  return {};
}

std::optional<ExtendCurveMode> parse_extend_curve_mode(std::string_view value) noexcept {
  if (value == "natural") return ExtendCurveMode::natural;
  if (value == "linear") return ExtendCurveMode::linear;
  if (value == "soft") return ExtendCurveMode::soft;
  if (value == "reflective") return ExtendCurveMode::reflective;
  if (value == "arc") return ExtendCurveMode::arc;
  return std::nullopt;
}

std::string_view vertex_bevel_style_name(VertexBevelStyle value) noexcept {
  switch (value) {
    case VertexBevelStyle::chamfer: return "chamfer";
    case VertexBevelStyle::rounded: return "rounded";
  }
  return {};
}

std::optional<VertexBevelStyle> parse_vertex_bevel_style(std::string_view value) noexcept {
  if (value == "chamfer") return VertexBevelStyle::chamfer;
  if (value == "rounded") return VertexBevelStyle::rounded;
  return std::nullopt;
}

std::string_view cloner_distribution_name(ClonerDistribution value) noexcept {
  switch (value) {
    case ClonerDistribution::grid: return "grid";
    case ClonerDistribution::radial: return "radial";
    case ClonerDistribution::path: return "path";
    case ClonerDistribution::point_cloud: return "point-cloud";
  }
  return "linear";
}

std::optional<ClonerDistribution> parse_cloner_distribution(
    std::string_view value) noexcept {
  if (value == "grid") return ClonerDistribution::grid;
  if (value == "radial") return ClonerDistribution::radial;
  if (value == "path") return ClonerDistribution::path;
  if (value == "point-cloud") return ClonerDistribution::point_cloud;
  return std::nullopt;
}

std::string_view generate_line_join_name(GenerateLineJoin value) noexcept {
  switch (value) {
    case GenerateLineJoin::miter: return "miter";
    case GenerateLineJoin::round: return "round";
    case GenerateLineJoin::bevel: return "bevel";
  }
  return "round";
}
std::optional<GenerateLineJoin> parse_generate_line_join(std::string_view value) noexcept {
  if (value == "miter") return GenerateLineJoin::miter;
  if (value == "round") return GenerateLineJoin::round;
  if (value == "bevel") return GenerateLineJoin::bevel;
  return std::nullopt;
}

std::string_view outline_output_mode_name(OutlineOutputMode value) noexcept {
  switch (value) {
    case OutlineOutputMode::band: return "band";
    case OutlineOutputMode::contour: return "contour";
  }
  return "band";
}
std::optional<OutlineOutputMode> parse_outline_output_mode(std::string_view value) noexcept {
  if (value == "band" || value == "two-tone-band")
    return OutlineOutputMode::band;
  if (value == "contour") return OutlineOutputMode::contour;
  return std::nullopt;
}

std::string_view outline_alignment_name(OutlineAlignment value) noexcept {
  switch (value) {
    case OutlineAlignment::inside: return "inside";
    case OutlineAlignment::center: return "center";
    case OutlineAlignment::outside: return "outside";
  }
  return "center";
}
std::optional<OutlineAlignment> parse_outline_alignment(std::string_view value) noexcept {
  if (value == "inside") return OutlineAlignment::inside;
  if (value == "center") return OutlineAlignment::center;
  if (value == "outside") return OutlineAlignment::outside;
  return std::nullopt;
}

std::string_view extrude_projection_name(ExtrudeProjection value) noexcept {
  return value == ExtrudeProjection::parallel ? "parallel" : "perspective";
}
std::optional<ExtrudeProjection> parse_extrude_projection(std::string_view value) noexcept {
  if (value == "parallel") return ExtrudeProjection::parallel;
  if (value == "perspective") return ExtrudeProjection::perspective;
  return std::nullopt;
}
std::string_view resample_mode_name(ResampleMode value) noexcept {
  switch (value) {
    case ResampleMode::adaptive: return "adaptive";
    case ResampleMode::uniform: return "uniform";
    case ResampleMode::smooth_uniform: return "smooth-uniform";
  }
  return {};
}
std::optional<ResampleMode> parse_resample_mode(std::string_view value) noexcept {
  if (value == "adaptive") return ResampleMode::adaptive;
  if (value == "uniform") return ResampleMode::uniform;
  if (value == "smooth-uniform") return ResampleMode::smooth_uniform;
  return std::nullopt;
}
std::string_view range_distribution_name(RangeDistribution value) noexcept {
  return value == RangeDistribution::simultaneous ? "simultaneous" : "sequential";
}
std::optional<RangeDistribution> parse_range_distribution(std::string_view value) noexcept {
  if (value == "simultaneous") return RangeDistribution::simultaneous;
  if (value == "sequential") return RangeDistribution::sequential;
  return std::nullopt;
}
std::string_view symmetry_pattern_name(SymmetryPattern value) noexcept {
  return value == SymmetryPattern::repeat ? "repeat" : "alternating";
}
std::optional<SymmetryPattern> parse_symmetry_pattern(std::string_view value) noexcept {
  if (value == "repeat") return SymmetryPattern::repeat;
  if (value == "alternating" || value == "ping-pong") return SymmetryPattern::alternating;
  return std::nullopt;
}

}  // namespace vecto::core
