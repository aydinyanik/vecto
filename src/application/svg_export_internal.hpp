#pragma once
#include "vecto/application/svg_export.hpp"
#include "vecto/image_io/image_io.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <charconv>
#include <cmath>
#include <stdexcept>
#include <unordered_map>

namespace vecto::application::svg_detail {
using namespace core;
inline std::string number(double value) {
  if (!std::isfinite(value)) throw std::runtime_error("Nonfinite SVG export coordinate");
  char buffer[64]; auto result=std::to_chars(buffer,buffer+sizeof(buffer),value,std::chars_format::general,15);
  return {buffer,result.ptr};
}
inline std::string matrix(AffineTransform t) {
  return "matrix("+number(t.a)+" "+number(t.b)+" "+number(t.c)+" "+number(t.d)+" "+number(t.tx)+" "+number(t.ty)+")";
}
inline std::string rgb(Color color) {
  const auto c=color_in_space(color,ColorSpace::srgb);
  return "rgb("+number(sdr_byte(c.red))+","+number(sdr_byte(c.green))+","+number(sdr_byte(c.blue))+")";
}
// CSS Color 4 value for a color tagged in a wide-gamut profile, empty for sRGB.
// It goes in a style declaration so readers without color() keep the clipped
// rgb() presentation attribute as their fallback.
inline std::string wide_css(Color color) {
  const auto profile=color_space_profile(color.space);
  if (profile==ColorProfile::srgb) return {};
  const auto c=color_in_space(color,profile_color_space(profile,false));
  const auto value=[](double v){return number(std::round(v*1e6)/1e6);};
  return std::string(profile==ColorProfile::adobe_rgb?"color(a98-rgb ":"color(display-p3 ")+
      value(c.red)+" "+value(c.green)+" "+value(c.blue)+")";
}
inline std::string blend(BlendMode value) {
  switch (value) {
    case BlendMode::normal: case BlendMode::pass_through: return "normal";
    case BlendMode::multiply:return "multiply"; case BlendMode::screen:return "screen";
    case BlendMode::overlay:return "overlay"; case BlendMode::darken:return "darken";
    case BlendMode::lighten:return "lighten"; case BlendMode::color_dodge:return "color-dodge";
    case BlendMode::color_burn:return "color-burn"; case BlendMode::hard_light:return "hard-light";
    case BlendMode::soft_light:return "soft-light"; case BlendMode::difference:return "difference";
    case BlendMode::exclusion:return "exclusion"; case BlendMode::hue:return "hue";
    case BlendMode::saturation:return "saturation"; case BlendMode::color:return "color";
    case BlendMode::luminosity:return "luminosity"; default:return {};
  }
}
inline std::string base64(std::span<const std::uint8_t> bytes) {
  constexpr char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string result; result.reserve((bytes.size()+2)/3*4);
  for (std::size_t i=0;i<bytes.size();i+=3) {
    const unsigned a=bytes[i],b=i+1<bytes.size()?bytes[i+1]:0,c=i+2<bytes.size()?bytes[i+2]:0;
    result+=alphabet[a>>2]; result+=alphabet[((a&3)<<4)|(b>>4)];
    result+=i+1<bytes.size()?alphabet[((b&15)<<2)|(c>>6)]:'=';
    result+=i+2<bytes.size()?alphabet[c&63]:'=';
  }
  return result;
}
inline std::string path_data(const CanonicalPath& path) {
  std::string d;
  for (const auto& e:path.elements) {
    const auto p=[&](unsigned i){return number(e.points[i].x)+" "+number(e.points[i].y)+" ";};
    switch(e.verb) {
      case PathVerb::move:d+="M"+p(0);break; case PathVerb::line:d+="L"+p(0);break;
      case PathVerb::quadratic:d+="Q"+p(0)+p(1);break;
      case PathVerb::cubic:d+="C"+p(0)+p(1)+p(2);break; case PathVerb::close:d+="Z ";break;
    }
  }
  return d;
}
inline bool indexed(const EvaluatedAppearanceEntry& entry) {
  if (entry.kind==AppearanceEntryKind::fill) return entry.material.type==FillMaterialType::index_gradient;
  return entry.path_length_material && entry.path_length_material->kind==PathLengthMaterialKind::path_length &&
      entry.path_length_material->mode==PathGradientMode::index;
}
inline bool supported(const EvaluatedAppearanceEntry& entry) {
  const auto type=entry.material.type;
  const bool index=indexed(entry);
  return !entry.blend_paint && (!entry.path_length_material || (entry.kind==AppearanceEntryKind::stroke && index)) &&
      !entry.material_mesh &&
      (index || type==FillMaterialType::solid || ((type==FillMaterialType::linear_gradient ||
          type==FillMaterialType::radial_gradient) && gradient_ramp_window(entry.material).identity())) &&
      (entry.kind==AppearanceEntryKind::fill ||
       (entry.stroke_alignment==StrokeAlignment::center && entry.stroke_width_profile.empty() &&
        !entry.brush_coverage && entry.brush_art.empty() && entry.source_pressure_profile.empty()));
}
inline bool supported(const DrawItem& item) {
  return item.appearance_layers.empty() && !item.filter_input &&
      std::ranges::all_of(item.style_program,[](const auto& p){return p.effects.empty();}) &&
      std::ranges::all_of(item.appearance_program,[&](const auto& e){
        return supported(e) || (item.path && !item.image_pixels && e.kind==AppearanceEntryKind::fill &&
            !e.path_length_material && e.material.type!=FillMaterialType::unknown);
      }) &&
      (!item.image_pixels || item.modifier_mappings.empty());
}
inline AffineTransform item_transform(const DrawItem& item) {
  return item.world_matrix==AffineTransform{}
      ? compose(affine_from(item.artboard_transform),affine_from(item.transform)) : item.world_matrix;
}
struct Plan {
  std::size_t begin{},end{},scope_begin{},scope_end{};
  std::optional<std::size_t> scope;
  bool raster{},backdrop{},root{};
  std::vector<Plan> children;
};
// Expands per-item composite scope stacks into paint scopes (shared with PDF export).
void expand_composite_scopes(EvaluatedScene&);
Plan plan(const EvaluatedScene&,std::size_t,std::size_t,std::size_t&,
          std::optional<std::size_t> scope={},bool root=false);
class Writer {
 public:
  Writer(const EvaluatedScene& s,SvgExportSettings options,const SvgRasterizer& r,
         const SvgFillRasterizer& f,std::stop_token token)
      :scene(s),settings(options),raster_scale(options.raster_scale),rasterizer(r),fill_rasterizer(f),stop(token){
    for (std::size_t i=0;i<settings.swatch_variables.size();++i)
      for (const auto& entry:settings.swatch_variables[i].entries) swatch_entries.emplace(entry.text(),i);
  }
  SvgExportResult run();
 private:
  const EvaluatedScene& scene;
  SvgExportSettings settings;
  double raster_scale;
  const SvgRasterizer& rasterizer;
  const SvgFillRasterizer& fill_rasterizer;
  std::stop_token stop;
  SvgExportResult result;
  std::string xml,defs;
  unsigned next_id{};
  std::unordered_map<std::string,std::size_t> swatch_entries; // SWATCH-003 entry id -> variable.
  std::string swatch_root() const;
  std::string swatch_reference(const EvaluatedAppearanceEntry&,Color) const;
  void check() const;
  void emit(const Plan&);
  void raster(const Plan&);
  void item(const DrawItem&);
  void painted_path(const DrawItem&,const CanonicalPath&,const EvaluatedAppearanceEntry&);
  std::string paint(const EvaluatedAppearanceEntry&);
  std::string raster_fill(const DrawItem&,const CanonicalPath&,const EvaluatedAppearanceEntry&);
  std::string image(Rect,std::span<const std::uint8_t>);
};
} // namespace vecto::application::svg_detail
