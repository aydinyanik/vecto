#include "modifier_demo_scene.hpp"
#include "vecto/core/grid_warp_animation.hpp"
#include <stdexcept>

namespace help_demo {
using namespace vecto::core;
namespace {
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
Uuid reference(Document& d, Uuid board, Uuid viewport, std::vector<PathAnchorIntent> anchors,
               const char* label) {
  PathContourIntent contour;
  contour.id = make_uuid_v7(); contour.anchors = std::move(anchors);
  for (std::size_t i = 1; i < contour.anchors.size(); ++i) contour.segments.push_back(make_uuid_v7());
  const auto id = d.create_path({board,viewport,1},{{105,120},0,{1,1}},{contour});
  require(d.find_path(id),"Create deformer reference curve");
  auto path = *d.find_path(id); path.name = label;
  require(d.replace_path(id,path),"Name deformer reference curve");
  style(d,id,true,{123,206,210,255},1.5);
  return id;
}
} // namespace

std::optional<DeformerKind> deformer_kind(Kind kind) {
  switch (kind) {
#define DEFORMER(name) case Kind::name: return DeformerKind::name;
    DEFORMER(bend) DEFORMER(wave) DEFORMER(twist) DEFORMER(taper)
    DEFORMER(envelope) DEFORMER(perspective) DEFORMER(grid_warp)
    DEFORMER(spline) DEFORMER(curl) DEFORMER(bulge_pinch) DEFORMER(circle_inversion)
    DEFORMER(mobius) DEFORMER(julia) DEFORMER(spirograph) DEFORMER(stroke_width)
    DEFORMER(grid_snap) DEFORMER(inflate) DEFORMER(angle_snap) DEFORMER(slice_extend)
#undef DEFORMER
    case Kind::rounding: case Kind::trim: return {};
  }
  return {};
}
bool stroke_only(Kind kind) {
  return kind == Kind::trim || kind == Kind::wave ||
         kind == Kind::curl || kind == Kind::spirograph || kind == Kind::stroke_width ||
         kind == Kind::grid_snap || kind == Kind::angle_snap;
}
void style(Document& d, Uuid id, bool stroke, Color color, double width) {
  AppearanceEntry paint;
  paint.id = make_uuid_v7(); paint.kind = stroke ? AppearanceEntryKind::stroke : AppearanceEntryKind::fill;
  paint.color = color; paint.stroke_width = width; paint.stroke_cap = StrokeCap::round;
  require(d.appearance.apply_appearance_entry(id,paint),"Style wordmark appearance");
  const AppearanceTarget target{AppearanceOwnerKind::base,id};
  const auto entries = *d.appearance.appearance_entries(target);
  for (const auto& entry : entries) {
    AppearanceProperties properties; properties.enabled = entry.kind == paint.kind;
    require(d.appearance.set_appearance_properties({{target,entry.id}},properties),"Enable wordmark paint");
  }
}
void prepare_deformer(Document& d, Uuid board, Uuid viewport, Uuid modifier) {
  auto intent = *d.find_bend(modifier);
  intent.strength = 90; intent.frequency = 2; intent.amplitude = 14;
  intent.space_mode = DeformerSpaceMode::field_2d;
  switch (intent.kind) {
    case DeformerKind::taper: intent.amount = 65; break;
    case DeformerKind::spline:
      intent.start = .12; intent.end = .88;
      intent.spline = reference(d,board,viewport,{
          {make_uuid_v7(),{0,80},{},Point{100,-100}},
          {make_uuid_v7(),{215,45},Point{-80,0},Point{80,0}},
           {make_uuid_v7(),{430,80},Point{-100,100},{}}},"Spline guide");
      intent.rail = reference(d,board,viewport,{
          {make_uuid_v7(),{0,15},{},Point{100,-70}},
          {make_uuid_v7(),{215,-10},Point{-80,0},Point{80,0}},
          {make_uuid_v7(),{430,15},Point{-100,70},{}}},"Spline rail");
      break;
    case DeformerKind::curl:
      intent.start = .16; intent.end = .84; intent.curl_coil = .5; break;
    case DeformerKind::bulge_pinch:
      intent.radial_radius = 2.2; intent.radial_scale = .7; break;
    case DeformerKind::circle_inversion:
      intent.radial_center = {.5,1.25}; intent.radial_radius = 1.1;
      intent.inversion_center_limit = .25; break;
    case DeformerKind::mobius: intent.mobius.coefficients[2] = {.18,.12}; break;
    case DeformerKind::julia: intent.julia.strength = .18; break;
    case DeformerKind::spirograph:
      intent.spirograph.travel_length = 650; intent.spirograph.cycle_length = 40;
      intent.spirograph.amplitude = 7; break;
    case DeformerKind::inflate: intent.inflate.amount = 10; break;
    case DeformerKind::slice_extend:
      intent.slice_extend.cutters = reference(d,board,viewport,{
          {make_uuid_v7(),{215,42},{},{}}, {make_uuid_v7(),{215,78},{},{}}},"Slice cutter");
      intent.slice_extend.distance = 45; intent.slice_extend.blend_width = 25;
      break;
    default: break;
  }
  require(d.replace_bend(modifier,intent),"Configure deformation example");
}
std::string demo_property(const Document& d, Uuid modifier, const std::string& property) {
  constexpr std::string_view prefix = "grid_warp.point.item.";
  if (!property.starts_with(prefix)) return property;
  const auto* bend = d.find_bend(modifier);
  require(bend && bend->grid_knots.size() > 5,"Grid Warp example requires an interior knot");
  return grid_warp_animation_property(bend->grid_knots[5].id,property.substr(prefix.size()));
}
} // namespace help_demo
