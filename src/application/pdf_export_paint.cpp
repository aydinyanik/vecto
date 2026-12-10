#include "pdf_export_internal.hpp"
#include "vecto/core/gradient_color.hpp"
#include "vecto/core/particle_output.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

// Paint resolution for PDF export: source-color interpretation, optional
// conversion into the output condition and the PDF color space that declares
// it (docs/features/pdf-export.md section 4.4).
namespace vecto::application::pdf_detail {

bool preserve_inks(const PdfColorSetup& setup) noexcept {
  return setup.settings.color == PdfColorMode::cmyk;
}

bool protected_color(Color c, const PdfColorSetup& setup) {
  return pdf_print_policy(setup.settings) &&
         (color_space_cmyk(c.space) || (color_space_ink(c.space) && preserve_inks(setup)));
}

namespace {
const std::string* ink_name(const PdfColorSetup& setup, Uuid id) {
  for (const auto& [ink, name] : setup.inks) if (ink == id) return &name;
  return nullptr;
}
// Full-tint alternate of a named ink in the output CMYK encoding (its tint transform).
std::array<float, 4> ink_alternate_cmyk(Uuid id, const PdfColorSetup& setup) {
  const auto full = color_math::ink_appearance(ink_color(id, 1));
  Color cmyk = full;
  if (!color_space_cmyk(full.space)) {
    const auto linear = color_in_space(full, ColorSpace::linear_srgb);
    cmyk = setup.output_converter ? setup.output_converter->to_cmyk(linear)
                                  : color_math::uncalibrated_linear_srgb_to_cmyk(linear);
  }
  const auto unit = [](double v) { return static_cast<float>(std::clamp(v, 0.0, 1.0)); };
  return {unit(cmyk.red), unit(cmyk.green), unit(cmyk.blue), unit(cmyk.black)};
}
}  // namespace

ResolvedColor resolve_color(Color c, const PdfColorSetup& setup) {
  ResolvedColor result;
  result.alpha = c.alpha;
  if (!pdf_print_policy(setup.settings)) {
    const auto encoded = color_in_space(c, profile_color_space(setup.rgb_profile, false));
    result.space = {pdf::InkSpace::Kind::rgb, pdf::Profile::rgb, {}};
    for (double v : {encoded.red, encoded.green, encoded.blue})
      result.components.push_back(static_cast<float>(std::clamp(v, 0.0, 1.0)));
    result.converted = color_space_cmyk(c.space) || color_space_ink(c.space);
    return result;
  }
  if (color_space_ink(c.space) && preserve_inks(setup)) {
    if (const auto* name = ink_name(setup, c.ink)) {
      result.protected_source = true;
      result.space.kind = pdf::InkSpace::Kind::colorants;
      result.space.colorants.push_back({*name, ink_alternate_cmyk(c.ink, setup)});
      result.components = {static_cast<float>(std::clamp(c.red, 0.0, 1.0))};
      return result;
    }
  }
  if (color_space_ink(c.space)) {
    // Ink converted to process: its tinted alternate, keeping CMYK alternate numbers.
    result.converted = true;
    c = color_math::ink_appearance(c);
  }
  result.space.kind = pdf::InkSpace::Kind::cmyk;
  if (color_space_cmyk(c.space)) {
    // Authored ink numbers (and pure K) are never re-derived through RGB.
    result.protected_source = true;
    result.space.profile = setup.preserve_cmyk_numbers || !setup.cmyk_source
        ? pdf::Profile::device : pdf::Profile::cmyk_source;
    result.components = {static_cast<float>(c.red), static_cast<float>(c.green),
                         static_cast<float>(c.blue), static_cast<float>(c.black)};
    return result;
  }
  // RGB/Lab: explicit conversion into the declared output condition.
  const auto linear = color_in_space(c, ColorSpace::linear_srgb);
  const auto cmyk = setup.output_converter ? setup.output_converter->to_cmyk(linear)
                                           : color_math::uncalibrated_linear_srgb_to_cmyk(linear);
  result.space.profile = pdf::Profile::device;
  for (double v : {cmyk.red, cmyk.green, cmyk.blue, cmyk.black})
    result.components.push_back(static_cast<float>(std::clamp(v, 0.0, 1.0)));
  return result;
}

namespace {
// Fast exact-enough encoding of linear sRGB pixels into the RGB profile's
// encoding: one linear matrix (via color_in_space on the basis) and a transfer LUT.
struct RgbEncoder final {
  std::array<double, 9> m{};
  std::vector<std::uint8_t> lut;  // 4096 linear steps -> encoded byte.
  explicit RgbEncoder(ColorProfile profile) {
    const auto linear = profile_color_space(profile, true);
    for (int i = 0; i < 3; ++i) {
      Color basis{i == 0 ? 1.0 : 0.0, i == 1 ? 1.0 : 0.0, i == 2 ? 1.0 : 0.0, 1, ColorSpace::linear_srgb};
      const auto out = color_in_space(basis, linear);
      m[0 + i] = out.red; m[3 + i] = out.green; m[6 + i] = out.blue;
    }
    const auto encoded = profile_color_space(profile, false);
    lut.resize(4097);
    for (int i = 0; i <= 4096; ++i) {
      const double v = i / 4096.0;
      const auto e = color_in_space(Color{v, v, v, 1, linear}, encoded);
      lut[i] = static_cast<std::uint8_t>(std::lround(std::clamp(e.red, 0.0, 1.0) * 255));
    }
  }
  std::uint8_t encode(double v) const {
    return lut[static_cast<std::size_t>(std::lround(std::clamp(v, 0.0, 1.0) * 4096))];
  }
};
}  // namespace

pdf::Image rgb_image(std::uint32_t width, std::uint32_t height,
                     std::span<const std::array<float, 4>> pixels, const PdfColorSetup& setup) {
  if (pixels.size() != static_cast<std::size_t>(width) * height || !width || !height)
    throw std::runtime_error("PDF raster has inconsistent dimensions");
  const RgbEncoder encoder(setup.rgb_profile);
  auto samples = std::make_shared<std::vector<std::uint8_t>>(pixels.size() * 3);
  auto alpha = std::make_shared<std::vector<std::uint8_t>>(pixels.size());
  bool translucent = false;
  for (std::size_t i = 0; i < pixels.size(); ++i) {
    const auto& p = pixels[i];
    const double a = std::clamp<double>(p[3], 0, 1);
    const auto straight = [&](int c) { return a > 0 ? p[c] / a : 0.0; };
    const double r = straight(0), g = straight(1), b = straight(2);
    (*samples)[3 * i + 0] = encoder.encode(encoder.m[0] * r + encoder.m[1] * g + encoder.m[2] * b);
    (*samples)[3 * i + 1] = encoder.encode(encoder.m[3] * r + encoder.m[4] * g + encoder.m[5] * b);
    (*samples)[3 * i + 2] = encoder.encode(encoder.m[6] * r + encoder.m[7] * g + encoder.m[8] * b);
    (*alpha)[i] = static_cast<std::uint8_t>(std::lround(a * 255));
    translucent |= (*alpha)[i] != 255;
  }
  // Viewers filter color and mask separately when scaling, so hidden pixels take
  // their visible neighbours' color instead of black (else soft edges get a dark halo).
  if (translucent) {
    std::vector<std::uint8_t> known(pixels.size());
    for (std::size_t i = 0; i < pixels.size(); ++i) known[i] = (*alpha)[i] != 0;
    std::vector<std::size_t> grown;
    for (int pass = 0; pass < 8; ++pass) {
      grown.clear();
      for (std::uint32_t y = 0; y < height; ++y)
        for (std::uint32_t x = 0; x < width; ++x) {
          const std::size_t i = static_cast<std::size_t>(y) * width + x;
          if (known[i]) continue;
          int sum[3]{}, count = 0;
          for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
              const auto nx = static_cast<std::int64_t>(x) + dx, ny = static_cast<std::int64_t>(y) + dy;
              if (nx < 0 || ny < 0 || nx >= width || ny >= height) continue;
              const auto j = static_cast<std::size_t>(ny) * width + static_cast<std::size_t>(nx);
              if (known[j] != 1) continue;
              for (int c = 0; c < 3; ++c) sum[c] += (*samples)[3 * j + c];
              ++count;
            }
          if (!count) continue;
          for (int c = 0; c < 3; ++c) (*samples)[3 * i + c] = static_cast<std::uint8_t>((sum[c] + count / 2) / count);
          grown.push_back(i);
        }
      if (grown.empty()) break;
      for (const auto i : grown) known[i] = 1;
    }
  }
  pdf::Image image;
  image.space = {pdf::InkSpace::Kind::rgb, pdf::Profile::rgb, {}};
  image.width = width;
  image.height = height;
  image.samples = std::move(samples);
  if (translucent) image.alpha = std::move(alpha);
  return image;
}

