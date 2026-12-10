#include "brush_preset_art.hpp"
#include "brush_preset_geometry.hpp"
#include "brush_preset_media.hpp"
#include "vecto/core/brush_library.hpp"
#include "vecto/core/brush_properties.hpp"

namespace vecto::core {
namespace {
enum Channel : std::size_t {
  size = kBrushSizeChannel, angle = kBrushAngleChannel, flattening = kBrushFlatteningChannel,
  scatter_x = kBrushScatterXChannel, scatter_y = kBrushScatterYChannel, hue = kBrushHueChannel,
  brightness = kBrushBrightnessChannel, opacity = kBrushOpacityChannel
};
// Scatter channels read independent random values so stamps do not line up
// along a smooth noise curve.
void independent_jitter(AppearanceEntry& stroke) {
  for (const std::size_t channel : {size, angle, flattening, scatter_x, scatter_y, hue, brightness})
    stroke.brush_behavior.write().mappings[channel].variation_method = BrushVariationMethod::independent;
}
// Guides fitting keeps taper and end artwork a fixed number of brush widths long,
// so a stroke's ends look the same at every size and length.
void fixed_ends(AppearanceEntry& stroke, double start, double end) {
  stroke.brush_fitting = BrushFitting::guides;
  stroke.brush_guide_start = start; stroke.brush_guide_end = end;
}
// Shapes carry only alpha or a grey luminance; hue always comes from the stroke.
void artwork(AppearanceEntry& stroke, std::vector<BrushArtShape> art,
             BrushColorization colorization = BrushColorization::stroke_color) {
  stroke.brush_art = std::move(art);
  stroke.brush_colorization = colorization;
}
void tile(AppearanceEntry& stroke, std::vector<BrushArtShape> art, double period, double overlap = 1) {
  stroke.brush_spacing = brush_art::geometry::pattern_spacing(art, period, overlap);
  artwork(stroke, std::move(art));
}
void scatter(AppearanceEntry& stroke, double spacing, double across, double along, double size_jitter, double rotation) {
  stroke.brush_spacing = spacing; stroke.brush_scatter = across; stroke.brush_scatter_x = along;
  // Stamps shrink by up to `size_jitter` of their size and turn up to `rotation` degrees either way.
  auto& mappings = stroke.brush_behavior.write().mappings;
  mappings[Channel::size].variation_minus = size_jitter;
  mappings[Channel::angle].variation_minus = rotation;
  mappings[Channel::angle].variation_plus = rotation;
  independent_jitter(stroke);
}
// Several seeds of one design, each its own variant group, so random stamps differ.
template<class Make> std::vector<BrushArtShape> variants(std::uint32_t count, std::uint64_t seed, Make make) {
  std::vector<BrushArtShape> result;
  for (std::uint32_t i = 0; i < count; ++i)
    for (auto shape : make(seed + 7919 * i)) { shape.variant = i; result.push_back(std::move(shape)); }
  return result;
}
void random_variants(AppearanceEntry& stroke) { stroke.brush_variants = BrushVariants::random; }
// Smooth per-pixel texture on top of the vector artwork. Canvas space keeps paper
// grain fixed to the page; along-stroke texture follows the brush.
void texture(AppearanceEntry& stroke, BrushTexture kind, double strength, double scale,
             BrushMappingSpace space = BrushMappingSpace::along_stroke) {
  BrushTextureLayer layer;
  layer.id = make_uuid_v7(); layer.name = "Texture"; layer.procedural = kind; layer.space = space;
  layer.strength.value = strength; layer.scale.value = scale;
  stroke.brush_behavior.write().textures.push_back(std::move(layer));
}
// Hand-inked brushes print through paper tooth: fine speckle inside the ink and a
// broken, toothy edge, fixed to the page like the reference ink brushes.
void paper_tooth(AppearanceEntry& stroke) { texture(stroke, BrushTexture::grain, .5, .4, BrushMappingSpace::canvas); }
void along_stroke(BrushMapping& mapping, double minimum, double maximum) {
  mapping.control = BrushControl::custom_curve; mapping.minimum = minimum; mapping.maximum = maximum;
}
}  // namespace

namespace {
std::vector<BrushPreset> generate_builtin_brush_presets() {
  std::vector<BrushPreset> result;
  std::string category;
  const auto add = [&](std::string name, BrushFamily family, double size, double minimum_pressure) -> AppearanceEntry& {
    BrushPreset preset;
    preset.name = std::move(name); preset.builtin = true; preset.category = category;
    auto& stroke = preset.stroke;
    stroke.id = make_uuid_v7();
    stroke.kind = AppearanceEntryKind::stroke;
    stroke.color = StrokeIntent{}.color;
    stroke.brush_family = family; stroke.stroke_width = size;
    stroke.brush_preserve_color = false;
    auto& pressure = stroke.brush_behavior.write().mappings[Channel::size];
    pressure.control = minimum_pressure < 1 ? BrushControl::pressure : BrushControl::none;
    pressure.minimum = minimum_pressure;
    result.push_back(std::move(preset));
    return result.back().stroke;
  };
  namespace art = brush_art;

  category = "Pen";
  add("Technical Pen", BrushFamily::basic, 2, 1);
  // Fineliner nibs leave round ends; pressure alone gives its slight variation.
  add("Fineliner", BrushFamily::basic, 3, .75);
  auto& g_pen = add("G-Pen", BrushFamily::basic, 8, .06);
  g_pen.brush_taper_start = .2; g_pen.brush_taper_end = .35;
  fixed_ends(g_pen, .2, .65);
  // A pointed nib swells on downstrokes and leaves hairlines on upstrokes.
  auto& dip_pen = add("Dip Pen", BrushFamily::calligraphic, 9, .1);
  dip_pen.brush_angle = 0; dip_pen.brush_flattening = .8; dip_pen.brush_follow_path = false;
  dip_pen.brush_taper_start = .15; dip_pen.brush_taper_end = .3;
  fixed_ends(dip_pen, .15, .7);
  auto& brush_pen = add("Brush Pen", BrushFamily::calligraphic, 14, .12);
  brush_pen.brush_angle = 35; brush_pen.brush_flattening = .6; brush_pen.brush_follow_path = false;
  brush_pen.brush_taper_start = .25; brush_pen.brush_taper_end = .45;
  fixed_ends(brush_pen, .25, .55);
  // Inking: a crisp pressure liner, ink dragged over paper tooth,
  // and ink feathering into the paper fibres.
  auto& studio = add("Studio Pen", BrushFamily::basic, 10, .15);
  studio.brush_taper_start = .15; studio.brush_taper_end = .25;
  fixed_ends(studio, .12, .8);

  category = "Calligraphy";
  auto& broad_edge = add("Broad-Edge Calligraphy", BrushFamily::calligraphic, 18, .7);
  broad_edge.brush_angle = 40; broad_edge.brush_flattening = .92; broad_edge.brush_follow_path = false;

  brush_media::Presets media{result};
  brush_media::add_drawing_presets(media);
  brush_media::add_paint_presets(media);

  category = "Ink & Engraving";
  auto& wood = add("Wood Engraving", BrushFamily::art, 28, .5);
  artwork(wood, art::wood_engraving(89)); fixed_ends(wood, .12, .55); paper_tooth(wood);
  auto& scratches = add("Quick Scratches", BrushFamily::art, 22, .5);
  artwork(scratches, art::quick_scratches(97)); fixed_ends(scratches, .12, .55); paper_tooth(scratches);
  auto& velocity = add("Velocity", BrushFamily::art, 20, .4);
  artwork(velocity, art::velocity(101)); fixed_ends(velocity, .06, .5); paper_tooth(velocity);
  auto& shaky = add("Shaky Liner", BrushFamily::art, 6, .5);
  artwork(shaky, art::shaky_liner(103)); fixed_ends(shaky, .03, .84); paper_tooth(shaky);

  category = "Hatching";
  auto& dashed = add("Hand-Dashed", BrushFamily::scatter, 6, 1);
  artwork(dashed, variants(4, 127, art::ink_dash)); random_variants(dashed); paper_tooth(dashed);
  scatter(dashed, 1.3, .03, .08, .15, 2);

  category = "Diagram";
  auto& annotation = add("Annotation Arrow", BrushFamily::art, 24, 1);
  artwork(annotation, art::annotation_arrow(2)); fixed_ends(annotation, .05, .8);
  auto& connector = add("Flow Connector", BrushFamily::art, 16, 1);
  artwork(connector, art::flow_connector()); fixed_ends(connector, .1, .85);
  auto& callout = add("Callout Leader", BrushFamily::art, 16, 1);
  artwork(callout, art::callout_leader()); fixed_ends(callout, .1, .95);
  auto& redline = add("Spec Redline", BrushFamily::art, 16, 1);
  artwork(redline, art::spec_redline()); fixed_ends(redline, .08, .92);
  auto& route = add("Route Line", BrushFamily::art, 18, 1);
  artwork(route, art::route_line(), BrushColorization::tints); fixed_ends(route, .1, .88);
  auto& timeline = add("Timeline", BrushFamily::art, 16, 1);
  artwork(timeline, art::timeline()); fixed_ends(timeline, .12, .9);
  auto& circuit = add("Circuit Trace", BrushFamily::art, 14, 1);
  artwork(circuit, art::circuit_trace()); fixed_ends(circuit, .1, .9);

  category = "Decorative";
  auto& underline = add("Emphasis Underline", BrushFamily::art, 22, 1);
  artwork(underline, art::emphasis_underline(61));
  auto& trail = add("Motion Trail", BrushFamily::art, 30, 1);
  artwork(trail, art::motion_trail()); fixed_ends(trail, 0, .84);
  auto& dot_trail = add("Dot Trail", BrushFamily::pattern, 14, 1);
  artwork(dot_trail, art::dot()); dot_trail.brush_spacing = 1.8;
  along_stroke(dot_trail.brush_behavior.write().mappings[Channel::size], .2, 1);
  along_stroke(dot_trail.brush_behavior.write().mappings[Channel::opacity], .15, 1);

  category = "Line Pattern";
  auto& dash = add("Rounded Dash", BrushFamily::pattern, 6, 1);
  artwork(dash, art::rounded_dash()); dash.brush_spacing = 1.55;
  auto& dotted = add("Dotted Line", BrushFamily::pattern, 6, 1);
  artwork(dotted, art::dot()); dotted.brush_spacing = 2;
  auto& stitch = add("Stitch", BrushFamily::pattern, 3, 1);
  tile(stitch, art::stitch(), 6.6);
  auto& squiggle = add("Squiggle", BrushFamily::pattern, 14, 1);
  tile(squiggle, art::squiggle(), 2, .995);
  auto& zigzag = add("Zigzag", BrushFamily::pattern, 14, 1);
  tile(zigzag, art::zigzag(), 2, .995);
  auto& loops = add("Loop Doodle", BrushFamily::pattern, 18, 1);
  tile(loops, art::loop_doodle(), 1.1, .995);
  auto& marching = add("Marching Dots", BrushFamily::pattern, 8, 1);
  tile(marching, art::marching_dots(), 2.4);

  for (auto& preset : result) activate_brush(preset.stroke);
  return result;
}
}  // namespace

// The procedural artwork is generated once; every call still returns presets
// with their own ids, as callers may adopt them independently.
std::vector<BrushPreset> builtin_brush_presets() {
  static const auto generated = generate_builtin_brush_presets();
  auto result = generated;
  for (auto& preset : result) {
    preset.id = make_uuid_v7();
    auto& stroke = preset.stroke;
    stroke.id = make_uuid_v7();
    const auto& behavior = stroke.brush_behavior.get();
    if (behavior.textures.empty() && behavior.dual_texture.id.empty()) continue;
    auto& layers = stroke.brush_behavior.write();
    for (auto& layer : layers.textures) layer.id = make_uuid_v7();
    if (!layers.dual_texture.id.empty()) layers.dual_texture.id = make_uuid_v7();
  }
  return result;
}
}  // namespace vecto::core
