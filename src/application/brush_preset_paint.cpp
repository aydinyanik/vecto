#include "brush_preset_media.hpp"
#include "brush_preset_art.hpp"

namespace vecto::core::brush_media {
namespace {
void paint_response(AppearanceEntry& stroke, double size, double low_flow, double high_flow) {
  pressure_size(stroke, size); pressure_opacity(stroke, .65, .95);
  pressure_flow(stroke, low_flow, high_flow);
  stroke.brush_rendering = BrushRendering::intense_glaze;
  vary(stroke.brush_behavior.write().mappings[kBrushFlowChannel], .045, 10);
}
}

void add_paint_presets(Presets& presets) {
  constexpr auto tip = BrushMappingSpace::tip;
  presets.category("Paintbrush");
  auto& flat = presets.add("Flat Gouache", 32, {}, .1);
  contact(flat, 1301, .24, .4); paint_response(flat, .35, .28, .95);
  flat.brush_flattening = .08;
  auto& gouache = grain(flat, "acrylic-gouache/grains/gouache-wash", .9, 3.8);
  gouache.movement = .8; gouache.zoom = .25; living_grain(gouache, .95, .8);
  gouache.contrast = .7; gouache.brightness = -.15;
  flat.brush_taper_end = .025;

  auto& dry = presets.add("Dry Bristle", 36, "oil/tips/bristle-comb", .12);
  dry.brush_angle = 90; paint_response(dry, .45, .12, .8);
  vary(dry.brush_behavior.write().mappings[kBrushAngleChannel], 2, 7);
  vary(dry.brush_behavior.write().mappings[kBrushFlatteningChannel], .06, 9);
  auto& streaks = grain(dry, "ink/grains/dry-ink", 1, 3.5);
  streaks.movement = .2; streaks.zoom = .1; living_grain(streaks, 1, .98);
  streaks.strength.mapping.variation_minus = streaks.strength.mapping.variation_plus = 0; streaks.contrast = .65; streaks.brightness = .1;
  streaks.rotation.value = -90;
  // A sparse second contact breaks up bristles without a paper-shaped stencil.
  dual_tip(dry, "graphite/tips/distressed-round", .8, .12, .035, BrushMaskBlend::multiply);
  dry.brush_dual_strength = .25; dry.brush_dual_size_jitter = .08;
  dry.brush_taper_end = .04;

  presets.category("Oil & Acrylic");
  auto& mixer = presets.add("Wet Paint Mixer", 72, {}, .025);
  contact(mixer, 1709, .36, .7);
  pressure_size(mixer, .35); pressure_opacity(mixer, .2, .9); pressure_flow(mixer, .65, 1);
  mixer.brush_rendering = BrushRendering::glaze;
  wet_mix(mixer, .95, .30, .12);
  auto& wet = mixer.brush_behavior.write().wet;
  wet.dry_out = .065; wet.pressure_mix = .3;
  wet.blur = .07; wet.blur_jitter = .35; wet.wetness_jitter = .12;
  auto& mixer_grain = grain(mixer, "acrylic-gouache/grains/gouache-wash", .3, 2.2, tip);
  living_grain(mixer_grain, .42, .18);
  // Tip grain participates in feedback; stroke grain and Dual Brush do not.
  auto& filaments = grain(mixer, "oil/tips/bristle-comb", .2, 1, tip);
  filaments.rotation.value = 90; vary(filaments.scale.mapping, .06, 5);
  vary(filaments.strength.mapping, .035, 12);

  auto& acrylic = presets.add("Loaded Acrylic", 40, {}, .1);
  contact(acrylic, 1907, .28, .8); paint_response(acrylic, .35, .4, 1);
  auto& acrylic_grain = grain(acrylic, "charcoal-pastel/grains/oil-pastel", .8, 3.5);
  acrylic_grain.movement = .25; acrylic_grain.zoom = .3; living_grain(acrylic_grain, .9, .65);
  acrylic_grain.contrast = .6;
  auto& bristles = grain(acrylic, "oil/tips/bristle-comb", .25, 1.2, tip);
  bristles.rotation.value = 90; living_grain(bristles, .7, .4);

  auto& oil = presets.add("Oil Filbert", 40, {}, .025);
  contact(oil, 2017, .44, .3); paint_response(oil, .55, .4, .95);
  wet_mix(oil, .65, .7, .08);
  auto& oil_wet = oil.brush_behavior.write().wet;
  oil_wet.dry_out = .045; oil_wet.pressure_mix = .5; oil_wet.wetness_jitter = .08;
  auto& oil_grain = grain(oil, "oil/tips/bristle-comb", .35, 1.1, tip);
  oil_grain.rotation.value = 90; living_grain(oil_grain, .85, .45);

  presets.category("Watercolor");
  auto& wash = presets.add("Watercolor Wash", 54, "watercolor/tips/feathered-wash", .12);
  wash.opacity = .55;
  pressure_size(wash, .4); pressure_opacity(wash, .75, .55); pressure_flow(wash, .06, .3);
  wash.brush_rendering = BrushRendering::build_up; tumble(wash, 180);
  vary(wash.brush_behavior.write().mappings[kBrushFlatteningChannel], .07, 8);
  auto& clouds = grain(wash, "watercolor/grains/clouds", .55, 1.1);
  clouds.movement = .9; clouds.zoom = .35; living_grain(clouds, .95, .85);
  clouds.contrast = .6; clouds.brightness = -.1;
  auto& wash_wet = wash.brush_behavior.write().wet;
  wash_wet.edges = true; wash_wet.edge_width = .08; wash_wet.edge_amount = .22; wash_wet.edge_darken = 0;
  wash_wet.edge_variation = 0; wash_wet.edge_grain = 0;

  auto& detail = presets.add("Watercolor Detail", 14, "watercolor/tips/fibre-bleed", .1);
  detail.opacity = .72;
  pressure_size(detail, .85); pressure_opacity(detail, .8, .72); pressure_flow(detail, .03, .25);
  detail.brush_rendering = BrushRendering::build_up; detail.brush_taper_end = .05;
  tumble(detail, 180);
  auto& pigment = grain(detail, "watercolor/grains/clouds", .3, 2.3);
  pigment.movement = .8; living_grain(pigment, .85, .65);
  pigment.contrast = .55;
  auto& detail_wet = detail.brush_behavior.write().wet;
  detail_wet.edges = true; detail_wet.edge_width = .06; detail_wet.edge_amount = .28; detail_wet.edge_darken = 0;
  detail_wet.edge_variation = 0; detail_wet.edge_grain = 0;

  presets.category("Splatter");
  auto& splatter = presets.add("Fine Ink Splatter", 32, "watercolor/tips/fine-splatter", .4);
  // Variant groups change the droplets themselves; the image grain adds soft
  // pigment breakup inside those droplets rather than repeating a splash photo.
  splatter.brush_family = BrushFamily::scatter;
  splatter.brush_tip = BrushTip::round; splatter.brush_behavior.write().tip_image = {};
  splatter.brush_variants = BrushVariants::random;
  for (std::uint32_t variant = 0; variant < 6; ++variant)
    for (auto shape : brush_art::spray_cluster(2503 + variant * 7919)) {
      shape.variant = variant; splatter.brush_art.push_back(std::move(shape));
    }
  pressure_size(splatter, .35); pressure_opacity(splatter, .5);
  tumble(splatter);
  splatter.brush_behavior.write().mappings[kBrushSizeChannel].variation_minus = .55;
  splatter.brush_scatter = .65; splatter.brush_scatter_x = .25;
  map(splatter.brush_behavior.write().mappings[kBrushSpacingChannel], BrushControl::pressure, .8, .18);
  for (const std::size_t channel : {kBrushSizeChannel, kBrushScatterXChannel, kBrushScatterYChannel})
    splatter.brush_behavior.write().mappings[channel].variation_method = BrushVariationMethod::independent;
  auto& droplets = grain(splatter, "watercolor/tips/fine-splatter", .18, 2, tip);
  living_grain(droplets, .28, .12);
}
}  // namespace vecto::core::brush_media