std::optional<pdf::Paint> PageCompiler::paint(const DrawItem& item, const EvaluatedAppearanceEntry& entry,
                                              Color color) {
  pdf::Paint result;
  result.blend = entry.blend_mode == BlendMode::pass_through ? BlendMode::normal : entry.blend_mode;
  result.overprint = entry.overprint && pdf_print_policy(setup_.settings);
  if (entry.overprint && !pdf_print_policy(setup_.settings) && !reported_overprint_rgb_) {
    reported_overprint_rgb_ = true;
    finding(page_.require_composite_overprint ? PdfFinding::Severity::blocker : PdfFinding::Severity::notice,
            "Overprint is only honored by CMYK PDF color modes; everyday composite printing cannot simulate it.");
  }
  const double opacity = entry.opacity * particle_paint_opacity(item);
  const auto& material = entry.material;
  const bool index = svg_detail::indexed(entry);
  if (index || item.particle_paint || material.type == FillMaterialType::solid) {
    const auto resolved = resolve_color(color, setup_);
    result.space = resolved.space;
    result.components = resolved.components;
    result.alpha = opacity * color.alpha;
    if (resolved.converted && pdf_print_policy(setup_.settings)) ++stats_.process_conversions;
    return result;
  }
  // Linear/radial gradient: sample the authored ramp (its blend space and hue
  // route) into a stitched function in the output space.
  AffineTransform local_to_mapping;
  const auto b = entry.mapping_bounds;
  if (material.mapping_space == MappingSpace::object_bounds) {
    const auto w = std::max(b.width, 1e-9), h = std::max(b.height, 1e-9);
    local_to_mapping = {1 / w, 0, 0, -1 / h, -b.x / w, (b.y + b.height) / h};
  } else local_to_mapping = compose({1, 0, 0, -1, 0, 0}, entry.mapping_world);
  const auto mapping = inverse(compose(material.mapping_transform, local_to_mapping));
  if (!mapping || material.stops.empty()) {
    finding(PdfFinding::Severity::blocker, "A gradient has a singular mapping or no stops.");
    return std::nullopt;
  }
  if (preserve_inks(setup_) && std::ranges::any_of(material.stops, [](const auto& s) {
        return color_space_ink(s.color.space); })) {
    // Spatial ramps interpolate perceptually; that cannot keep a physical ink.
    if (!setup_.settings.allow_process_conversion) {
      finding(PdfFinding::Severity::blocker, "A gradient uses a named ink. Gradient ramps interpolate perceptually "
              "and cannot keep the ink plate; enable Allow process conversion or use a solid ink tint.");
      return std::nullopt;
    }
    finding(PdfFinding::Severity::warning, "A gradient with a named ink is exported as process color.");
  }
  auto gradient = std::make_shared<pdf::Gradient>();
  gradient->type = material.type == FillMaterialType::linear_gradient ? pdf::Gradient::Type::axial
                                                                      : pdf::Gradient::Type::radial;
  gradient->tile = material.extend == GradientExtendMode::repeat ? pdf::Gradient::Tile::repeat
      : material.extend == GradientExtendMode::reflect ? pdf::Gradient::Tile::reflect
                                                      : pdf::Gradient::Tile::pad;
  gradient->gradient_to_local = *mapping;
  bool translucent = false;
  const auto add = [&](double offset, Color c) {
    const auto resolved = resolve_color(c, setup_);
    if (gradient->offsets.empty()) result.space = resolved.space;
    else if (!(resolved.space == result.space)) {
      // Mixed characterized/device stops: express every sample in the output encoding.
      return false;
    }
    gradient->offsets.push_back(static_cast<float>(std::clamp(offset, 0.0, 1.0)));
    gradient->components.insert(gradient->components.end(), resolved.components.begin(), resolved.components.end());
    gradient->alphas.push_back(static_cast<float>(c.alpha));
    translucent |= c.alpha < 1;
    return true;
  };
  const auto& stops = material.stops;
  constexpr int kSteps = 16;
  constexpr double kSharpEdge = 0.9999;
  bool consistent = add(stops.front().offset, stops.front().color);
  for (std::size_t i = 1; consistent && i < stops.size(); ++i) {
    const auto& a = stops[i - 1];
    const auto& c = stops[i];
    // A Sharp stop is reached by a hard edge: the previous color holds up to just before it.
    if (c.interpolation == GradientStopInterpolation::sharp) {
      consistent = add(std::lerp(a.offset, c.offset, kSharpEdge), a.color) && add(c.offset, c.color);
      continue;
    }
    const int steps = a.color == c.color ? 1 : kSteps;
    for (int j = 1; consistent && j <= steps; ++j) {
      const double t = double(j) / steps;
      const auto color_at = j == steps ? c.color
          : interpolate_gradient_color(a.color, c.color, gradient_stop_blend(c, t), material.interpolation,
                                       material.longest_hue_route);
      consistent = add(std::lerp(a.offset, c.offset, t), color_at);
    }
  }
  if (!consistent) {
    // Fall back to device output encoding for every sample (derived process color).
    gradient->offsets.clear(); gradient->components.clear(); gradient->alphas.clear();
    const auto derived = [&](Color c) {
      auto copy = c;
      if (color_space_cmyk(copy.space)) copy = color_in_space(copy, ColorSpace::linear_srgb);
      return copy;
    };
    ++stats_.process_conversions;
    consistent = add(stops.front().offset, derived(stops.front().color));
    for (std::size_t i = 1; consistent && i < stops.size(); ++i) {
      const auto& a = stops[i - 1];
      if (stops[i].interpolation == GradientStopInterpolation::sharp) {
        consistent = add(std::lerp(a.offset, stops[i].offset, kSharpEdge), derived(a.color)) &&
            add(stops[i].offset, derived(stops[i].color));
        continue;
      }
      for (int j = 1; consistent && j <= kSteps; ++j) {
        const double t = double(j) / kSteps;
        consistent = add(std::lerp(a.offset, stops[i].offset, t),
            derived(interpolate_gradient_color(a.color, stops[i].color, gradient_stop_blend(stops[i], t),
                                               material.interpolation, material.longest_hue_route)));
      }
    }
  }
  if (!translucent) gradient->alphas.clear();
  result.gradient = std::move(gradient);
  result.alpha = opacity;
  ++stats_.gradients;
  return result;
}

