#include "vecto/core/paint_brush_dabs.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "../geometry/brush_dynamics.hpp"
#include "paint_brush_artwork.hpp"

#include <algorithm>
#include <chrono>
#include <future>
#include <mutex>
#include <cmath>
#include <limits>
#include <numbers>

namespace vecto::core {
namespace {

constexpr double kTaperDiameters = 8;     // taper 1 spans eight base diameters
constexpr double kPositionDiameters = 32; // position-driven inputs advance one unit per 32 base diameters
constexpr double kPaperTile = kBrushPaperTile;  // canvas texture: scale 1 spans 64 local units, as on vector strokes
constexpr std::array<double, 4> kIdentity{1, 0, 0, 1};
constexpr std::size_t kDualTexture = std::size_t(-1);  // texture_layers_ entry of the Dual Brush grain
constexpr double kContinuousStepPixels = 2;

bool continuous_contact(const AppearanceEntry& preset, double spacing) {
  return spacing <= .08 && (preset.brush_tip == BrushTip::image || !preset.brush_art.empty() ||
                            preset.brush_behavior.get().wet.mixing);
}
double contact_step(const PaintBrushSession& session, Point tangent) {
  const auto& inv = session.inverse_world;
  return kContinuousStepPixels / std::max(1e-9, session.density *
      std::hypot(inv.a * tangent.x + inv.c * tangent.y, inv.b * tangent.x + inv.d * tangent.y));
}

bool mapped(const AppearanceEntry& preset, std::size_t channel) {
  const auto& mapping = preset.brush_behavior.get().mappings[channel];
  return mapping.active();
}
bool mapped(const BrushParameter& parameter) {
  return parameter.mapping.active();
}

bool varies_color(const AppearanceEntry& preset) {
  return preset.brush_colorization != BrushColorization::original || preset.brush_hue != 0 ||
      preset.brush_saturation != 1 || preset.brush_brightness != 1 ||
      mapped(preset, kBrushHueChannel) || mapped(preset, kBrushSaturationChannel) ||
      mapped(preset, kBrushBrightnessChannel) ||
      preset.brush_secondary_mix != 0 || mapped(preset, kBrushSecondaryMixChannel);
}

std::array<double, 4> multiply(const std::array<double, 4>& x, const std::array<double, 4>& y) {
  return {x[0] * y[0] + x[1] * y[2], x[0] * y[1] + x[1] * y[3], x[2] * y[0] + x[3] * y[2], x[2] * y[1] + x[3] * y[3]};
}

}  // namespace

// The soft textured family stacks eight discs (radius 1/8 .. 1) per stamp on
// vector strokes; raster dabs carry their alphas and draw them as one profile.
std::shared_ptr<const std::array<float, 8>> PaintBrushDabber::soft_rings(double spacing, double amount) {
  auto rings = std::make_shared<std::array<float, 8>>();
  for (int k = 0; k < 8; ++k) {
    const double radius = double(k + 1) / 8;
    (*rings)[std::size_t(k)] = float(std::lerp(1.0 / 8, .035 * (1.1 - radius) / std::max(.02, 1 - spacing), amount));
  }
  return rings;
}

void prepare_paint_brush(const AppearanceEntry& preset) {
  // Artwork tips are cut and built in the background; the tip cache keeps them
  // for the first stroke. Finished preparations are released as new ones start.
  if (!preset.brush_art.empty() || !preset.brush_behavior.get().secondary.art.empty()) {
    static std::mutex mutex;
    static std::vector<std::future<void>> pending;
    std::lock_guard lock(mutex);
    std::erase_if(pending, [](auto& job) { return job.wait_for(std::chrono::seconds(0)) == std::future_status::ready; });
    pending.push_back(std::async(std::launch::async, [preset] {
      (void)prepare_paint_artwork(preset);
      (void)prepare_paint_mask_artwork(preset.brush_behavior.get().secondary.art);
    }));
  }
  for (const auto& layer : preset.brush_behavior.get().textures) {
    if (!layer.enabled || !layer.image.pixels.empty()) continue;
    (void)paint_procedural_texture(layer.procedural);
    if (layer.procedural == BrushTexture::crayon) (void)paint_procedural_texture(layer.procedural, true);
  }
}

PaintBrushDabber::PaintBrushDabber(PaintBrushSession session, std::optional<AppearanceEntry> preset,
                                   std::uint64_t stroke_seed)
    : session_(session), preset_(std::move(preset)) {
  if (preset_ && preset_->brush_family == BrushFamily::none) preset_.reset();
  base_diameter_ = 2 * std::max(session_.radius, 1e-9);
  // A quarter pixel bounds the dab count for tiny or tapered dabs.
  const auto& inv = session_.inverse_world;
  const double local_per_world = std::sqrt(std::max(std::abs(inv.a * inv.d - inv.b * inv.c), 1e-18));
  pixels_per_world_ = std::max(session_.density, 1e-9) * local_per_world;
  minimum_spacing_ = 0.25 / pixels_per_world_;
  if (!preset_) return;
  const auto& p = *preset_;
  seed_ = p.brush_randomize_per_stroke && !p.brush_lock_seed ? stroke_seed : std::uint64_t(p.brush_seed);
  start_angle_ = geometry::brush_start_angle(p.brush_angle_randomize, seed_);
  tip_ = p.brush_tip == BrushTip::image ? paint_image_tip(p.brush_behavior.get().tip_image) : builtin_paint_tip(p.brush_tip);
  colored_ = varies_color(p);
  artwork_ = prepare_paint_artwork(p);
  if (session_.feedback && ribbon_brush()) artwork_.reset();
  if (artwork_ && artwork_->colored) colored_ = true;
  if (session_.feedback) colored_ = false;
  // Captured artwork replaces the textured family's grains, as on vector strokes.
  if (!artwork_ && p.brush_texture_amount > 0) {
    if (p.brush_texture == BrushTexture::soft) rings_ = soft_rings(std::min(p.brush_spacing, .15), std::clamp(p.brush_texture_amount, 0.0, 1.0));
    else grains_ = true;
  }
  // Art and pattern brushes are re-fitted whole; other brushes keep a live end taper.
  if (!ribbon_brush() && !session_.feedback) {
    const std::size_t end_channel = p.brush_taper_linked ? 4 : 5;
    const double taper_end = mapped(p, end_channel) ? 1.0 :
        std::clamp(p.brush_taper_linked ? p.brush_taper_start : p.brush_taper_end, 0.0, 1.0);
    tail_length_ = taper_end * kTaperDiameters * base_diameter_;
  }

  auto texture = std::make_shared<PaintStrokeTexture>();
  const auto& layers = p.brush_behavior.get().textures;
  // `authored` indexes the primary layers; kDualTexture is the Dual Brush grain.
  const auto prepare = [&](const BrushTextureLayer& layer, std::size_t authored) {
    PaintTextureLayer prepared;
    prepared.dual = authored == kDualTexture;
    prepared.image = !layer.image.pixels.empty();
    prepared.source = prepared.image ? paint_image_texture(layer.image) : paint_procedural_texture(layer.procedural);
    if (!prepared.source.valid()) return;
    if (!prepared.image && layer.procedural == BrushTexture::crayon) prepared.aux = paint_procedural_texture(layer.procedural, true);
    prepared.kind = layer.procedural;
    prepared.invert = layer.invert; prepared.deposition = layer.deposition;
    prepared.blend = layer.blend;
    // A glaze keeps each pixel's strongest dab, so grain stamped with every dab
    // fills its own pores as the dabs overlap and the stroke turns solid. Glazed
    // Tip grain follows the stroke instead and masks the glazed coverage, as on
    // vector strokes. Height blend needs the dab's coverage and wet mixing reads
    // grain in the dab, so both keep it there.
    const bool glazed = p.brush_rendering != BrushRendering::build_up && !session_.feedback && !artwork_ &&
                        !(layer.height > 0);
    const bool follows_stroke = layer.space == BrushMappingSpace::tip && (prepared.dual || glazed);
    prepared.space = follows_stroke ? BrushMappingSpace::along_stroke : layer.space;
    prepared.opacity = float(std::clamp(layer.opacity, 0.0, 1.0));
    prepared.brightness = float(layer.brightness);
    prepared.contrast = float(layer.contrast); prepared.deposition_softness = float(layer.deposition_softness);
    prepared.height = float(std::clamp(layer.height, 0.0, 1.0));
    // An art brush lays a ribbon, not dabs: its canvas grain stays with the stroke.
    prepared.dab = !prepared.dual && !follows_stroke &&
                   (layer.space == BrushMappingSpace::tip || (!ribbon_brush() && paint_grain_in_dab(layer)));
    if (layer.space == BrushMappingSpace::along_stroke) prepared.movement = float(std::clamp(layer.movement, 0.0, 1.0));
    if (prepared.image && layer.lock_aspect && layer.image.height > 0)
      prepared.aspect = float(double(layer.image.width) / layer.image.height);
    prepared.density = prepared.image ? paint_image_texture_density(layer.image) : kPaintTextureDensity;
    // Canvas texture is paper: every stroke meets the same tooth, so its seed
    // never changes. Stroke and tip grain follow the stroke seed.
    if (layer.space != BrushMappingSpace::canvas) {
      const double period = prepared.image ? 1 : kPaintTexturePeriod;
      prepared.offset_s = brush_random(seed_, texture->layers.size(), 300) * period;
      prepared.offset_t = brush_random(seed_, texture->layers.size(), 301) * period;
    }
    const auto jitter = brush_grain_offset(layer, seed_, brush_grain_period(layer));
    prepared.offset_s += jitter[0];
    prepared.offset_t += jitter[1];
    // The dual grain is evaluated per pixel when compositing, as stroke grain is;
    // a Tip mapping follows the stroke there (as on vector strokes).
    const bool stroke = !prepared.dab;
    texture->owner |= stroke && (layer.space != BrushMappingSpace::canvas || mapped(layer.strength) ||
        mapped(layer.scale) || mapped(layer.rotation) || (!prepared.image && paint_texture_needs_frame(layer.procedural)));
    if (prepared.dual) texture->dual_grain = true;
    else {
      texture->stroke |= stroke;
      texture->tip |= !stroke;
    }
    texture->layers.push_back(std::move(prepared));
    texture_layers_.push_back(authored);
  };
  for (std::size_t i = 0; i < layers.size() && texture->layers.size() < 8; ++i) {
    const auto& layer = layers[i];
    if (!layer.enabled || !(layer.opacity > 0)) continue;
    if (session_.feedback && !paint_grain_in_dab(layer)) continue;
    prepare(layer, i);
  }
  if (const auto& dual = p.brush_behavior.get().dual_texture;
      p.brush_dual_enabled && !session_.feedback && dual.enabled && dual.opacity > 0) prepare(dual, kDualTexture);
  if (ribbon_brush()) {
    texture->artwork = artwork_map();
  }
  texture->dual = p.brush_dual_enabled && !session_.feedback;
  texture->dual_blend = p.brush_dual_blend;
  texture->dual_strength = float(std::clamp(p.brush_dual_strength, 0.0, 1.0));
  if (!texture->layers.empty() || texture->dual || texture->artwork) {
    texture_ = texture;
    for (std::size_t i = 0; i < texture_->layers.size(); ++i) texture_->layers[i].fixed = texture_parameters(i, {});
  }

  if (texture->dual) prepare_secondary(p);
}

PaintStrokeSettings PaintBrushDabber::stroke_settings(PaintStrokeMode mode, double opacity) const {
  PaintStrokeSettings settings;
  settings.mode = mode;
  settings.color = session_.color;
  // The preset's own opacity (a Highlighter's 40%) caps the stroke with the
  // quick-settings opacity.
  settings.opacity = opacity * (preset_ ? std::clamp(preset_->opacity, 0.0, 1.0) : 1.0);
  settings.dab_colors = colored_ && mode == PaintStrokeMode::paint;
  settings.layered = preset_ && preset_->brush_rendering == BrushRendering::layered_glaze &&
                     mode == PaintStrokeMode::paint && !session_.feedback && !ribbon_brush();
  // Live end tapers and whole-stroke artwork are redrawn provisionally.
  settings.retain_tail = tail_length_ > 0;
  settings.aliased = session_.aliased;
  settings.texture = texture_;
  if (preset_ && mode == PaintStrokeMode::paint) {
    const auto& wet = preset_->brush_behavior.get().wet;
    if (wet.edges && !ribbon_brush()) {
      settings.wet_edge_width = std::clamp(wet.edge_width, .01, 2.0) * base_diameter_ * pixels_per_world_;
      settings.wet_edge_darken = static_cast<float>(std::clamp(wet.edge_darken, 0.0, 1.0));
      settings.wet_edge_amount = static_cast<float>(std::clamp(wet.edge_amount, 0.0, 1.0));
      settings.wet_edge_variation = static_cast<float>(std::clamp(wet.edge_variation, 0.0, 1.0));
      settings.wet_edge_grain = static_cast<float>(std::clamp(wet.edge_grain, 0.0, 1.0));
    }
    // Mixing needs a dabber built with session.feedback (paint_brush_mixes).
    settings.mixing = wet.mixing && session_.feedback;
    settings.mix_dull = wet.carry == BrushMixCarry::dull;
    settings.wet = wet.wet;
    settings.load = wet.load;
    settings.dry_out = wet.dry_out;
    settings.mix_softening = static_cast<float>(std::clamp(wet.softening, 0.0, 1.0));
    settings.burnt_edges = static_cast<float>(std::clamp(preset_->brush_burnt_edges, 0.0, 1.0));
    settings.burnt_blend = preset_->brush_burnt_edges_blend;
  }
  return settings;
}

bool paint_brush_mixes(const std::optional<AppearanceEntry>& preset) noexcept {
  return preset && preset->brush_family != BrushFamily::none && preset->brush_behavior.get().wet.mixing;
}

double PaintBrushDabber::variation(std::size_t index, double position) const {
  const auto& mapping = preset_->brush_behavior.get().mappings[index];
  const bool per_stroke = preset_->brush_variation_sampling == BrushVariationSampling::per_stroke;
  // Independent variation is keyed by dab ordinal, like vector stamps.
  const std::size_t stamp = geometry::brush_copy_stamp(dabs_, copy_);
  if (!per_stroke && mapping.variation_method == BrushVariationMethod::independent)
    return brush_random(seed_, stamp, index + 100);
  return sample_brush_variation(mapping, position, seed_, geometry::brush_variation_lane(index, stamp), per_stroke);
}

double PaintBrushDabber::channel(std::size_t index, double base, const BrushInput& input, bool relative) const {
  const auto& mapping = preset_->brush_behavior.get().mappings[index];
  if (!mapping.active()) return base;
  return sample_brush_mapping(mapping, base, input,
      !mapping.varies() ? .5 : variation(index, input.position), relative);
}

double PaintBrushDabber::tilt_compression(const BrushInput& input) const {
  return 1 - std::clamp(preset_->brush_tilt_size_compression, 0.0, 1.0) * input.tilt;
}

PaintBrushDabber::Input PaintBrushDabber::input_at(Point world, double pressure, Point tilt, double roll, Point tangent,
                                                   double distance, double size) const {
  Input input;
  input.world = world;
  input.size = std::max(0.0, size);
  input.tangent = tangent;
  auto& brush = input.brush;
  brush.pressure = std::clamp(pressure, 0.0, 1.0);
  brush.distance = distance;
  brush.position = distance / (kPositionDiameters * base_diameter_);
  brush.direction = std::atan2(tangent.y, tangent.x) / (2 * std::numbers::pi) + .5;
  const double magnitude = std::min(1.0, std::hypot(tilt.x, tilt.y));
  brush.tilt = preset_ ? brush_tilt_signal(magnitude, preset_->brush_tilt_cutoff) : magnitude;
  brush.tilt_direction = magnitude > 1e-6 ? std::atan2(tilt.y, tilt.x) / (2 * std::numbers::pi) + .5 : 0;
  brush.roll = roll;
  brush.velocity = velocity_.value();
  brush.curvature = curvature_;
  return input;
}

// Tip space -> world: direction and flips (`source`, as vector brush sources),
// then size and roundness, then rotation. World -> pixels: inverse world * density.
PaintDab PaintBrushDabber::pixel_dab(Point center, double diameter, double angle, double roundness,
                                     const std::array<double, 4>& source, double stretch) const {
  const double radius = diameter / 2, ca = std::cos(angle), sa = std::sin(angle);
  const std::array<double, 4> rotation_scale{ca * radius * stretch, -sa * radius * roundness,
                                             sa * radius * stretch, ca * radius * roundness};
  const auto& inv = session_.inverse_world;
  const double k = session_.density;
  const auto to_pixels = multiply({inv.a * k, inv.c * k, inv.b * k, inv.d * k}, multiply(rotation_scale, source));
  const auto local = transform_point(inv, center);
  PaintDab dab;
  dab.x = local.x * k;
  dab.y = local.y * k;
  dab.axes = {to_pixels[0], to_pixels[2], to_pixels[1], to_pixels[3]};  // columns
  return dab;
}

std::optional<PaintDab> PaintBrushDabber::make_dab(const Input& sample, double& diameter, const Stamp& stamp) {
  const auto& input = sample.brush;
  const double pressure = input.pressure;
  double size = session_.pressure_size ? pressure : 1.0;
  double opacity = session_.pressure_strength ? pressure : 1.0;
  double flow = 1, angle = 0, roundness = 1, across = 0, along = 0, taper_alpha = 1;
  PaintPixel color = session_.color;
  std::array<double, 4> source = kIdentity;
  if (preset_) {
    const auto& p = *preset_;
    const auto jitter = [&](std::size_t index, double base, double high) {
      return std::clamp(channel(index, base, input), 0.0, high);
    };
    const auto signed_variation = [&](std::size_t index) { return 2 * variation(index, input.position) - 1; };
    if (mapped(p, kBrushSizeChannel)) size = std::max(0.0, channel(kBrushSizeChannel, 1.0, input, true));
    if (stamp.rigid) {
      angle = std::atan2(sample.tangent.y, sample.tangent.x);
    } else {
      if (const double taper = jitter(4, p.brush_taper_start, 1); taper > 0) {
        const double factor = geometry::brush_taper_shape(input.distance / (taper * kTaperDiameters * base_diameter_),
            p.brush_taper_sharpness, pressure, p.brush_taper_pressure);
        size *= factor;
        taper_alpha = geometry::brush_taper_alpha(factor, p.brush_taper_opacity);
      }
      angle = std::clamp(channel(kBrushAngleChannel, p.brush_angle, input), -360000.0, 360000.0) + start_angle_;
      angle = angle * std::numbers::pi / 180 + (p.brush_follow_path ? std::atan2(sample.tangent.y, sample.tangent.x) : 0);
      roundness = 1 - jitter(kBrushFlatteningChannel, p.brush_flattening, .99);
      if (const double amount = jitter(kBrushScatterYChannel, p.brush_scatter, 10); amount > 0)
        across = base_diameter_ * amount * signed_variation(kBrushScatterYChannel);
      if (const double amount = jitter(kBrushScatterXChannel, p.brush_scatter_x, 10); amount > 0)
        along = base_diameter_ * amount * signed_variation(kBrushScatterXChannel);
    }
    // Mapped opacity varies around the preset's opacity, which already caps the stroke.
    if (mapped(p, kBrushOpacityChannel)) opacity = jitter(kBrushOpacityChannel, p.opacity, 1) / std::max(p.opacity, 1e-3);
    flow = jitter(kBrushFlowChannel, p.brush_flow, 1);
    flow *= taper_alpha;
    if (colored_) {
      // Captured artwork may keep its source colors; generated tips use the stroke
      // color, mixed toward the secondary color. Its alpha thins the dab's flow.
      const double mix = jitter(kBrushSecondaryMixChannel, p.brush_secondary_mix, 1);
      const auto stroke = geometry::brush_secondary_blend(
          {session_.color[0], session_.color[1], session_.color[2], 1, ColorSpace::linear_srgb}, p.brush_secondary_color, mix);
      const bool own = stamp.piece && stamp.piece->color;
      if (!own) flow *= stroke.alpha;
      const Color original = own ? *stamp.piece->color : stroke;
      const auto varied = color_in_space(geometry::brush_vary_color(original, stroke, p.brush_colorization,
          channel(kBrushHueChannel, p.brush_hue, input),
          std::clamp(channel(kBrushSaturationChannel, p.brush_saturation, input), 0.0, 1.0),
          std::clamp(channel(kBrushBrightnessChannel, p.brush_brightness, input), 0.0, 1.0)), ColorSpace::linear_srgb);
      color = {float(varied.red), float(varied.green), float(varied.blue), 1.F};
    }
    // Artwork already carries the direction and flips.
    if (!stamp.piece) {
      switch (p.brush_direction) {
        case BrushDirection::left: source = {-1, 0, 0, -1}; break;
        case BrushDirection::up: source = {0, -1, 1, 0}; break;
        case BrushDirection::down: source = {0, 1, -1, 0}; break;
        default: break;
      }
      if (p.brush_flip_along) { source[0] = -source[0]; source[1] = -source[1]; }
      if (p.brush_flip_across) { source[2] = -source[2]; source[3] = -source[3]; }
    }
    // Flip jitter mirrors this dab's tip or artwork piece about its centre.
    if (!stamp.rigid) {
      const std::size_t ordinal = geometry::brush_copy_stamp(dabs_, copy_);
      if (geometry::brush_flip_jitter(p.brush_flip_x_jitter, seed_, ordinal, 72)) { source[0] = -source[0]; source[1] = -source[1]; }
      if (geometry::brush_flip_jitter(p.brush_flip_y_jitter, seed_, ordinal, 73)) { source[2] = -source[2]; source[3] = -source[3]; }
    }
  }
  if (preset_) size *= tilt_compression(input);
  size *= sample.size;
  diameter = base_diameter_ * size;
  if (!(size > 1e-6) || !(flow * opacity > 0)) return std::nullopt;
  const Point tangent = sample.tangent, normal{-tangent.y, tangent.x};
  // Grains sit across the rotated tip, as vector textured stamps place them.
  const double ca = std::cos(angle), sa = std::sin(angle);
  Point center{sample.world.x + tangent.x * along + normal.x * across - sa * stamp.lateral,
               sample.world.y + tangent.y * along + normal.y * across + ca * stamp.lateral};
  const bool shaded = preset_ && preset_->brush_tilt_shading > 0;
  const double lean = (input.tilt_direction * 2 - 1) * std::numbers::pi;
  const double lean_amount =
      shaded ? brush_tilt_shading_amount(input.tilt, preset_->brush_tilt_shading, preset_->brush_tilt_cutoff) : 0;
  if (shaded && brush_lean_shapes_contact(preset_->brush_tilt_shading, preset_->brush_behavior.get().textures)) {
    // The point's edge stays under the pen; the contact extends below its side.
    const double reach = brush_lean_offset(lean_amount) * diameter * stamp.scale / 2;
    center.x += std::cos(lean) * reach;
    center.y += std::sin(lean) * reach;
  }
  auto dab = pixel_dab(center, diameter * stamp.scale, angle, roundness * stamp.across, source, stamp.stretch);
  if (shaded) {
    const auto world = inverse(session_.inverse_world);
    const double unit = 2 / std::max(1e-9, session_.density * diameter * stamp.scale);
    const double x = world ? (world->a * std::cos(lean) + world->b * std::sin(lean)) * unit : 0;
    const double y = world ? (world->c * std::cos(lean) + world->d * std::sin(lean)) * unit : 0;
    dab.shading = {float(lean_amount), float(dab.axes[0]*x + dab.axes[1]*y), float(dab.axes[2]*x + dab.axes[3]*y)};
  }
  // The dab's length along the stroke: a flattened nib held edge-on is far
  // thinner along the path than its diameter, and spacing must follow that.
  {
    const auto& inv = session_.inverse_world;
    const double tx = (inv.a * tangent.x + inv.c * tangent.y) * session_.density;
    const double ty = (inv.b * tangent.x + inv.d * tangent.y) * session_.density;
    const double length = std::max(std::hypot(tx, ty), 1e-12);
    const auto& m = dab.axes;
    const double along_width = 2 * std::hypot((m[0] * tx + m[1] * ty) / length, (m[2] * tx + m[3] * ty) / length);
    along_extent_ = along_width / pixels_per_world_;
    // A flattened nib's pointed ends leave teeth about s²/(8ρ) deep along the
    // stroke edge (ρ: curvature radius at the tip, minor²/major); keep them under
    // a quarter pixel. Round dabs are blunt enough for their usual spacing.
    const double sum = m[0] * m[0] + m[1] * m[1] + m[2] * m[2] + m[3] * m[3];
    const double det = m[0] * m[3] - m[1] * m[2];
    const double spread = std::sqrt(std::max(0.0, sum * sum - 4 * det * det));
    const double major = std::sqrt((sum + spread) / 2), minor = std::sqrt(std::max(0.0, (sum - spread) / 2));
    tip_spacing_ = minor < .5 * major && major > 0 ? std::sqrt(2 * minor * minor / major) / pixels_per_world_
                                                   : std::numeric_limits<double>::infinity();
  }
  // Ribbon strips stay hard: a soft inset would show at every strip cut.
  dab.hardness = stamp.rigid ? 1.0 : session_.hardness;
  // Opacity dynamics scale each dab's contribution; the stroke cap stays fixed.
  // Captured artwork carries its transparency in its colors' alpha (light crayon
  // flecks are faint, not opaque white).
  if (stamp.piece && stamp.piece->color) opacity *= std::clamp(stamp.piece->color->alpha, 0.0, 1.0);
  // Artwork strips combine by maximum, so the session's build-up flow would only
  // act as a hidden opacity; they use the preset's own flow and opacity alone.
  dab.flow = (stamp.rigid ? 1.0 : session_.flow) * flow * opacity;
  // Extra samples at large sizes preserve deposited flow per travelled distance.
  // Glaze is a maximum and wet feedback has its own distance integration.
  const bool glazed = preset_ && (preset_->brush_rendering == BrushRendering::glaze ||
                                  preset_->brush_rendering == BrushRendering::layered_glaze);
  if (preset_ && !stamp.rigid && !session_.feedback && !glazed) {
    const double spacing = channel(3, preset_->brush_spacing, input);
    if (continuous_contact(*preset_, spacing)) {
      const double extent = artwork_ ? diameter * artwork_->tile_width : std::min(diameter, along_extent_);
      const double nominal = std::max(minimum_spacing_, std::min(spacing * extent, tip_spacing_));
      const double ratio = std::min(1.0, contact_step(session_, sample.tangent) / nominal);
      dab.flow = -std::expm1(std::log1p(-std::clamp(dab.flow, 0.0, 1.0)) * ratio);
    }
  }
  // Glaze keeps each pixel's strongest dab; Intense Glaze lets flow build up to
  // the dab's opacity (taper included), a ceiling pressure can lower.
  if (preset_ && !stamp.rigid) {
    if (glazed) dab.maximum = true;
    else if (preset_->brush_rendering == BrushRendering::intense_glaze && dab.flow > 0)
      dab.ceiling = std::max(1.0, opacity * taper_alpha / dab.flow);
  }
  dab.tip = stamp.piece ? stamp.piece->tip : tip_;
  dab.travel = input.distance * pixels_per_world_;
  dab.color = color;
  // A slow, firm stroke leaves more paint to gather along a wet edge: half as
  // much at 2000 screen pixels per second, and a light touch leaves 40 %.
  dab.pooling = static_cast<float>(std::lerp(.4, 1.0, std::clamp(pressure, 0.0, 1.0)) /
                                   (1.0 + std::max(input.velocity, 0.0) / 2000.0));
  if (preset_ && session_.feedback) paint_wet_dab(dab, preset_->brush_behavior.get().wet, pressure, diameter * pixels_per_world_, seed_, dabs_);
  return dab;
}

PaintTextureParameters PaintBrushDabber::texture_parameters(std::size_t index, const BrushInput& input, double diameter) const {
  const auto authored = texture_layers_[index];
  const auto& layer = authored == kDualTexture ? preset_->brush_behavior.get().dual_texture : preset_->brush_behavior.get().textures[authored];
  const auto& prepared = texture_->layers[index];
  const bool per_stroke = preset_->brush_variation_sampling == BrushVariationSampling::per_stroke;
  const auto sample = [&](const BrushParameter& parameter, std::size_t lane) {
    if (!mapped(parameter)) return parameter.value;
    const double random = !parameter.mapping.varies() ? .5
        : sample_brush_variation(parameter.mapping, input.position, seed_, 200 + 3 * index + lane, per_stroke);
    return sample_brush_mapping(parameter.mapping, parameter.value, input, random);
  };
  const double scale = std::clamp(sample(layer.scale, 0), .01, 100.0);
  const double angle = sample(layer.rotation, 1) * std::numbers::pi / 180;
  PaintTextureParameters parameters;
  parameters.cosine = float(std::cos(angle));
  parameters.sine = float(std::sin(angle));
  parameters.strength = float(std::clamp(sample(layer.strength, 2), 0.0, 1.0));
  // Paper keeps an absolute grain size; stroke and tip texture follow the brush by Zoom.
  const double paper = kPaperTile * session_.density;
  switch (prepared.space) {
    case BrushMappingSpace::canvas: parameters.tile = float(paper * scale); break;
    case BrushMappingSpace::along_stroke:
      parameters.tile = float(brush_grain_tile(layer, scale, base_diameter_ * pixels_per_world_, paper)); break;
    case BrushMappingSpace::tip: {
      // Tip tiles are in dab diameters.
      const double dab = std::max(diameter > 0 ? diameter : base_diameter_, 1e-9) * pixels_per_world_;
      parameters.tile = float(layer.zoom >= 1 ? scale : brush_grain_tile(layer, scale, dab, paper) / dab);
      return parameters;
    }
  }
  parameters.tile = std::max(parameters.tile, 1e-3F);
  parameters.inverse_tile = 1.F / parameters.tile;
  const double texels_per_pixel = prepared.density * parameters.inverse_tile;
  parameters.level = texels_per_pixel > 1 ? int(std::floor(std::log2(texels_per_pixel))) : 0;
  return parameters;
}

std::shared_ptr<const PaintTextureFrame> PaintBrushDabber::frame_at(const Input& input, double diameter) {
  if (!texture_ || !(texture_->owner || texture_->tip)) return nullptr;
  auto frame = std::make_shared<PaintTextureFrame>();
  frame->index = frames_++;
  const auto& inv = session_.inverse_world;
  const auto local = transform_point(inv, input.world);
  frame->x = local.x * session_.density;
  frame->y = local.y * session_.density;
  const double tx = inv.a * input.tangent.x + inv.c * input.tangent.y, ty = inv.b * input.tangent.x + inv.d * input.tangent.y;
  const double length = std::max(std::hypot(tx, ty), 1e-12);
  frame->tangent_x = float(tx / length);
  frame->tangent_y = float(ty / length);
  frame->along = input.brush.distance * pixels_per_world_;
  frame->inverse_half_width = float(2 / (std::max(diameter, minimum_spacing_) * pixels_per_world_));
  frame->pressure = float(input.brush.pressure);
  for (std::size_t i = 0; i < texture_->layers.size(); ++i) frame->layers[i] = texture_parameters(i, input.brush, diameter);
  return frame;
}

const PaintArtStamp& PaintBrushDabber::variant(std::size_t index) const {
  const auto& variants = artwork_->variants;
  if (variants.empty() || preset_->brush_variants == BrushVariants::all) return artwork_->all;
  if (preset_->brush_variants == BrushVariants::random)
    return variants[std::min(variants.size() - 1, std::size_t(brush_random(seed_, index, 60) * double(variants.size())))];
  return variants[index % variants.size()];
}

// Vector textured stamps: 2-5 smaller grains with lateral offsets per stamp.
void PaintBrushDabber::grains(BrushTexture kind, double amount, double diameter, std::size_t stamp,
                              const std::function<std::optional<PaintDab>(double, double)>& make,
                              std::vector<PaintDab>& out) const {
  const bool wash = kind == BrushTexture::watercolor;
  for (int grain = 0; grain < (wash ? 2 : 5); ++grain) {
    const double r = brush_random(seed_, stamp, std::size_t(10 + grain));
    if (r < amount * 0.22) continue;
    const double lateral = (brush_random(seed_, stamp, std::size_t(20 + grain)) - 0.5) * diameter * amount;
    double scale = wash ? 0.8 + r * 0.35 : 0.12 + (1 - amount) * 0.65 + r * 0.12;
    if (kind == BrushTexture::charcoal) scale *= 1.6;
    if (kind == BrushTexture::dry) scale *= 0.55;
    const double alpha = wash ? 0.06 : (kind == BrushTexture::chalk ? 0.4 : 0.6);
    if (auto dab = make(scale, lateral)) {
      dab->flow *= alpha * (0.5 + r * 0.5);
      out.push_back(std::move(*dab));
    }
  }
}

// Pixel art: whole-pixel diameters, centered on a pixel when odd and on a pixel
// corner when even, so a 1 px brush sets exactly one pixel.
void PaintBrushDabber::snap(PaintDab& dab) const {
  if (!session_.aliased) return;
  auto& m = dab.axes;
  const double diameter = 2 * std::sqrt(std::abs(m[0] * m[3] - m[1] * m[2]));
  if (!(diameter > 0)) return;
  const double snapped = std::max(1.0, std::round(diameter));
  for (auto& axis : m) axis *= snapped / diameter;
  const bool odd = std::fmod(snapped, 2.0) == 1.0;
  dab.x = odd ? std::floor(dab.x) + .5 : std::round(dab.x);
  dab.y = odd ? std::floor(dab.y) + .5 : std::round(dab.y);
}

void PaintBrushDabber::queue(PaintDab dab, std::vector<PaintStrokeOp>& out) {
  snap(dab);
  if (live_taper()) {
    // End taper: dabs wait in the tail and are drawn by refresh_tail.
    tail_.push_back({std::move(dab), distance_, queued_pressure_});
    return;
  }
  out.push_back({PaintStrokeOp::Kind::dab, std::move(dab)});
}

void PaintBrushDabber::place(const Input& input, std::vector<PaintStrokeOp>& out) {
  double diameter = 0;
  std::shared_ptr<const PaintTextureFrame> frame;
  if (ribbon_brush()) {
    // A ribbon vertex: the path point and the offset to the ribbon's left edge
    // (half the artwork band, narrowed by pressure), in layer pixels, with the
    // distance along the stroke.
    diameter = base_diameter_ * size_at(input);
    // The ribbon turns with the path's direction over a quarter of the brush
    // width, not with the last curve piece: a nearly stopped pen's jitter would
    // flip it (spikes), and a sharp corner would turn it in one step (cut corners).
    Input steady = input;
    const double reach = .25 * base_diameter_;
    ribbon_path_.emplace_back(input.world, input.brush.distance);
    while (ribbon_path_.size() > 2 && ribbon_path_[1].second <= input.brush.distance - reach) ribbon_path_.pop_front();
    const Point from = ribbon_path_.front().first;
    const double dx = input.world.x - from.x, dy = input.world.y - from.y, chord = std::hypot(dx, dy);
    if (chord > .05 * reach) steady.tangent = {dx / chord, dy / chord};
    const auto& inv = session_.inverse_world;
    const double k = session_.density;
    const Point normal{-steady.tangent.y, steady.tangent.x};
    const double half = diameter / 2 * kPaintArtAcross;
    const auto local = transform_point(inv, input.world);
    PaintStrokeOp op{PaintStrokeOp::Kind::ribbon_vertex, {}, input.brush.distance * pixels_per_world_};
    op.dab.x = local.x * k;
    op.dab.y = local.y * k;
    op.dab.axes = {(inv.a * normal.x + inv.c * normal.y) * k * half, (inv.b * normal.x + inv.d * normal.y) * k * half, 0, 0};
    // Stroke textures (paper tooth, chalk) fray toward the ribbon's edges and
    // follow pressure there, as on dabs.
    op.dab.frame = frame_at(steady, diameter);
    if (texture_ && texture_->artwork && texture_->artwork->color_dynamics) {
      // Hue shift (degrees), Saturation and Brightness at this vertex.
      const auto& p = *preset_;
      op.dab.color = {float(channel(kBrushHueChannel, p.brush_hue, input.brush)),
          float(std::clamp(channel(kBrushSaturationChannel, p.brush_saturation, input.brush), 0.0, 1.0)),
          float(std::clamp(channel(kBrushBrightnessChannel, p.brush_brightness, input.brush), 0.0, 1.0)), 1.F};
    }
    out.push_back(std::move(op));
    ++dabs_;
    // Vertices every few pixels keep curves smooth; the quads between them are cheap.
    next_spacing_ = std::max(minimum_spacing_, std::min(.05 * std::max(diameter, minimum_spacing_), 3 / pixels_per_world_));
    return;
  }
  // Shape Count: extra dabs at this step, each with its own variation; spacing
  // follows the first.
  queued_pressure_ = input.brush.pressure;
  const std::size_t copies = geometry::brush_shape_copies(preset_ ? preset_->brush_shape_count : 1,
      preset_ ? preset_->brush_shape_count_jitter : 0, seed_, dabs_);
  double step_diameter = 0, step_extent = 0, step_tip_spacing = 0;
  for (copy_ = 0; copy_ < copies; ++copy_) {
    const std::size_t ordinal = geometry::brush_copy_stamp(dabs_, copy_);
    frame.reset();
    if (artwork_) {
      // Scatter: each stamp is a variant group, one dab per source shape.
      const auto& stamp = variant(ordinal);
      for (const auto& piece : stamp.pieces) {
        auto dab = make_dab(input, diameter, {.piece = &piece});
        if (!dab) break;
        if (!frame) frame = frame_at(input, diameter);
        dab->frame = frame;
        queue(std::move(*dab), out);
      }
      if (stamp.pieces.empty()) (void)make_dab(input, diameter, {});
    } else if (grains_) {
      if (make_dab(input, diameter, {})) {
        frame = frame_at(input, diameter);
        std::vector<PaintDab> dabs;
        grains(preset_->brush_texture, std::clamp(preset_->brush_texture_amount, 0.0, 1.0), diameter, ordinal,
               [&](double scale, double lateral) {
                 double ignored = 0;
                 return make_dab(input, ignored, {.scale = scale, .lateral = lateral});
               }, dabs);
        for (auto& dab : dabs) { dab.frame = frame; queue(std::move(dab), out); }
      }
    } else if (auto dab = make_dab(input, diameter, {})) {
      dab->rings = rings_;
      dab->frame = frame_at(input, diameter);
      queue(std::move(*dab), out);
    }
    if (copy_ == 0) { step_diameter = diameter; step_extent = along_extent_; step_tip_spacing = tip_spacing_; }
  }
  copy_ = 0;
  diameter = step_diameter;
  along_extent_ = step_extent;
  tip_spacing_ = step_tip_spacing;
  ++dabs_;
  // Spacing follows the current dab size, as stamps do along vector strokes.
  // Mapped spacing may fall to 1 %, or to the base spacing when it is finer.
  double spacing = preset_ ? std::clamp(channel(3, preset_->brush_spacing, input.brush),
      std::min(.01, preset_->brush_spacing), 10.0) : .05;
  if (grains_ || rings_) spacing = std::min(spacing, .15);
  // Artwork stamps space by their tile; tips by their length along the stroke.
  const double extent = artwork_ ? diameter * artwork_->tile_width : std::min(diameter, along_extent_);
  next_spacing_ = std::max(minimum_spacing_, std::min(spacing * extent, artwork_ ? spacing * extent : tip_spacing_));
  // Percentage spacing alone exposes individual stamps when a painting brush
  // grows. Bound dense contacts in layer pixels, independent of viewport zoom.
  if (session_.contact_steps || (preset_ && continuous_contact(*preset_, spacing)))
    next_spacing_ = std::min(next_spacing_, contact_step(session_, input.tangent));
  // Hard pixel edges show every gap: step at most a pixel, or a tenth of the dab.
  if (session_.aliased) next_spacing_ = std::min(next_spacing_, std::max(1 / pixels_per_world_, .1 * diameter));
}

double PaintBrushDabber::size_at(const Input& input) const {
  double size = session_.pressure_size ? input.brush.pressure : 1.0;
  if (preset_ && mapped(*preset_, kBrushSizeChannel)) size = std::max(0.0, channel(kBrushSizeChannel, 1.0, input.brush, true));
  return (preset_ ? size * tilt_compression(input.brush) : size) * input.size;
}

// Pointer samples are joined by a centripetal Catmull-Rom curve, so fast strokes
// stay smooth instead of becoming a polyline of straight segments. A segment
// needs the sample after it, so the newest segment is drawn one sample late and
// the last one at pen-up.
void PaintBrushDabber::add(const PaintBrushSample& sample, std::vector<PaintStrokeOp>& out) {
  const double travel = raw_.empty() ? 0.0
      : std::hypot(sample.world.x - raw_.back().world.x, sample.world.y - raw_.back().world.y);
  if (!raw_.empty() && travel <= 1e-12) return;
  velocity_.sample(travel / session_.world_per_screen_pixel, sample.time);
  raw_.push_back(sample);
  if (raw_.size() == 1) advance(sample, out);
  else if (raw_.size() == 3) curve(raw_[0], raw_[0], raw_[1], raw_[2], out);
  else if (raw_.size() == 4) {
    curve(raw_[0], raw_[1], raw_[2], raw_[3], out);
    raw_.pop_front();
  }
  refresh_tail(out);
  if (ribbon_brush()) out.push_back({PaintStrokeOp::Kind::artwork_length, {}, distance_ * pixels_per_world_});
}

void PaintBrushDabber::curve(const PaintBrushSample& p0, const PaintBrushSample& p1, const PaintBrushSample& p2,
                             const PaintBrushSample& p3, std::vector<PaintStrokeOp>& out) {
  // Centripetal parameterization: knots spaced by the square root of the chord.
  const auto knot = [](const PaintBrushSample& a, const PaintBrushSample& b) {
    return std::max(std::sqrt(std::hypot(b.world.x - a.world.x, b.world.y - a.world.y)), 1e-6);
  };
  const double t1 = knot(p0, p1), t2 = t1 + knot(p1, p2), t3 = t2 + knot(p2, p3);
  const double chord = std::hypot(p2.world.x - p1.world.x, p2.world.y - p1.world.y);
  // Pieces short enough that dabs follow the curve, never fewer than one. Wide
  // brushes still take pieces of a couple of layer pixels: ribbons and bristles
  // turn with each piece, and longer ones show as corners and flaps.
  const double piece = std::max(4 * minimum_spacing_, std::min(.15 * base_diameter_, 2 / pixels_per_world_));
  const int pieces = std::clamp(int(std::ceil(chord / piece)), 1, 256);
  const auto lerp = [](Point a, Point b, double ta, double tb, double t) {
    const double w = tb - ta > 1e-12 ? (t - ta) / (tb - ta) : 0;
    return Point{a.x + (b.x - a.x) * w, a.y + (b.y - a.y) * w};
  };
  for (int i = 1; i <= pieces; ++i) {
    const double f = double(i) / pieces, t = t1 + (t2 - t1) * f;
    // Barry-Goldman pyramid.
    const Point a1 = lerp(p0.world, p1.world, 0, t1, t), a2 = lerp(p1.world, p2.world, t1, t2, t);
    const Point a3 = lerp(p2.world, p3.world, t2, t3, t);
    const Point b1 = lerp(a1, a2, 0, t2, t), b2 = lerp(a2, a3, t1, t3, t);
    PaintBrushSample sample;
    sample.world = i == pieces ? p2.world : lerp(b1, b2, t1, t2, t);
    sample.pressure = std::lerp(p1.pressure, p2.pressure, f);
    sample.size = std::lerp(p1.size, p2.size, f);
    sample.tilt = {std::lerp(p1.tilt.x, p2.tilt.x, f), std::lerp(p1.tilt.y, p2.tilt.y, f)};
    sample.time = std::lerp(p1.time, p2.time, f);
    sample.roll = brush_roll_lerp(p1.roll, p2.roll, f);
    advance(sample, out);
  }
}

void PaintBrushDabber::advance(const PaintBrushSample& sample, std::vector<PaintStrokeOp>& out) {
  if (!last_) {
    last_ = sample;
    // Ribbons start once the first segment gives them a direction.
    if (!ribbon_brush()) place(input_at(sample.world, sample.pressure, sample.tilt, sample.roll, last_tangent_, 0, sample.size), out);
    if (secondary_) place_secondary(sample.world, last_tangent_, out);
    return;
  }
  const auto from = *last_;
  const double dx = sample.world.x - from.world.x, dy = sample.world.y - from.world.y;
  const double length = std::hypot(dx, dy);
  if (length <= 1e-12) return;
  const Point tangent{dx / length, dy / length};
  // Turning per base diameter. Speed, the other input derived from motion, is
  // measured from the pointer samples in add() and eased dab by dab below.
  if (has_tangent_) {
    const double turn = std::abs(std::atan2(last_tangent_.x * tangent.y - last_tangent_.y * tangent.x,
                                            last_tangent_.x * tangent.x + last_tangent_.y * tangent.y));
    curvature_ = std::lerp(curvature_, std::clamp(turn * base_diameter_ / length, 0.0, 1.0), .5);
  }
  last_tangent_ = tangent;
  has_tangent_ = true;
  const double start = distance_;
  const auto at_offset = [&](double at) {
    const double t = at / length;
    return Point{from.world.x + dx * t, from.world.y + dy * t};
  };
  // Screen-space speed moves a little with every dab, so a size or opacity
  // mapped to Velocity has no steps along the stroke.
  const auto ease_velocity = [&] {
    velocity_.advance((distance_ - velocity_distance_) / session_.world_per_screen_pixel,
                      base_diameter_ / session_.world_per_screen_pixel);
    velocity_distance_ = distance_;
  };
  {
    double at = next_spacing_ - carry_;
    while (at <= length) {
      const double t = at / length;
      distance_ = start + at;
      ease_velocity();
      place(input_at(at_offset(at), std::lerp(from.pressure, sample.pressure, t),
                     {std::lerp(from.tilt.x, sample.tilt.x, t), std::lerp(from.tilt.y, sample.tilt.y, t)},
                     brush_roll_lerp(from.roll, sample.roll, t), tangent, distance_,
                     std::lerp(from.size, sample.size, t)), out);
      at += next_spacing_;
    }
    carry_ = length - (at - next_spacing_);
  }
  if (secondary_) {
    auto& s = *secondary_;
    double at = s.step - s.carry;
    for (; at <= length; at += s.step) place_secondary(at_offset(at), tangent, out);
    s.carry = length - (at - s.step);
  }
  distance_ = start + length;
  ease_velocity();
  last_ = sample;
}

bool PaintBrushDabber::live_taper() const noexcept {
  return tail_length_ > 0;
}

// The live end taper: dabs a full taper length behind the pointer settle at full
// size; the rest are redrawn on every update narrowing toward the pointer, as if
// the pen lifted there. Pen-up therefore keeps exactly the last preview.
void PaintBrushDabber::refresh_tail(std::vector<PaintStrokeOp>& out) {
  if (!live_taper()) return;
  while (!tail_.empty() && tail_.front().distance < distance_ - tail_length_) {
    out.push_back({PaintStrokeOp::Kind::settle, std::move(tail_.front().dab)});
    tail_.pop_front();
  }
  out.push_back({PaintStrokeOp::Kind::rewind_tail, {}});
  const double end = distance_;
  const auto& p = *preset_;
  const auto factor_at = [&](double distance, double pressure) {
    BrushInput input;
    input.distance = distance;
    input.position = distance / (kPositionDiameters * base_diameter_);
    input.pressure = pressure;
    const double taper = p.brush_taper_linked ? std::clamp(channel(4, p.brush_taper_start, input), 0.0, 1.0)
                                              : std::clamp(channel(5, p.brush_taper_end, input), 0.0, 1.0);
    return taper > 0 ? geometry::brush_taper_shape((end - distance) / (taper * kTaperDiameters * base_diameter_),
        p.brush_taper_sharpness, pressure, p.brush_taper_pressure) : 1.0;
  };
  const auto emit = [&](PaintDab dab, double factor) {
    if (factor <= 1e-3) return;
    for (auto& axis : dab.axes) axis *= factor;
    dab.flow *= geometry::brush_taper_alpha(factor, p.brush_taper_opacity);
    snap(dab);
    out.push_back({PaintStrokeOp::Kind::provisional, std::move(dab)});
  };
  for (std::size_t i = 0; i < tail_.size(); ++i) {
    const auto& pending = tail_[i];
    const double factor = factor_at(pending.distance, pending.pressure);
    emit(pending.dab, factor);
    if (i + 1 == tail_.size()) break;
    // Smaller dabs need closer spacing: fill the gap to the next dab in
    // proportion to how much the taper shrank them.
    const auto& next = tail_[i + 1];
    const double smallest = std::max(std::min(factor, factor_at(next.distance, next.pressure)), 1e-3);
    const int steps = std::min(64, int(std::ceil(1 / smallest)));
    for (int step = 1; step < steps; ++step) {
      const double t = double(step) / steps;
      PaintDab between = pending.dab;
      between.x = std::lerp(pending.dab.x, next.dab.x, t);
      between.y = std::lerp(pending.dab.y, next.dab.y, t);
      for (std::size_t k = 0; k < 4; ++k) between.axes[k] = std::lerp(pending.dab.axes[k], next.dab.axes[k], t);
      emit(std::move(between), factor_at(std::lerp(pending.distance, next.distance, t),
                                         std::lerp(pending.pressure, next.pressure, t)));
    }
  }
}

void PaintBrushDabber::finish(std::vector<PaintStrokeOp>& out) {
  // The last segment has no following sample: it ends on the pen-up point.
  if (const std::size_t n = raw_.size(); n >= 2)
    curve(raw_[n >= 3 ? n - 3 : n - 2], raw_[n - 2], raw_[n - 1], raw_[n - 1], out);
  raw_.clear();
  if (!preset_) return;
  // The final preview is the result.
  if (ribbon_brush()) out.push_back({PaintStrokeOp::Kind::artwork_length, {}, distance_ * pixels_per_world_});
  refresh_tail(out);
  tail_.clear();
}

}  // namespace vecto::core
