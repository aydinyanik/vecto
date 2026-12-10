#include "brush_preset_media.hpp"
#include "brush_preset_geometry.hpp"

#include <algorithm>

namespace vecto::core::brush_media {
namespace {
enum Channel : std::size_t {
  size = kBrushSizeChannel, angle = kBrushAngleChannel, flattening = kBrushFlatteningChannel,
  opacity = kBrushOpacityChannel, flow = kBrushFlowChannel
};
}

AppearanceEntry& Presets::add(std::string name, double width, std::string_view tip, double spacing) {
  BrushPreset preset;
  preset.name = std::move(name); preset.builtin = true; preset.category = category_;
  auto& stroke = preset.stroke;
  stroke.id = make_uuid_v7(); stroke.kind = AppearanceEntryKind::stroke;
  stroke.color = StrokeIntent{}.color;
  stroke.brush_family = BrushFamily::basic; stroke.stroke_width = width;
  stroke.brush_preserve_color = false; stroke.brush_randomize_per_stroke = true;
  stroke.brush_tip = tip.empty() ? BrushTip::round : BrushTip::image;
  auto& behavior = stroke.brush_behavior.write();
  if (!tip.empty()) behavior.tip_image = builtin_brush_image(tip);
  behavior.mappings[Channel::size].control = BrushControl::none;
  behavior.pen.streamline = .06; behavior.pen.pressure_smoothing = .12;
  stroke.brush_spacing = spacing;
  result_.push_back(std::move(preset));
  return result_.back().stroke;
}

void map(BrushMapping& mapping, BrushControl control, double minimum, double maximum) {
  mapping.control = control; mapping.minimum = minimum; mapping.maximum = maximum;
}
void vary(BrushMapping& mapping, double amount, double frequency) {
  mapping.variation_minus = amount;
  mapping.variation_plus = amount;
  mapping.variation_method = BrushVariationMethod::smooth_noise;
  mapping.variation_noise.frequency = frequency;
  mapping.variation_noise.octaves = 2;
}
void pressure_size(AppearanceEntry& stroke, double amount) {
  map(stroke.brush_behavior.write().mappings[Channel::size], BrushControl::pressure, 1 - amount, 1);
}
void pressure_opacity(AppearanceEntry& stroke, double amount, double maximum) {
  map(stroke.brush_behavior.write().mappings[Channel::opacity], BrushControl::pressure, maximum * (1 - amount), maximum);
}
void pressure_flow(AppearanceEntry& stroke, double minimum, double maximum) {
  map(stroke.brush_behavior.write().mappings[Channel::flow], BrushControl::pressure, minimum, maximum);
}

void contact(AppearanceEntry& stroke, std::uint64_t seed, double length, double bristles) {
  using namespace brush_art::geometry;
  stroke.brush_tip = BrushTip::round; stroke.brush_behavior.write().tip_image = {};
  stroke.brush_family = BrushFamily::scatter; stroke.brush_variants = BrushVariants::random;
  // Cross-sections of a tuft, not pictures of a finished stroke. Every group is
  // one union mask, so wet feedback executes once for each contact with the page.
  for (std::uint32_t variant = 0; variant < 6; ++variant) {
    Rng rng{seed + variant * 7919};
    std::vector<Contour> contours;
    contours.push_back(blob({rng.range(-.06, .06), rng.range(-.035, .035)}, length * rng.range(.85, 1.1),
                            rng.range(.32, .42), rng.range(-.09, .09), .18, rng.bits(), 40));
    for (int i = 0; i < 9; ++i) {
      const double y = -.43 + double(i) * .1075 + rng.range(-.025, .025);
      contours.push_back(blob({rng.range(-.12, .12), y}, length * rng.range(.55, 1.15),
                              .018 + bristles * rng.range(.01, .04), 0, .2, rng.bits(), 12));
    }
    auto patch = shape(std::move(contours)); patch.variant = variant;
    stroke.brush_art.push_back(std::move(patch));
  }
  vary(stroke.brush_behavior.write().mappings[Channel::size], .065, 15);
  vary(stroke.brush_behavior.write().mappings[Channel::angle], 5, 9);
  vary(stroke.brush_behavior.write().mappings[Channel::flattening], .065, 11);
}

BrushTextureLayer& grain(AppearanceEntry& stroke, std::string_view key, double strength, double scale,
                         BrushMappingSpace space) {
  BrushTextureLayer layer;
  layer.id = make_uuid_v7(); layer.image = builtin_brush_image(key); layer.name = layer.image.name;
  layer.space = space; layer.strength.value = strength; layer.scale.value = scale;
  stroke.brush_behavior.write().textures.push_back(std::move(layer));
  return stroke.brush_behavior.write().textures.back();
}
void living_grain(BrushTextureLayer& layer, double light_pressure, double firm_pressure) {
  map(layer.strength.mapping, BrushControl::pressure, light_pressure, firm_pressure);
  vary(layer.strength.mapping, .04, 18);
  vary(layer.scale.mapping, layer.scale.value * .08, 8);
  vary(layer.rotation.mapping, 7, 6);
  layer.offset_jitter = 1;
}
void tumble(AppearanceEntry& stroke, double jitter) {
  stroke.brush_angle_randomize = true;
  auto& angle = stroke.brush_behavior.write().mappings[Channel::angle];
  angle.variation_minus = jitter;
  angle.variation_plus = jitter;
  angle.variation_method = BrushVariationMethod::independent;
}
void wet_mix(AppearanceEntry& stroke, double wet, double load, double softening) {
  auto& media = stroke.brush_behavior.write().wet;
  media.mixing = true; media.wet = wet; media.load = load; media.softening = softening;
}
void dual_tip(AppearanceEntry& stroke, std::string_view tip, double size, double spacing, double scatter,
              BrushMaskBlend blend, std::string_view grain_key) {
  auto& secondary = stroke.brush_behavior.write().secondary;
  secondary.image = builtin_brush_image(tip); secondary.name = secondary.image.name;
  secondary.tip = BrushTip::image;
  stroke.brush_dual_enabled = true; stroke.brush_dual_blend = blend;
  stroke.brush_dual_size = size; stroke.brush_dual_spacing = spacing; stroke.brush_dual_scatter = scatter;
  stroke.brush_dual_angle_jitter = 180;
  if (grain_key.empty()) return;
  auto& layer = stroke.brush_behavior.write().dual_texture;
  layer.id = make_uuid_v7(); layer.enabled = true; layer.image = builtin_brush_image(grain_key);
  layer.name = layer.image.name; layer.space = BrushMappingSpace::along_stroke;
  layer.strength.value = .4; layer.scale.value = 2;
}

// One graphite lead. A harder lead draws a finer, paler line that rides the top
// of the paper's tooth; a softer one is broader and darker and packs the tooth.
struct PencilLead final {
  const char* name;
  double width;      // the upright point, document units
  double side;       // size factor of the side of the lead, along the lean
  double slimness;   // flattening of the side contact across the lean
  double darkness;   // the darkest tone the lead reaches
  double light_flow;
  double firm_flow;  // graphite laid per contact at no and at full pressure
  double reach;      // how much of the tooth takes graphite (grain brightness)
  double softness;   // how gradually the tooth goes from touched to untouched
};

// A pen in a drawing grip leans 30 to 45 degrees, which must not change the line.
// The lead turns onto its side only below this altitude, and the response is
// complete within `full` of the way from there to flat, so a tablet pen that
// cannot tilt past 60 degrees still reaches the whole side of the lead.
constexpr double kPencilSideAltitude = 42;

void side_response(BrushMapping& mapping, double upright, double side, double full) {
  map(mapping, BrushControl::tilt, upright, side);
  auto& curve = mapping.curve;
  curve.front().out_handle = {full / 3, 1. / 3};
  curve.back().in_handle = {(full - 1) / 3, 0};
  SplineProfilePoint knee;
  knee.id = Uuid{"00000000-0000-7000-8000-000000000003"};
  knee.position = full;
  knee.value = 1;
  knee.in_handle = {-full / 3, -1. / 3};
  knee.out_handle = {(1 - full) / 3, 0};
  curve.insert(curve.begin() + 1, knee);
}

// Graphite on paper. The tip is the lead's contact with the page and the tooth is
// paper grain on a canvas layer, shifted for every stroke so that going over a
// place again reaches the tooth the last stroke missed. With Dry deposition the
// stroke's own coverage fills the tooth it touches: pressure lays more graphite,
// so a light line keeps the paper's texture and a firm one packs it.
void add_pencil(Presets& presets, const PencilLead& lead) {
  auto& pencil = presets.add(lead.name, lead.width, "graphite/tips/lead-point", .08);
  pencil.opacity = lead.darkness;
  pencil.brush_rendering = BrushRendering::build_up;
  auto& behavior = pencil.brush_behavior.write();

  pencil.brush_tilt_cutoff = kPencilSideAltitude;
  side_response(behavior.mappings[Channel::size], 1, lead.side, .35);
  vary(behavior.mappings[Channel::size], .05, 14);
  // Laid over, the lead touches along its side: the point keeps a firm edge under
  // the pen and the contact thins towards the lifted side. It is longer along the
  // lean than across it, so the tip turns with the pen instead of with the path.
  pencil.brush_tilt_shading = 1;
  pencil.brush_follow_path = false;
  map(behavior.mappings[Channel::angle], BrushControl::tilt_direction, -180, 180);
  side_response(behavior.mappings[Channel::flattening], 0, lead.slimness, .35);
  // The side spreads the hand's load over a longer contact, so it cannot press
  // graphite as dark as the point does. Mapped opacity is relative to the
  // preset's own opacity.
  side_response(behavior.mappings[Channel::opacity], lead.darkness, lead.darkness * .7, .2);
  pressure_flow(pencil, lead.light_flow, lead.firm_flow);

  // One grain texel per document unit keeps the tooth as fine as the line.
  auto& tooth = grain(pencil, "graphite/grains/paper-tooth", 1, 8, BrushMappingSpace::canvas);
  tooth.offset_jitter = 1;
  tooth.deposition = true;
  tooth.deposition_softness = lead.softness;
  tooth.contrast = -.6;
  tooth.brightness = lead.reach;
  // Pressure is the contact load: a light line rides higher on the tooth.
  map(tooth.strength.mapping, BrushControl::pressure, .3, 1);

  // The side of the lead only skims the peaks of the tooth, which leaves the open,
  // grainy tone of side shading. Upright, this layer is in full contact everywhere.
  auto& skim = grain(pencil, "graphite/grains/paper-tooth", 1, 8, BrushMappingSpace::canvas);
  skim.name = "Side of the lead";
  skim.offset_jitter = 1;
  skim.deposition = true;
  skim.deposition_softness = .2;
  skim.contrast = -.7;
  skim.brightness = .4;
  side_response(skim.strength.mapping, 1, .9, .35);
}

// An alcohol tone marker for blocking in values. The ink is transparent: one
// pass lays one tone however hard the pen is pressed, and going over it again,
// in the same stroke or a new one, lays a second layer that darkens it. The
// tone is the preset's opacity, which caps each layer; Layered Glaze keeps the
// dabs of one pass from adding up and tells a returning pass from the same one. The nib is a chisel held at a fixed angle, so
// the line is broad across the nib and narrow along it.
void add_tone_marker(Presets& presets, const char* name, double tone) {
  auto& marker = presets.add(name, 40, "ink/tips/hard-round", .05);
  marker.opacity = tone;
  marker.brush_rendering = BrushRendering::layered_glaze;
  // The nib feeds ink at a steady rate, so a slow pen leaves more of it: the ink
  // pools where a stroke starts and in its turns, and a quick run is lighter.
  // The mapping also overrides Paint Layer's generic pressure-opacity fallback.
  auto& feed = marker.brush_behavior.write().mappings[Channel::opacity];
  map(feed, BrushControl::velocity, 1, .7);
  feed.input_range = 1800;
  marker.brush_follow_path = false;
  marker.brush_angle = 35;
  marker.brush_flattening = .6;
  // A felt nib gives a little under the hand.
  pressure_size(marker, .12);

  // The paper does not take the ink evenly. Soft clouds are the uneven soaking of
  // a broad wash, and the fine mottling is the paper's fibre showing through.
  // Both are fixed to the page and shifted for every stroke, so a second layer
  // evens out what the first one left. Brightness keeps the preset's tone as the
  // average of the mottled wash instead of its darkest point.
  // Ink drawn to the edge of the wet stroke dries as a darker rim.
  auto& wet = marker.brush_behavior.write().wet;
  wet.edges = true;
  wet.edge_width = .08;
  wet.edge_amount = .18;
  wet.edge_darken = 0;
  wet.edge_variation = 0;
  wet.edge_grain = 0;

  auto& soak = grain(marker, "watercolor/grains/clouds", .5, 3, BrushMappingSpace::canvas);
  soak.name = "Uneven soaking";
  soak.offset_jitter = 1;
  soak.brightness = .25;
  auto& fibre = grain(marker, "paper/grains/wet-paper", .7, 4, BrushMappingSpace::canvas);
  fibre.name = "Paper fibre";
  fibre.offset_jitter = 1;
  fibre.brightness = .2;
}

void add_drawing_presets(Presets& presets) {
  presets.category("Pencil");
  add_pencil(presets, {"HB Pencil", 6, 4.5, .6, .62, .06, .28, .36, .8});
  add_pencil(presets, {"2B Pencil", 8, 6, .6, .85, .05, .32, .38, .9});
  add_pencil(presets, {"6B Pencil", 11, 7, .6, 1, .06, .45, .42, 1});
  // A waxy colored lead for underdrawing and revision passes, used in blue or
  // red: broader and smoother on the tooth than graphite, and it never gets black,
  // so the clean line drawn over it stays readable.
  add_pencil(presets, {"Rough Pencil", 9, 6, .6, .75, .1, .42, .5, 1});

  presets.category("Marker");
  add_tone_marker(presets, "Tone Marker 20%", .2);
  add_tone_marker(presets, "Tone Marker 40%", .4);
  add_tone_marker(presets, "Tone Marker 60%", .6);
  add_tone_marker(presets, "Tone Marker 80%", .8);

  presets.category("Charcoal & Pastel");
  // The tip supplies a firm, irregular edge. Tilt-controlled grain supplies the
  // pores, so permanent holes in the tip cannot weaken the loaded charcoal side.
  auto& shading = presets.add("Charcoal Shading", 14, "ink/tips/ink-round", .1);
  // A flat response also overrides Paint Layer's generic pressure-opacity fallback.
  pressure_opacity(shading, 0);
  shading.brush_tilt_shading = 1;
  shading.brush_rendering = BrushRendering::build_up;
  // The broad side appears with tilt; pressure controls pigment independently.
  map(shading.brush_behavior.write().mappings[Channel::size], BrushControl::tilt, .28, 1.2);
  map(shading.brush_behavior.write().mappings[Channel::flattening], BrushControl::tilt, .05, .4);
  shading.brush_follow_path = false;
  map(shading.brush_behavior.write().mappings[Channel::angle], BrushControl::tilt_direction, -180, 180);
  vary(shading.brush_behavior.write().mappings[Channel::size], .08, 18);
  vary(shading.brush_behavior.write().mappings[Channel::flattening], .08, 9);
  // Each dab turns a little on its own, so the lead's grain never lines up.
  auto& shading_angle = shading.brush_behavior.write().mappings[Channel::angle];
  shading_angle.variation_minus = 9;
  shading_angle.variation_plus = 9;
  shading_angle.variation_method = BrushVariationMethod::independent;
  shading.brush_scatter = .01;
  shading.brush_flip_x_jitter = .5; shading.brush_flip_y_jitter = .5;
  auto& shading_grain = grain(shading, "charcoal-pastel/grains/coarse-charcoal", 1, 9);
  shading_grain.deposition = true;
  living_grain(shading_grain, 0, 1); shading_grain.strength.mapping.variation_minus = shading_grain.strength.mapping.variation_plus = 0;
  shading_grain.zoom = .1; shading_grain.contrast = .35; shading_grain.brightness = .05;
  shading_grain.rotation.mapping.variation_minus = shading_grain.rotation.mapping.variation_plus = 180; shading_grain.rotation.mapping.variation_method = BrushVariationMethod::independent;

  auto& charcoal = presets.add("Charcoal Block", 32, "charcoal-pastel/tips/charcoal-block", .12);
  // Author a firm contact from the scanned tip; the grain supplies sparse pigment,
  // so gray pixels in the source mask must not wash out every surviving mark.
  auto& charcoal_tip = charcoal.brush_behavior.write().tip_image;
  std::vector<std::uint8_t> contact_pixels(charcoal_tip.pixels.begin(), charcoal_tip.pixels.end());
  for (auto& value : contact_pixels) value = std::uint8_t(std::clamp((int(value) - 20) * 8, 0, 255));
  charcoal_tip.pixels = std::move(contact_pixels); charcoal_tip.name = "Charcoal block contact";
  charcoal.brush_angle = 90; charcoal.brush_rendering = BrushRendering::build_up;
  pressure_size(charcoal, .45); pressure_opacity(charcoal, 0);
  map(charcoal.brush_behavior.write().mappings[Channel::flattening], BrushControl::tilt, .45, .05);
  vary(charcoal.brush_behavior.write().mappings[Channel::angle], 6);
  vary(charcoal.brush_behavior.write().mappings[Channel::size], .09, 17);
  vary(charcoal.brush_behavior.write().mappings[Channel::flattening], .08, 8);
  charcoal.brush_scatter = .035;
  auto& charcoal_grain = grain(charcoal, "charcoal-pastel/grains/burnt-charcoal", 1, 3.6);
  charcoal_grain.movement = .8; charcoal_grain.zoom = .1;
  charcoal_grain.deposition = true;
  living_grain(charcoal_grain, 0, 1); charcoal_grain.strength.mapping.variation_minus = charcoal_grain.strength.mapping.variation_plus = 0;
  charcoal_grain.contrast = 0; charcoal_grain.brightness = .4;
  charcoal_grain.rotation.mapping.variation_minus = charcoal_grain.rotation.mapping.variation_plus = 180; charcoal_grain.rotation.mapping.variation_method = BrushVariationMethod::independent;
  charcoal.brush_flip_x_jitter = .5; charcoal.brush_flip_y_jitter = .5;

  presets.category("Pen");
  auto& ink = presets.add("Dry Ink Brush", 14, "ink/tips/ink-round", .12);
  pressure_size(ink, .88); pressure_opacity(ink, .45); pressure_flow(ink, .3, 1);
  ink.brush_rendering = BrushRendering::intense_glaze;
  ink.brush_taper_start = .018; ink.brush_taper_end = .07; ink.brush_taper_opacity = .25;
  vary(ink.brush_behavior.write().mappings[Channel::size], .06, 14);
  vary(ink.brush_behavior.write().mappings[Channel::angle], 5, 9);
  auto& ink_grain = grain(ink, "ink/grains/dry-ink", 1, 3.2);
  ink_grain.movement = .32; ink_grain.zoom = .15;
  living_grain(ink_grain, 1, .97); ink_grain.strength.mapping.variation_minus = ink_grain.strength.mapping.variation_plus = 0;
  ink_grain.rotation.mapping.variation_minus = ink_grain.rotation.mapping.variation_plus = 180; ink_grain.rotation.mapping.variation_method = BrushVariationMethod::independent;
  ink_grain.contrast = .72; ink_grain.brightness = .22;
  map(ink_grain.scale.mapping, BrushControl::velocity, 2.8, 4.2);
  ink_grain.scale.mapping.input_range = 1200;

  presets.category("Airbrush");
  auto& air = presets.add("Soft Airbrush", 64, {}, .035);
  air.brush_family = BrushFamily::textured; air.brush_texture = BrushTexture::soft;
  air.brush_texture_amount = 1; air.brush_rendering = BrushRendering::build_up;
  pressure_opacity(air, .9); pressure_flow(air, .015, .24);
  air.brush_behavior.write().pen.pressure_smoothing = .2;
}
}  // namespace vecto::core::brush_media
