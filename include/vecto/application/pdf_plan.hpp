#pragma once
#include "vecto/core/appearance.hpp"
#include "vecto/core/blend_mode.hpp"
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/document_value_types.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

// Framework-free PDF display list compiled from an immutable output snapshot
// (docs/features/pdf-export.md section 4.3). The renderer's Skia PDF adapter
// serializes it; nothing here is document state.
//
// Coordinate spaces: every op carries `to_page`, mapping its local geometry to
// PDF page space in points with the origin at the MediaBox top-left and y down
// (the adapter flips to PDF's bottom-up space). Page boxes are bottom-up points.
namespace vecto::application::pdf {

// Which document-level ICC profile characterizes a process space.
enum class Profile : std::uint8_t {
  device,       // Device space: DeviceCMYK means the declared output condition.
  rgb,          // PdfDocumentPlan::rgb_profile.
  cmyk_source,  // PdfDocumentPlan::cmyk_source_profile (document CMYK characterization).
};
struct Colorant final {
  std::string name;  // Exact PDF colorant name (UTF-8; the adapter escapes it).
  std::array<float, 4> alternate_cmyk{};
  friend bool operator==(const Colorant&, const Colorant&) = default;
};
struct InkSpace final {
  enum class Kind : std::uint8_t { gray, rgb, cmyk, colorants };
  Kind kind{Kind::rgb};
  Profile profile{Profile::device};
  std::vector<Colorant> colorants;  // kind == colorants: Separation (1) or DeviceN.
  [[nodiscard]] std::size_t components() const noexcept {
    switch (kind) {
      case Kind::gray: return 1;
      case Kind::rgb: return 3;
      case Kind::cmyk: return 4;
      case Kind::colorants: return colorants.size();
    }
    return 0;
  }
  friend bool operator==(const InkSpace&, const InkSpace&) = default;
};
struct Gradient final {
  enum class Type : std::uint8_t { axial, radial };
  enum class Tile : std::uint8_t { pad, repeat, reflect };
  Type type{Type::axial};
  Tile tile{Tile::pad};
  // Axial: (0,0)->(1,0); radial: center (0,0), radius 0->1, in gradient space.
  core::AffineTransform gradient_to_local;
  std::vector<float> offsets;
  std::vector<float> components;  // offsets.size() * space.components()
  std::vector<float> alphas;      // Empty when opaque.
};
struct Paint final {
  InkSpace space;
  std::vector<float> components;
  std::shared_ptr<const Gradient> gradient;
  double alpha{1};
  core::BlendMode blend{core::BlendMode::normal};
  bool overprint{};
};
struct Stroke final {
  double width{1};
  core::StrokeCap cap{core::StrokeCap::butt};
  core::StrokeJoin join{core::StrokeJoin::miter};
  double miter_limit{4};
  std::vector<double> dash;
  double dash_offset{};
  core::StrokeAlignment alignment{core::StrokeAlignment::center};
};
struct PathOp final {
  std::shared_ptr<const core::CanonicalPath> path;
  core::AffineTransform to_page;
  Paint paint;
  std::optional<Stroke> stroke;  // Absent: fill with the path's fill rule.
};
struct Image final {
  InkSpace space;
  std::uint32_t width{}, height{};
  std::uint8_t bits{8};
  std::shared_ptr<const std::vector<std::uint8_t>> samples;  // Interleaved, top row first.
  std::shared_ptr<const std::vector<std::uint8_t>> alpha;    // Optional 8-bit straight alpha.
  bool interpolate{};
};
struct ImageOp final {
  Image image;
  core::Rect destination;  // Local coordinates.
  core::AffineTransform to_page;
  double alpha{1};
  core::BlendMode blend{core::BlendMode::normal};
};
// Native paint through a color-independent coverage mask (blur/feather/shadow).
struct MaskedPaintOp final {
  std::shared_ptr<const std::vector<std::uint8_t>> coverage;  // 8-bit gray
  std::uint32_t width{}, height{};
  core::Rect destination;
  core::AffineTransform to_page;
  Paint paint;
};
struct ClipPath final {
  std::shared_ptr<const core::CanonicalPath> path;
  core::AffineTransform to_page;
};
struct BeginClipOp final { std::vector<ClipPath> paths; };  // Intersection.
struct EndClipOp final {};
struct BeginGroupOp final {
  double opacity{1};
  core::BlendMode blend{core::BlendMode::normal};
  bool knockout{};
};
struct EndGroupOp final {};
using Op = std::variant<PathOp, ImageOp, MaskedPaintOp, BeginClipOp, EndClipOp, BeginGroupOp,
                        EndGroupOp>;

struct PagePlan final {
  double media_width_pt{}, media_height_pt{};
  core::Rect trim_box_pt;   // Bottom-up.
  core::Rect bleed_box_pt;  // Bottom-up; empty when the page has no bleed.
  std::vector<Op> ops;
};

struct DocumentPlan final {
  std::string title;
  std::string creator;
  std::string document_id;  // 32 hex digits.
  bool print{};             // Checked print policy: no RGB fallback, explicit overprint.
  bool pdf_x4{};
  bool cmyk_groups{};       // Transparency groups blend in DeviceCMYK.
  std::vector<std::uint8_t> rgb_profile;
  std::vector<std::uint8_t> cmyk_source_profile;
  std::vector<std::uint8_t> output_profile;  // PDF/X-4 DestOutputProfile (CMYK).
  std::string output_condition_identifier;
  std::string output_condition;
  // ISO 8601 / PDF date components (UTC).
  int year{}, month{}, day{}, hour{}, minute{}, second{};
};

}  // namespace vecto::application::pdf
