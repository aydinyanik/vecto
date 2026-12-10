#include "modifier_demos.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <tuple>

namespace help_demo {
using namespace vecto::core;
void append_deformer_recipes(std::vector<Recipe>& result) {
  const auto add = [&](Kind kind, std::string property, std::string label,
                       std::vector<AnimationValue> values, bool discrete = false) -> Recipe& {
    result.push_back({kind,std::move(property),std::move(label),std::move(values),discrete});
    return result.back();
  };
  const auto number = [&](Kind kind, std::string property, std::string label, double low, double high,
                          std::string suffix = "") -> Recipe& {
    auto& r = add(kind,std::move(property),std::move(label),{low,high}); r.suffix = std::move(suffix); return r;
  };
  const auto toggle = [&](Kind kind, const char* property, const char* label) -> Recipe& {
    return add(kind,property,label,{false,true},true);
  };
  const auto axis = [&](Kind kind) {
    add(kind,"bend.axis","Axis",{std::string(bend_axis_name(BendAxis::horizontal)),
        std::string(bend_axis_name(BendAxis::vertical))},true);
  };
  number(Kind::twist,"bend.strength","Twist angle",-100,100,"°"); axis(Kind::twist);
  number(Kind::taper,"deformer.amount","Taper amount",-75,75,"%"); axis(Kind::taper);
  for (const auto& corner : {"top_left","top_right","bottom_right","bottom_left"}) {
    const bool right = std::string(corner).find("right") != std::string::npos;
    const bool bottom = std::string(corner).starts_with("bottom");
    for (const auto& component : {"x","y"}) {
      const double base = std::string(component) == "x" ? right : bottom;
      auto& r = number(Kind::envelope,std::string("envelope.")+corner+'.'+component,
          std::string(corner)+" "+component,base-.25,base+.25);
      r.note = "One corner moves in normalized cage space while the other three stay fixed.";
    }
  }
  number(Kind::perspective,"perspective.horizontal","Horizontal convergence",-.6,.6);
  number(Kind::perspective,"perspective.vertical","Vertical convergence",-.6,.6);
  for (const auto& [field,label,low,high] : {
       std::tuple{"position.x","Interior knot — X",.18,.62},
       {"position.y","Interior knot — Y",.0,.85},
       {"handle_u.y","Horizontal tangent — Y",-.8,.8},
       {"handle_v.x","Vertical tangent — X",-.8,.8}}) {
    auto& r = number(Kind::grid_warp,std::string("grid_warp.point.item.")+field,label,low,high);
    r.note = "A single interior knot of the 4 × 4 lattice moves or changes its tangent. Lattice topology stays fixed.";
  }
  number(Kind::spline,"spline.offset","Offset along guide",-.12,.12,"%").display_scale = 100;
  add(Kind::spline,"spline.fit_mode","Keep Size / Stretch",{std::string("keep-size"),std::string("stretch")},true);
  add(Kind::spline,"spline.boundary_mode","Extend / Clamp",{std::string("extend"),std::string("clamp")},true)
      .settings = {{"spline.offset",.35}};
  toggle(Kind::spline,"spline.orient","Follow guide direction");
  toggle(Kind::spline,"spline.reverse","Reverse guide direction");
  number(Kind::spline,"spline.scale","Global scale",.55,1.45);
  number(Kind::spline,"spline.rotation","Global rotation",-35,35,"°");
  number(Kind::spline,"spline.normal_offset","Normal offset",-25,25);
  toggle(Kind::spline,"spline.stretch_to_rail","Stretch to rail");
  toggle(Kind::spline,"spline.align_baseline","Align baseline to spline");
  number(Kind::spline,"bend.start","Guide start limit",0,.35,"%").display_scale = 100;
  number(Kind::spline,"bend.end","Guide end limit",.65,1,"%").display_scale = 100;
  for (auto& r : result) if (r.kind == Kind::spline)
    r.note = "The teal curve is an actual referenced spline. The wordmark remains editable source artwork.";

  number(Kind::curl,"curl.amount","Curl amount",-1,1);
  number(Kind::curl,"curl.coil","Coil tightness",0,1);
  number(Kind::curl,"curl.offset","Retained interval offset",-.12,.12);
  for (const auto& end : {"start","end"}) {
    toggle(Kind::curl,(std::string("curl.")+end+".enabled").c_str(),(std::string("Curl ")+end).c_str());
    toggle(Kind::curl,(std::string("curl.")+end+".flip").c_str(),(std::string("Flip ")+end).c_str());
  }
  number(Kind::curl,"bend.start","Retained start",0,.3,"%").display_scale = 100;
  number(Kind::curl,"bend.end","Retained end",.7,1,"%").display_scale = 100;
  add(Kind::curl,"curl.distribution","Simultaneous / sequential",{std::string("simultaneous"),std::string("sequential")},true);
  auto& network = toggle(Kind::curl,"curl.connected_network","Connected network"); network.network = true;
  for (auto& r : result) if (r.kind == Kind::curl)
    r.note = r.network ? "Open wordmark strokes sit above a connected branch, showing how curl crosses a shared junction." :
        "The wordmark contours are opened so their free ends can curl. Compare the original outline to locate the removed closing edges.";

  number(Kind::bulge_pinch,"radial.scale","Radial scale",0,1.8);
  number(Kind::bulge_pinch,"radial.rotation","Radial rotation",-65,65,"°");
  number(Kind::bulge_pinch,"radial.radius","Influence radius",.6,2.6);
  number(Kind::bulge_pinch,"radial.center.x","Center X",.2,.8);
  number(Kind::bulge_pinch,"radial.center.y","Center Y",-.2,1.2);
  number(Kind::circle_inversion,"radial.inversion.strength","Inversion strength",0,1);
  number(Kind::circle_inversion,"radial.radius","Inversion radius",.55,1.4);
  number(Kind::circle_inversion,"radial.center.x","Inversion center X",.25,.75);
  number(Kind::circle_inversion,"radial.center.y","Inversion center Y",1.05,1.7);
  number(Kind::circle_inversion,"radial.inversion.center_limit","Center limit",.2,.85);

  for (const auto& [coefficient,base,span] : {std::tuple{"a",1.,.45},{"b",0.,.35},{"c",0.,.35},{"d",1.,.3}}) {
    number(Kind::mobius,std::string("deformer.mobius.")+coefficient+".real",std::string(coefficient)+" — real",base-span,base+span);
    number(Kind::mobius,std::string("deformer.mobius.")+coefficient+".imaginary",std::string(coefficient)+" — imaginary",-span,span);
  }
  number(Kind::mobius,"deformer.mobius.strength","Strength",0,1);
  auto& pole = number(Kind::mobius,"deformer.mobius.pole_limit","Pole limit",.18,.65);
  pole.settings = {{"deformer.mobius.c.real",1.4},{"deformer.mobius.c.imaginary",0.}};
  pole.note = "The denominator's pole is deliberately brought near the source so its limiting radius becomes visible.";
  number(Kind::julia,"deformer.julia.strength","Strength",0,.35);
  number(Kind::julia,"deformer.julia.c.real","c — real",-.95,-.5);
  number(Kind::julia,"deformer.julia.c.imaginary","c — imaginary",.05,.35);
  number(Kind::julia,"deformer.julia.scale","Field scale",.65,1.5);
  number(Kind::julia,"deformer.julia.falloff","Falloff",.2,1.2);
  number(Kind::julia,"deformer.julia.detail","Detail",1,4);

  number(Kind::spirograph,"deformer.spirograph.travel_length","Travel length",0,750," px");
  number(Kind::spirograph,"deformer.spirograph.cycle_length","Cycle length",25,100," px");
  number(Kind::spirograph,"deformer.spirograph.amplitude","Pen amplitude",0,16," px");
  number(Kind::spirograph,"deformer.spirograph.path_offset","Path offset",-10,10," px");
  toggle(Kind::spirograph,"deformer.spirograph.rotating_pen","Rotating pen");
  add(Kind::spirograph,"deformer.spirograph.alignment","Wheel alignment",{
      std::string("inside"),std::string("outside"),std::string("centered")},true);
  for (auto& r : result) if (r.kind == Kind::spirograph)
    r.note = "Each wordmark contour is a rolling track. Only the generated pen strokes are drawn, keeping loops and crossings legible.";
  number(Kind::stroke_width,"deformer.stroke_width.scale","Stroke width scale",.25,8);
  for (const auto& [field,label,low,high] : {
       std::tuple{"spacing_x","Horizontal spacing",4.,32.},{"spacing_y","Vertical spacing",4.,28.},
       {"offset_x","Horizontal offset",0.,20.},{"offset_y","Vertical offset",0.,20.}})
    number(Kind::grid_snap,std::string("deformer.grid_snap.")+field,label,low,high," px");
  toggle(Kind::grid_snap,"deformer.grid_snap.fuse","Fuse coincident points").settings = {
      {"deformer.grid_snap.spacing_x",28.},{"deformer.grid_snap.spacing_y",28.}};
  number(Kind::inflate,"deformer.inflate.amount","Inflation / deflation",-10,16," px");
  number(Kind::inflate,"deformer.inflate.strength","Strength",0,100,"%");
  number(Kind::inflate,"deformer.inflate.area","Target area",.5,1.6);
  number(Kind::inflate,"deformer.inflate.tension","Skin tension",.05,.9);
  number(Kind::angle_snap,"deformer.angle_snap.strength","Snap strength",0,100,"%");
  number(Kind::angle_snap,"deformer.angle_snap.step","Angle step",15,90,"°");
  number(Kind::slice_extend,"deformer.slice_extend.distance","Extension distance",-45,65," px");
  number(Kind::slice_extend,"deformer.slice_extend.blend_width","Blend width",0,80," px");
  toggle(Kind::slice_extend,"deformer.slice_extend.symmetric","Symmetry");
  toggle(Kind::slice_extend,"deformer.slice_extend.reverse","Flip side");
  toggle(Kind::slice_extend,"deformer.slice_extend.extend_ends","Extend cutter ends");
  toggle(Kind::slice_extend,"deformer.slice_extend.smooth","Smooth blend");
  auto& overlap = add(Kind::slice_extend,"deformer.slice_extend.overlap","Overlap response",{
      std::string("allow"),std::string("limit"),std::string("push")},true);
  overlap.settings = {{"deformer.slice_extend.distance",-65.}};
  for (const auto& [field,label,high] : {std::tuple{"minimum_gap","Minimum gap",14.},{"soft_limit","Soft limit",25.}}) {
    auto& r = number(Kind::slice_extend,std::string("deformer.slice_extend.")+field,label,0,high," px");
    r.settings = {{"deformer.slice_extend.distance",-65.},{"deformer.slice_extend.overlap",std::string("limit")}};
  }
  for (auto& r : result) if (r.kind == Kind::slice_extend)
    r.note = "The short teal cutter crosses C. Extend Ends continues its tangents; negative Distance tests contact with neighboring letters.";
}
} // namespace help_demo
