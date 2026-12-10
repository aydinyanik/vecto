#include "svg_export_internal.hpp"
#include "vecto/core/cmyk_conversion.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <optional>
#include <algorithm>

namespace vecto::application::svg_detail {
void expand_composite_scopes(EvaluatedScene& scene) {
  // Ordinary scenes carry the same laminar program as per-item scope stacks.
  // Match the renderer's common-prefix transitions before planning fallbacks.
  std::vector<ObjectCompositeScope> active;
  std::vector<std::size_t> indices;
  for (std::size_t i=0;i<=scene.items.size();++i) {
    const std::vector<ObjectCompositeScope> empty;
    const auto& next=i<scene.items.size()?scene.items[i].composite_scopes:empty;
    std::size_t common{};
    while(common<active.size() && common<next.size() && active[common]==next[common]) ++common;
    while(active.size()>common) {
      scene.paint_scopes[indices.back()].end=i;indices.pop_back();active.pop_back();
    }
    for(auto level=common;level<next.size();++level) {
      const auto& value=next[level]; EvaluatedPaintScope scope;
      scope.owner=value.object;scope.begin=i;scope.opacity=value.opacity;scope.blend_mode=value.blend_mode;
      scope.clip=value.clip;scope.clip_to_world=value.clip_to_world;
      scope.shape_clip=value.shape_clip;
      scope.input_bounds=scope.visual_bounds=scene.items[i].visual_bounds;
      indices.push_back(scene.paint_scopes.size());scene.paint_scopes.push_back(scope);active.push_back(value);
    }
    if(i<scene.items.size()) for(auto index:indices) {
      auto& a=scene.paint_scopes[index].visual_bounds;const auto b=scene.items[i].visual_bounds;
      const auto right=std::max(a.x+a.width,b.x+b.width),bottom=std::max(a.y+a.height,b.y+b.height);
      a.x=std::min(a.x,b.x);a.y=std::min(a.y,b.y);a.width=right-a.x;a.height=bottom-a.y;
      scene.paint_scopes[index].input_bounds=a;
    }
  }
}
Plan plan(const EvaluatedScene& scene,std::size_t begin,std::size_t end,std::size_t& cursor,
          std::optional<std::size_t> scope,bool root) {
  Plan p; p.begin=begin; p.end=end; p.scope=scope; p.scope_begin=cursor; p.root=root;
  for (auto index=begin;index<end;) {
    while (cursor<scene.paint_scopes.size() && scene.paint_scopes[cursor].begin<index) ++cursor;
    if (cursor<scene.paint_scopes.size() && scene.paint_scopes[cursor].begin==index && scene.paint_scopes[cursor].end<=end) {
      const auto current=cursor++; const auto& s=scene.paint_scopes[current];
      auto child=plan(scene,index,s.end,cursor,current);
      p.children.push_back(std::move(child)); index=s.end;
    } else {
      const auto& item=scene.items[index];
      Plan child; child.begin=index; child.end=index+1; child.scope_begin=child.scope_end=cursor;
      child.raster=!supported(item);
      child.backdrop=std::ranges::any_of(item.appearance_program,[](const auto& e){return blend(e.blend_mode).empty();});
      if (item.continuous_blend_owner) {
        while(child.end<end && scene.items[child.end].continuous_blend_owner==item.continuous_blend_owner) ++child.end;
        child.raster=true;
      }
      index=child.end; p.children.push_back(std::move(child));
    }
  }
  p.scope_end=cursor;
  const bool child_backdrop=std::ranges::any_of(p.children,[](const auto& child){return child.backdrop;});
  const auto* s=scope?&scene.paint_scopes[*scope]:nullptr;
  const bool isolated=root || (s && (s->filter_layer || s->opacity!=1 || s->blend_mode!=BlendMode::pass_through));
  // Filter layers and repeated Pattern output are embedded as rasters.
  p.raster=(s && (s->filter_layer || s->pattern)) || (child_backdrop && isolated);
  p.backdrop=(s && blend(s->blend_mode).empty()) || (child_backdrop && !isolated);
  return p;
}
void Writer::check() const {
  if (stop.stop_requested()) throw std::runtime_error("SVG export cancelled");
  if (xml.size()+defs.size()>256ULL*1024*1024) throw std::runtime_error("SVG exceeds the 256 MiB output budget");
}
std::string Writer::image(Rect r,std::span<const std::uint8_t> png) {
  ++result.embedded_images;
  return "<image x=\""+number(r.x)+"\" y=\""+number(r.y)+"\" width=\""+number(r.width)+
      "\" height=\""+number(r.height)+"\" preserveAspectRatio=\"none\" xlink:href=\"data:image/png;base64,"+base64(png)+"\"/>\n";
}
void Writer::raster(const Plan& p) {
  if (!rasterizer) throw std::runtime_error("This SVG requires the production raster renderer");
  const auto page=scene.artboard_bounds;
  Rect bounds=page;
  if (!p.root) {
    bounds=p.scope?scene.paint_scopes[*p.scope].visual_bounds:scene.items[p.begin].visual_bounds;
    for (auto i=p.begin;i<p.end;++i) {
      const auto b=scene.items[i].visual_bounds;
      const double right=std::max(bounds.x+bounds.width,b.x+b.width),bottom=std::max(bounds.y+bounds.height,b.y+b.height);
      bounds.x=std::min(bounds.x,b.x); bounds.y=std::min(bounds.y,b.y);
      bounds.width=right-bounds.x; bounds.height=bottom-bounds.y;
    }
  }
  const double x=std::max(page.x,std::floor(bounds.x*raster_scale-2)/raster_scale);
  const double y=std::max(page.y,std::floor(bounds.y*raster_scale-2)/raster_scale);
  const double right=std::min(page.x+page.width,std::ceil((bounds.x+bounds.width)*raster_scale+2)/raster_scale);
  const double bottom=std::min(page.y+page.height,std::ceil((bounds.y+bounds.height)*raster_scale+2)/raster_scale);
  bounds={x,y,right-x,bottom-y}; if (bounds.width<=0 || bounds.height<=0) return;
  auto isolated=scene; isolated.paint_identity=std::make_shared<const std::uint8_t>(0);
  isolated.items = std::vector<DrawItem>(scene.items.begin()+p.begin,scene.items.begin()+p.end);
  for (auto& item:isolated.items) item.composite_scopes.clear();
  isolated.paint_scopes.clear();
  const auto first=p.scope && (scene.paint_scopes[*p.scope].filter_layer || scene.paint_scopes[*p.scope].pattern)
      ? *p.scope : p.scope_begin;
  for (auto i=first;i<p.scope_end;++i) {
    auto scope=scene.paint_scopes[i];
    if (scope.begin<p.begin || scope.end>p.end) continue;
    scope.begin-=p.begin; scope.end-=p.begin; isolated.paint_scopes.push_back(std::move(scope));
  }
  if (!p.root) {isolated.artboards.front().color.alpha=0;isolated.artboard_color.alpha=0;}
  isolated.full_redraw=true;
  const auto png=rasterizer(isolated,bounds,raster_scale,stop); check(); xml+=image(bounds,png); check();
  ++result.rasterized_scopes;
}
void Writer::emit(const Plan& p) {
  check();
  const auto* scope=p.scope?&scene.paint_scopes[*p.scope]:nullptr;
  const bool wrapper=scope && !scope->filter_layer;
  if (wrapper) {
    xml+="<g opacity=\""+number(scope->opacity)+"\" style=\"mix-blend-mode:"+blend(scope->blend_mode);
    if (scope->blend_mode!=BlendMode::pass_through || scope->opacity!=1) xml+=";isolation:isolate";
    if (scope->shape_clip) {
      const auto id="shape-clip-"+std::to_string(*p.scope);
      xml+="\" clip-path=\"url(#"+id+")\">\n<defs><clipPath id=\""+id+"\" clipPathUnits=\"userSpaceOnUse\">";
      for (const auto& clip : scope->shape_clip->paths) if (clip.path)
        xml+="<path d=\""+path_data(*clip.path)+"\" transform=\""+matrix(compose(scope->clip_to_world,clip.to_clip))+
            "\" clip-rule=\""+(clip.path->fill_rule==FillRule::even_odd?"evenodd":"nonzero")+"\"/>";
      xml+="</clipPath></defs>\n";
    } else if (scope->clip) {
      const auto r=*scope->clip; std::string points;
      for (const auto p : {Point{r.x,r.y},Point{r.x+r.width,r.y},Point{r.x+r.width,r.y+r.height},Point{r.x,r.y+r.height}}) {
        const auto q=transform_point(scope->clip_to_world,p); points+=number(q.x)+","+number(q.y)+" ";
      }
      const auto id="layout-"+std::to_string(*p.scope);
      xml+="\" clip-path=\"url(#"+id+")\">\n<defs><clipPath id=\""+id+"\"><polygon points=\""+points+"\"/></clipPath></defs>\n";
    } else xml+="\">\n";
  }
  if (p.raster) raster(p);
  else if (p.scope || p.root) for (const auto& child:p.children) emit(child);
  else item(scene.items[p.begin]);
  if (wrapper) xml+="</g>\n";
}
SvgExportResult Writer::run() {
  std::size_t cursor{}; auto root=plan(scene,0,scene.items.size(),cursor,{},true);
  const auto& board=scene.artboards.front();
  const double width=settings.output_width ? settings.output_width*96.0/settings.resolution_ppi : board.width;
  const double height=settings.output_height ? settings.output_height*96.0/settings.resolution_ppi : board.height;
  xml="<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" width=\""+
      number(width)+"\" height=\""+number(height)+"\" viewBox=\""+number(scene.artboard_bounds.x)+" "+number(scene.artboard_bounds.y)+" "+number(board.width)+" "+number(board.height)+
      "\" overflow=\"hidden\" color-interpolation=\"linearRGB\""+swatch_root()+">\n";
  if (!root.raster && board.color.alpha>0)
    xml+="<rect x=\""+number(scene.artboard_bounds.x)+"\" y=\""+number(scene.artboard_bounds.y)+"\" width=\"100%\" height=\"100%\" fill=\""+rgb(board.color)+"\" fill-opacity=\""+number(board.color.alpha)+"\""+
        (wide_css(board.color).empty()?"":" style=\"fill:"+wide_css(board.color)+"\"")+"/>\n";
  emit(root); xml+="<defs>\n"+defs+"</defs>\n</svg>\n"; check();
  result.bytes.assign(xml.begin(),xml.end()); return std::move(result);
}
} // namespace vecto::application::svg_detail
namespace vecto::application {
SvgExportResult encode_svg(const core::EvaluatedScene& scene,SvgExportSettings settings,
                          const SvgRasterizer& rasterizer,const SvgFillRasterizer& fill_rasterizer,
                          std::stop_token stop) {
  const core::CmykConversionScope cmyk_scope(scene.cmyk_converter, scene.ink_table);  // ICC-008: worker thread.
  std::optional<core::BlendModeSpaceScope> blend_space_scope;
  if (scene.blend_mode_space) blend_space_scope.emplace(*scene.blend_mode_space);
  if (scene.artboards.size()!=1 || scene.quality!=core::EvaluationQuality::final ||
      !std::isfinite(settings.raster_scale) || settings.raster_scale<=0 ||
      !std::isfinite(settings.resolution_ppi) || settings.resolution_ppi<=0 ||
      (bool(settings.output_width)!=bool(settings.output_height)) || settings.png_compression<0 || settings.png_compression>9)
    throw std::runtime_error("SVG export requires one Final-quality artboard");
  if(scene.paint_scopes.empty()) {
    auto normalized=scene;svg_detail::expand_composite_scopes(normalized);
    return svg_detail::Writer(normalized,settings,rasterizer,fill_rasterizer,stop).run();
  }
  return svg_detail::Writer(scene,settings,rasterizer,fill_rasterizer,stop).run();
}
} // namespace vecto::application
