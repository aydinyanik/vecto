#include "svg_export_internal.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "vecto/core/particle_output.hpp"
#include <algorithm>

namespace vecto::application::svg_detail {
std::string Writer::paint(const EvaluatedAppearanceEntry& entry) {
  const auto& material=entry.material;
  if (material.type==FillMaterialType::solid) return rgb(entry.color);
  AffineTransform local_to_mapping;
  const auto b=entry.mapping_bounds;
  if (material.mapping_space==MappingSpace::object_bounds) {
    const auto w=std::max(b.width,1e-9),h=std::max(b.height,1e-9);
    local_to_mapping={1/w,0,0,-1/h,-b.x/w,(b.y+b.height)/h};
  } else local_to_mapping=compose({1,0,0,-1,0,0},entry.mapping_world);
  const auto mapping=inverse(compose(material.mapping_transform,local_to_mapping));
  if (!mapping) throw std::runtime_error("Singular SVG gradient mapping");
  const bool linear=material.type==FillMaterialType::linear_gradient;
  const auto id="gradient"+std::to_string(++next_id);
  const std::string tag=linear?"linearGradient":"radialGradient";
  defs+="<"+tag+" id=\""+id+"\" gradientUnits=\"userSpaceOnUse\" "+
      (linear?"x1=\"0\" y1=\"0\" x2=\"1\" y2=\"0\" ":"cx=\"0\" cy=\"0\" r=\"1\" ")+"gradientTransform=\""+
      matrix(*mapping)+"\" spreadMethod=\""+(material.extend==GradientExtendMode::repeat?"repeat":material.extend==GradientExtendMode::reflect?"reflect":"pad")+
      "\" color-interpolation=\"sRGB\">\n";
  const auto emit_stop=[&](double offset,Color color) {
    const auto css=wide_css(color);
    defs+="<stop offset=\""+number(offset)+"\" stop-color=\""+rgb(color)+"\" stop-opacity=\""+number(color.alpha)+"\""+
        (css.empty()?"":" style=\"stop-color:"+css+"\"")+"/>\n";
  };
  // Sample the native linear-premultiplied ramp into portable encoded stops.
  // Several common SVG readers ignore color-interpolation="linearRGB". Linear
  // interpolation is colorimetric, so sampling in a wide stop's own linear
  // space keeps its gamut without changing the ramp.
  auto sample_space=ColorSpace::linear_srgb;
  for (const auto& s:material.stops) if (color_space_profile(s.color.space)!=ColorProfile::srgb) {
    sample_space=profile_color_space(color_space_profile(s.color.space),true); break;
  }
  const auto steps=std::clamp<std::size_t>(255/(material.stops.size()>1?material.stops.size()-1:1),1,16);
  for(std::size_t i=1;i<material.stops.size();++i) {
    const auto& a=material.stops[i-1];const auto& b=material.stops[i];
    const auto ca=color_in_space(a.color,sample_space),cb=color_in_space(b.color,sample_space);
    for(std::size_t j=0;j<steps;++j) {
      // Positions stay evenly spaced; the stop's interpolation and midpoint shape the colors.
      const double at=double(j)/steps,t=gradient_stop_blend(b,at),alpha=std::lerp(ca.alpha,cb.alpha,t);
      const auto component=[&](double x,double y){return alpha>0?std::lerp(x*ca.alpha,y*cb.alpha,t)/alpha:0.;};
      emit_stop(std::lerp(a.offset,b.offset,at),{component(ca.red,cb.red),component(ca.green,cb.green),
          component(ca.blue,cb.blue),alpha,sample_space});
    }
  }
  if(!material.stops.empty()) {
    const auto last=material.stops.back().color;
    emit_stop(material.stops.back().offset,sample_space==ColorSpace::linear_srgb?last:color_in_space(last,sample_space));
  }
  defs+="</"+tag+">\n";
  return "url(#"+id+")";
}
std::string Writer::raster_fill(const DrawItem& item,const CanonicalPath& path,const EvaluatedAppearanceEntry& entry) {
  if (!fill_rasterizer) throw std::runtime_error("This SVG fill requires the production paint renderer");
  if (path.bounds.empty()) return "none";
  // Sample in object-local space; the largest singular value keeps the requested
  // world-space pixel density under rotation, nonuniform scale and shear.
  const auto t=item_transform(item);
  const double x=t.a*t.a+t.b*t.b,y=t.c*t.c+t.d*t.d,z=t.a*t.c+t.b*t.d;
  const double scale=raster_scale*std::sqrt((x+y+std::hypot(x-y,2*z))*.5);
  if (!std::isfinite(scale) || scale<=0) throw std::runtime_error("Invalid SVG fill raster scale");
  const auto b=path.bounds;
  const double left=std::floor(b.x*scale)-2,top=std::floor(b.y*scale)-2;
  const double width=std::ceil((b.x+b.width)*scale)+2-left;
  const double height=std::ceil((b.y+b.height)*scale)+2-top;
  if (!std::isfinite(width*height) || width<1 || height<1 || width*height>16.*1024*1024)
    throw std::runtime_error("SVG fill exceeds the 16 Mi-pixel limit; reduce Raster scale");
  const Rect region{left/scale,top/scale,width/scale,height/scale};
  const auto png=fill_rasterizer(item,entry,region,scale,stop); check();
  const auto id="fill-image"+std::to_string(++next_id);
  defs+="<pattern id=\""+id+"\" patternUnits=\"userSpaceOnUse\" patternContentUnits=\"userSpaceOnUse\" x=\""+
      number(region.x)+"\" y=\""+number(region.y)+"\" width=\""+number(region.width)+"\" height=\""+number(region.height)+
      "\" viewBox=\""+number(region.x)+" "+number(region.y)+" "+number(region.width)+" "+number(region.height)+"\">\n"+
      image(region,png)+"</pattern>\n";
  ++result.rasterized_fills; check();
  return "url(#"+id+")";
}
void Writer::painted_path(const DrawItem& item,const CanonicalPath& path,const EvaluatedAppearanceEntry& entry) {
  const bool stroke=entry.kind==AppearanceEntryKind::stroke;
  const bool bitmap=!supported(entry);
  const bool index=indexed(entry);
  auto color=entry.color;
  if (index) {
    // Index gradients are one solid color per evaluated member, regardless of
    // which object produced its geometry. Use the renderer's shared sampler.
    if (stroke) {
      const auto& m=*entry.path_length_material;
      color=geometry::to_document_color(sample_index_gradient(m.stops,item.member_index,item.member_count,
          gradient_ramp_window(m),m.index_spacing,m.reverse,m.extend,m.interpolation));
    } else {
      const auto& m=entry.material;
      color=geometry::to_document_color(sample_index_gradient(m.stops,item.member_index,item.member_count,
          gradient_ramp_window(m),m.index_spacing,m.index_reverse,m.extend,m.interpolation));
    }
  }
  color=particle_paint_color(item,color);
  const auto value=bitmap?raster_fill(item,path,entry):index || item.particle_paint?rgb(color):paint(entry);
  xml+="<path d=\""+path_data(path)+"\" fill-rule=\""+(path.fill_rule==FillRule::even_odd?"evenodd":"nonzero")+"\" ";
  const double opacity=entry.opacity*particle_paint_opacity(item)*(!bitmap && (index || entry.material.type==FillMaterialType::solid)?color.alpha:1.0);
  if (!stroke) xml+="fill=\""+value+"\" fill-opacity=\""+number(opacity)+"\"";
  else {
    xml+="fill=\"none\" stroke=\""+value+"\" stroke-opacity=\""+number(opacity)+"\" stroke-width=\""+number(entry.stroke_width)+
        "\" stroke-linecap=\""+(entry.stroke_cap==StrokeCap::butt?"butt":entry.stroke_cap==StrokeCap::square?"square":"round")+
        "\" stroke-linejoin=\""+(entry.stroke_join==StrokeJoin::round?"round":entry.stroke_join==StrokeJoin::bevel?"bevel":"miter")+
        "\" stroke-miterlimit=\""+number(entry.miter_limit)+"\"";
    if (!entry.dash_pattern.empty()) {
      xml+=" stroke-dasharray=\""; for (auto length:entry.dash_pattern) xml+=number(length)+" ";
      xml+="\" stroke-dashoffset=\""+number(entry.dash_offset)+"\"";
    }
  }
  // SWATCH-003: a linked solid paint references its swatch's CSS custom property.
  const auto linked=!bitmap && !index && !item.particle_paint && entry.material.type==FillMaterialType::solid ? swatch_reference(entry,color) : std::string{};
  const auto css=!linked.empty() ? linked : !bitmap && (index || entry.material.type==FillMaterialType::solid) ? wide_css(color) : std::string{};
  xml+=" style=\"mix-blend-mode:"+blend(entry.blend_mode)+(css.empty()?"":std::string(stroke?";stroke:":";fill:")+css)+"\"/>\n"; ++result.vector_paths; check();
}
void Writer::item(const DrawItem& item) {
  if (!item.paint_visible) return;
  const auto transform=item_transform(item);
  xml+="<g transform=\""+matrix(transform)+"\">\n";
  const bool clip=item.local_clip || item.local_clip_path;
  if (clip) {
    const auto id="clip"+std::to_string(++next_id);
    defs+="<clipPath id=\""+id+"\" clipPathUnits=\"userSpaceOnUse\">";
    if (item.local_clip_path) defs+="<path d=\""+path_data(*item.local_clip_path)+"\" clip-rule=\""+
        (item.local_clip_path->fill_rule==FillRule::even_odd?"evenodd":"nonzero")+"\"/>";
    else {
      const auto r=*item.local_clip;
      defs+="<rect x=\""+number(r.x)+"\" y=\""+number(r.y)+"\" width=\""+number(r.width)+"\" height=\""+number(r.height)+"\"/>";
    }
    defs+="</clipPath>\n"; xml+="<g clip-path=\"url(#"+id+")\">\n";
  }
  if (item.image_pixels) {
    const auto& pixels=*item.image_pixels;
    const auto png=image_io::encode_png(pixels.width,pixels.height,core::float_pixels(pixels),{settings.png_compression}, {},stop);
    xml+=image(item.local_bounds,png); check();
  } else if (item.path) {
    if (item.appearance_resolved) {
      for (const auto& entry:item.appearance_program) {
        if (entry.kind==AppearanceEntryKind::fill && !entry.tag && entry.material.type==FillMaterialType::solid &&
            item.text_paint_plan && !item.text_paint_plan->batches.empty()) {
          for (const auto& batch:item.text_paint_plan->batches) if (batch.path) {
            auto colored=entry; colored.color=batch.color; painted_path(item,*batch.path,colored);
          }
        } else painted_path(item,*item.path,entry);
      }
    } else {
      EvaluatedAppearanceEntry entry; entry.color=item.color;
      if (item.role==DrawRole::stroke && item.stroke) {
        entry.kind=AppearanceEntryKind::stroke; entry.stroke_width=item.stroke->width; entry.stroke_cap=item.stroke->cap;
      }
      painted_path(item,*item.path,entry);
    }
  }
  if (clip) xml+="</g>\n";
  xml+="</g>\n";
}
} // namespace vecto::application::svg_detail