void PageCompiler::painted_path(const DrawItem& item, const CanonicalPath& path,
                                const EvaluatedAppearanceEntry& entry,
                                std::shared_ptr<const CanonicalPath> shared) {
  const bool stroke = entry.kind == AppearanceEntryKind::stroke;
  auto color = entry.color;
  if (svg_detail::indexed(entry)) {
    if (stroke) {
      const auto& m = *entry.path_length_material;
      color = geometry::to_document_color(sample_index_gradient(m.stops, item.member_index, item.member_count,
          gradient_ramp_window(m), m.index_spacing, m.reverse, m.extend, m.interpolation));
    } else {
      const auto& m = entry.material;
      color = geometry::to_document_color(sample_index_gradient(m.stops, item.member_index, item.member_count,
          gradient_ramp_window(m), m.index_spacing, m.index_reverse, m.extend, m.interpolation));
    }
  }
  color = particle_paint_color(item, color);
  auto resolved = paint(item, entry, color);
  if (!resolved) return;
  pdf::PathOp op;
  op.path = shared ? std::move(shared) : std::make_shared<CanonicalPath>(path);
  op.to_page = compose(page_from_world_, svg_detail::item_transform(item));
  op.paint = std::move(*resolved);
  if (stroke) {
    if (!(entry.stroke_width > 0)) return;  // Never emit a zero-width (LW 0) stroke.
    pdf::Stroke s;
    s.width = entry.stroke_width;
    s.cap = entry.stroke_cap;
    s.join = entry.stroke_join;
    s.miter_limit = entry.miter_limit;
    s.dash = entry.dash_pattern;
    s.dash_offset = entry.dash_offset;
    s.alignment = entry.stroke_alignment;
    const auto& t = op.to_page;
    const double page_width = s.width * std::sqrt(std::abs(t.a * t.d - t.b * t.c));
    if (page_width < setup_.settings.minimum_stroke_pt) ++thin_strokes_;
    op.stroke = std::move(s);
  }
  if (op.paint.overprint) ++stats_.overprint_paints;
  plan_.ops.push_back(std::move(op));
  ++stats_.vector_paths;
  check();
}

}  // namespace vecto::application::pdf_detail
