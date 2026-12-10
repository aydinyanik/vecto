// LOTTIE-007: practical appearance and image delivery. Existing source images
// become image assets; qualified variable-width strokes become filled outlines;
// one locally isolated static effect scope becomes a reusable image rendered by
// the production renderer at the selected output scale.
#include "lottie_reuse.hpp"
#include "svg_export_internal.hpp"
#include "vecto/geometry/brush.hpp"
#include "vecto/geometry/variable_width_stroke.hpp"
#include <chrono>
#include <cstdio>
#include <limits>
#include <stdexcept>

namespace vecto::application::lottie_detail {
namespace {
constexpr double soft_alpha_epsilon=.5/255;
// Translation-invariant effects whose result has no time, Field, mask or backdrop input.
bool static_effect(const EvaluatedEffect& effect) {
  if(!effect.enabled || effect.opacity<=0)return true;
  if(!effect.parameter_maps.empty() || effect.mask_source || effect.mask_scene)return false;
  switch(effect.type) {
    case EffectType::gaussian_blur: case EffectType::drop_shadow: case EffectType::inner_shadow:
    case EffectType::outer_glow: case EffectType::inner_glow: case EffectType::hue_saturation_luminance:
    case EffectType::brightness_contrast_gamma: case EffectType::levels: case EffectType::curves:
      return true;
    default:return false;
  }
}
bool has_effects(const std::vector<EvaluatedStyleProgram>& styles) {
  return std::ranges::any_of(styles,[](const auto& style){return !style.effects.empty();});
}
// Any authored change below `owner` would freeze inside a static raster.
std::string animated_inside(const Planner& plan,const DrawItem& item,const Uuid& owner) {
  if(item.filter_input || item.image_pending)return "a temporal filter input";
  if(plan.instance(item))return "sampled Cloner/Packing occurrences";
  if(item.path && (plan.animated_shapes.contains(item.path.get()) || plan.topology_spans.contains(item.path.get())))
    return "animated geometry";
  if(plan.trims.contains(item.owner.text()))return "an animated Trim";
  if(item.owner!=owner && plan.visibility_opacities.contains(item.owner.text()))return "animated visibility";
  for(const auto& entry:item.appearance_program) {
    const auto source=entry.tag?entry.definition:item.owner;
    if(std::ranges::any_of(plan.paint_tracks,[&](const auto* track){return track->owner==source;}))return "animated paint";
  }
  for(auto node=std::optional{item.owner};node && *node!=owner;node=plan.document.parent_of(*node)) {
    if(plan.motion.contains(node->text()))return "an animated transform";
    if(*node==plan.result.artboard)break;
  }
  return {};
}
// Rotation/scale would change a world-space effect result; translation does not.
bool translation_only(const Planner& plan,const Uuid& owner) {
  for(auto node=std::optional{owner};node && *node!=plan.result.artboard;node=plan.document.parent_of(*node)) {
    if(!plan.motion.contains(node->text()))continue;
    const auto found=plan.motion_bounds.find(node->text());
    if(found==plan.motion_bounds.end())return false;
    const auto& p=found->second;
    if(p[2].low!=0 || p[2].high!=0 || p[3].low!=1 || p[3].high!=1 || p[4].low!=1 || p[4].high!=1)return false;
  }
  return true;
}
Rect mapped_rect(const AffineTransform& m,Rect r) {
  double x0=std::numeric_limits<double>::infinity(),y0=x0,x1=-x0,y1=-x0;
  for(const auto p:{Point{r.x,r.y},Point{r.x+r.width,r.y},Point{r.x,r.y+r.height},Point{r.x+r.width,r.y+r.height}}) {
    const auto q=transform_point(m,p);x0=std::min(x0,q.x);y0=std::min(y0,q.y);x1=std::max(x1,q.x);y1=std::max(y1,q.y);
  }
  return {x0,y0,x1-x0,y1-y0};
}
AffineTransform item_matrix(const DrawItem& item) {
  return item.world_matrix==AffineTransform{}?compose(affine_from(item.artboard_transform),affine_from(item.transform)):item.world_matrix;
}
template<class Pixel,class Alpha> bool soft(std::span<const Pixel> pixels,Alpha alpha,std::stop_token stop) {
  for(std::size_t i=0;i<pixels.size();++i) {
    if(!(i&65535))check(stop);
    const double a=alpha(pixels[i]);if(a>soft_alpha_epsilon && a<1-soft_alpha_epsilon)return true;
  }
  return false;
}
bool soft(std::span<const std::array<float,4>> pixels,std::stop_token stop) {
  return soft(pixels,[](const auto& p) {return p[3];},stop);
}
bool soft(const ImagePixels& pixels,std::stop_token stop) {
  return soft(std::span<const HalfPixel>(pixels.half_rgba),[](const auto& p) {return half_to_float(p[3]);},stop);
}
bool animated_blur(const Planner& plan,const std::vector<EvaluatedStyleProgram>& styles) {
  return std::ranges::any_of(styles,[&](const auto& style) {
    return std::ranges::any_of(style.effects,[&](const auto& effect){return plan.blur_radii.contains(effect.effect.text());});
  });
}
std::string raster_problem(const Planner& plan,const EvaluatedScene& scene,const Uuid& owner,std::size_t begin,std::size_t end,
    const std::vector<EvaluatedStyleProgram>& filters) {
  const std::string prefix="Static effect raster: ";
  const std::string blur=prefix+"an animated blur radius needs the native Lottie Gaussian Blur mapping; a raster would freeze it.";
  if(animated_blur(plan,filters))return blur;
  for(auto i=begin;i<end;++i)if(animated_blur(plan,scene.items[i].style_program))return blur;
  if(!raster_effects(filters))
    return prefix+"only enabled Gaussian Blur, shadows, glows and color adjustments without Fields or masks are qualified; this effect has no tested Lottie mapping.";
  for(const auto& scope:scene.paint_scopes)if(scope.begin>=begin && scope.end<=end && !raster_effects(scope.filters))
    return prefix+"a nested effect has no tested Lottie mapping.";
  for(auto i=begin;i<end;++i) {
    check(plan.stop);const auto& item=scene.items[i];
    if(!raster_effects(item.style_program))return prefix+"a nested effect has no tested Lottie mapping.";
    if(const auto reason=animated_inside(plan,item,owner);!reason.empty())
      return prefix+"its content has "+reason+"; animated appearance needs a temporal representation and is never frozen or exported as a frame sequence.";
  }
  if(!plan.rasterizer)return prefix+"this analysis has no production renderer.";
  if(!translation_only(plan,owner))
    return prefix+"rotating or scaling enclosing motion would change the world-space effect result; only translation-only motion is qualified.";
  return {};
}
// Native Lottie Gaussian Blur (ty 29) of one static single-color vector item. Vecto blurs
// premultiplied paint in owner-local units; with one color the blur only spreads coverage,
// so linear-light and sRGB-encoded blurs agree and only the soft edges' compositing differs
// (measured by convert_opacity). Transforms may animate: both blur in layer space.
std::string native_blur_problem(Planner& plan,const DrawItem& item,NativeBlur& blur) {
  const std::string prefix="Native Gaussian Blur: ";
  const EvaluatedEffect* effect{};std::size_t count{};
  for(const auto& style:item.style_program)for(const auto& e:style.effects)if(e.enabled && e.opacity>0) {++count;effect=&e;}
  if(count!=1 || effect->type!=EffectType::gaussian_blur)return prefix+"only one enabled Gaussian Blur maps to the Lottie Gaussian Blur effect.";
  if(effect->opacity<1 || effect->blend_mode!=BlendMode::normal || effect->group || !effect->parameter_maps.empty() ||
      effect->mask_source || effect->mask_scene)
    return prefix+"effect opacity, blending, FX groups, Fields and masks have no Lottie Gaussian Blur equivalent.";
  if(!item.path || item.image_pixels || !item.appearance_resolved || item.filter_input ||
      (item.text_paint_plan && !item.text_paint_plan->batches.empty()))
    return prefix+"only non-Text vector paint is qualified.";
  std::optional<Color> color;double stroke{};
  for(const auto& entry:item.appearance_program) {
    if(!gradient_material(entry) && entry.opacity*entry.color.alpha<=0)continue;
    if(entry.material.type!=FillMaterialType::solid || entry.blend_paint || entry.blend_mode!=BlendMode::normal ||
        entry.brush_family!=BrushFamily::none || plan.paint_sources.contains(paint_key(item.owner,entry)))
      return prefix+"only static solid Normal paint is qualified.";
    if(entry.opacity*entry.color.alpha<1-soft_alpha_epsilon)return prefix+"translucent paint under a blur is not qualified.";
    auto c=color_in_space(entry.color,ColorSpace::srgb);c.alpha=1;
    if(color && std::max({std::abs(c.red-color->red),std::abs(c.green-color->green),std::abs(c.blue-color->blue)})>1e-6)
      return prefix+"the blurred content has several colors; players blur sRGB-encoded values and Vecto blurs in linear light, so only single-color content matches.";
    color=c;if(entry.kind==AppearanceEntryKind::stroke)stroke=std::max(stroke,entry.stroke_width);
  }
  if(!color)return prefix+"the item has no visible paint.";
  if(const auto reason=animated_inside(plan,item,item.owner);!reason.empty())return prefix+"its content has "+reason+".";
  const auto keyed=plan.blur_radii.find(effect->effect.text());
  const double radius=keyed!=plan.blur_radii.end()?keyed->second.range.high*lottie_blur_sigma:effect->blur_radius;
  const auto bounds=item.path->bounds;
  // lottie-web's SVG filter region extends one content size beyond the shape's bounding box.
  if(!(3*radius+stroke<=std::min(bounds.width,bounds.height)))
    return prefix+"lottie-web clips its SVG blur filter one content size around the shape; this blur radius exceeds it.";
  blur.color=*color;blur.animated=keyed!=plan.blur_radii.end();
  blur.blurriness=blur.animated?keyed->second:motion_property(plan,nullptr,effect->blur_radius,1/lottie_blur_sigma);
  return {};
}
std::string hex(std::uint64_t value) {
  char text[17];std::snprintf(text,sizeof(text),"%016llx",static_cast<unsigned long long>(value));return text;
}
} // namespace

bool raster_effects(const std::vector<EvaluatedStyleProgram>& styles) {
  return std::ranges::all_of(styles,[](const auto& style){return std::ranges::all_of(style.effects,static_effect);});
}
bool outlined_stroke(const EvaluatedAppearanceEntry& entry) {
  return entry.kind==AppearanceEntryKind::stroke && geometry::uses_variable_width_stroke(entry) &&
      entry.stroke_alignment==StrokeAlignment::center && entry.brush_family==BrushFamily::none &&
      !entry.brush_coverage && entry.brush_art.empty() && entry.material.type==FillMaterialType::solid &&
      entry.path_length_table && !entry.blend_paint && !entry.path_length_material && !entry.material_mesh &&
      entry.blend_mode==BlendMode::normal;
}
// The Final renderer draws each evaluated brush mark as one antialiased path with its
// own color. Opaque marks composite identically in players; translucent, textured or
// clipped marks would not (linear-light versus sRGB blending, source-path clips).
std::string brush_outline_problem(const EvaluatedAppearanceEntry& entry) {
  const std::string prefix="Brush outline: ";
  if(!entry.brush_coverage)return prefix+"the stroke has no evaluated brush coverage.";
  if(entry.brush_coverage->texture)
    return prefix+"brush texture masks are evaluated per pixel in Vecto; players cannot reproduce them from vector marks.";
  if(!entry.brush_coverage->tip_image.pixels.empty())
    return prefix+"image brush tips are bitmap stamps; players cannot reproduce them from vector marks.";
  if(entry.brush_coverage->approximate)
    return prefix+"the Final brush coverage reached its mark/vertex budget and is approximate; it is not exported as the brush result.";
  if(entry.stroke_alignment!=StrokeAlignment::center)return prefix+"Inside/Outside alignment clips the marks by the source path; not qualified.";
  if(entry.perspective_stroke)return prefix+"perspective brush strokes are not qualified.";
  if(entry.material.type!=FillMaterialType::solid || entry.path_length_material || entry.blend_paint || entry.material_mesh)
    return prefix+"only solid brush color is qualified; gradient or path-mapped brush paint needs per-mark color conversion.";
  if(entry.blend_mode!=BlendMode::normal)return prefix+"only Normal blending is qualified.";
  const auto& mapping=entry.brush_behavior.get().mappings[core::kBrushOpacityChannel];
  const double composite=!mapping.active()?entry.opacity:1;
  if(composite<1-soft_alpha_epsilon)return prefix+"stroke opacity isolates overlapping marks in Vecto; not qualified.";
  for(const auto& mark:entry.brush_coverage->marks) {
    const double alpha=(mark.color?mark.color->alpha:entry.color.alpha)*mark.opacity;
    if(alpha>soft_alpha_epsilon && alpha<1-soft_alpha_epsilon)
      return prefix+"translucent, textured or flow-varying marks composite in linear light in Vecto and in sRGB in players; only opaque marks are qualified.";
  }
  return {};
}
bool brush_outline(const EvaluatedAppearanceEntry& entry) {
  return entry.kind==AppearanceEntryKind::stroke && entry.brush_family!=BrushFamily::none && brush_outline_problem(entry).empty();
}
namespace {
// Closed polygons of evaluated coverage contours (degenerate ones are skipped).
CanonicalPath polygons(const std::vector<geometry::StrokeCoverageContour>& contours,FillRule rule,std::stop_token stop) {
  CanonicalPath path;path.fill_rule=rule;
  for(const auto& contour:contours) {
    check(stop);if(contour.size()<3)continue;
    const auto add=[&](PathVerb verb,Point p) {PathElement e;e.verb=verb;e.points[0]=p;path.elements.push_back(e);};
    add(PathVerb::move,contour.front());
    for(std::size_t i=1;i<contour.size();++i)add(PathVerb::line,contour[i]);
    add(PathVerb::close,{});
  }
  return path;
}
}
CanonicalPath stroke_outline(const EvaluatedAppearanceEntry& entry,double device_scale,std::stop_token stop) {
  return polygons(geometry::variable_width_stroke_coverage(entry,*entry.path_length_table,device_scale),FillRule::non_zero,stop);
}
CanonicalPath brush_mark_outline(const geometry::BrushMark& mark,std::stop_token stop) {
  return polygons(mark.contours,mark.even_odd?FillRule::even_odd:FillRule::non_zero,stop);
}
void qualify_appearance(Planner& plan,const EvaluatedScene& scene) {
  std::vector<bool> covered(scene.items.size());
  for(std::size_t s=0;s<scene.paint_scopes.size();++s) {
    check(plan.stop);const auto& scope=scene.paint_scopes[s];
    if(!scope.filter_layer && scope.filters.empty())continue;
    if(scope.begin<scope.end && covered[scope.begin])continue; // Inside an outer raster scope.
    if(const auto reason=raster_problem(plan,scene,scope.owner,scope.begin,scope.end,scope.filters);!reason.empty()) {
      plan.block(scope.owner,reason);continue;
    }
    AppearanceImage image;image.owner=scope.owner;image.begin=scope.begin;image.end=scope.end;image.scope=s;image.raster=true;
    const auto proxy=std::ranges::find(scene.manipulation_proxies,scope.owner,&ManipulationProxy::owner);
    if(proxy==scene.manipulation_proxies.end()) {plan.block(scope.owner,"Static effect raster: the scope has no evaluated transform frame.");continue;}
    image.bind=proxy->world_matrix;image.rect=scope.visual_bounds;
    for(auto i=scope.begin;i<scope.end;++i)image.rect=united(image.rect,scene.items[i].visual_bounds);
    for(auto i=scope.begin;i<scope.end;++i)covered[i]=true;
    plan.image_scopes[s]=plan.images.size();plan.images.push_back(std::move(image));
  }
  for(std::size_t i=0;i<scene.items.size();++i) {
    check(plan.stop);const auto& item=scene.items[i];
    if(covered[i] || !item.paint_visible)continue;
    for(const auto& entry:item.appearance_program)if(outlined_stroke(entry) || brush_outline(entry)) {
      const bool brush=entry.brush_family!=BrushFamily::none;
      const std::string prefix=brush?"Brush outline: ":"Variable-width outline: ";
      std::string reason;
      if(plan.paint_widths.contains(paint_key(item.owner,entry)))
        reason=prefix+"animated stroke width needs a temporal outline representation; it is never frozen.";
      else if(item.path && (plan.animated_shapes.contains(item.path.get()) || plan.topology_spans.contains(item.path.get())))
        reason=prefix+"animated geometry needs a temporal outline representation; it is never frozen."+(brush?
            " Brush mark count and placement follow the path length, so coherent path keys and topology events are not reusable.":"");
      else if(plan.trims.contains(item.owner.text()))
        reason=prefix+"an animated Trim needs a temporal outline representation; it is never frozen.";
      else if(plan.instance(item))
        reason=prefix+"sampled occurrences keep ordinary shared strokes only.";
      else if(brush && std::ranges::any_of(plan.paint_tracks,[&](const auto* track) {
          return track->owner==item.owner || (entry.tag && track->owner==entry.definition);
        }))
        reason=prefix+"animated brush paint changes mark colors over time; it is never frozen.";
      else if(brush && !entry.brush_scale_with_object && plan.moves(item.owner))
        reason=prefix+"a non-scaling brush is evaluated in world space; animated enclosing transforms would change its marks.";
      if(!reason.empty()) {plan.block(item.owner,reason);if(entry.tag)plan.block(*entry.tag,reason);}
    }
    if(has_effects(item.style_program)) {
      // Native blur where it matches (always for a keyed radius); else the static raster.
      NativeBlur blur;const auto native=native_blur_problem(plan,item,blur);
      if(native.empty() && (blur.animated || scene.artboard_color.alpha==0)) {
        auto& row=plan.result.rows[plan.row(item.owner)];
        if(row.status!=LottieStatus::blocked)row.status=LottieStatus::native;
        plan.native_blurs.emplace(i,std::move(blur));continue;
      }
      if(animated_blur(plan,item.style_program)) {plan.block(item.owner,native.empty()?
          "Native Gaussian Blur: an animated blur radius over an opaque backdrop needs the measured soft-edge conversion.":native);continue;}
      if(const auto reason=raster_problem(plan,scene,item.owner,i,i+1,item.style_program);!reason.empty()) {plan.block(item.owner,reason);continue;}
      AppearanceImage image;image.owner=item.owner;image.begin=i;image.end=i+1;image.raster=true;
      image.bind=item_matrix(item);image.rect=item.visual_bounds;
      plan.image_items[i]=plan.images.size();plan.images.push_back(std::move(image));continue;
    }
    if(!item.image_pixels && item.image_key.empty())continue;
    const auto* intent=plan.document.raster.find_image(item.owner);
    std::string reason;
    if(intent && intent->video)reason="Video or animated image content needs a supported temporal representation; it is not frozen or exported as a frame sequence.";
    else if(!item.image_pixels)reason="Missing image resource: the output capture has no pixels for this image. Relink or update the image, then analyze again.";
    else if(item.stale || item.image_pending)reason="The image is still loading; analyze again when it is resolved.";
    else if(item.perspective_source_item || !item.modifiers.empty() || !item.modifier_mappings.empty() || item.generated_instance || plan.instance(item))
      reason="Processed, perspective or generated images need a tested image mapping; export the source image directly.";
    else if(!(item.local_bounds.width>0) || !(item.local_bounds.height>0) || !std::isfinite(item.local_bounds.x+item.local_bounds.width+item.local_bounds.y+item.local_bounds.height))
      reason="The image has no finite, nonempty placement rectangle.";
    if(!reason.empty()) {plan.block(item.owner,reason);continue;}
    auto pixels=item.image_pixels;
    if(pixels->half_rgba.empty() && pixels->external)pixels=pixels->external->cpu_pixels();
    if(!pixels || !pixels->width || !pixels->height || pixels->half_rgba.size()!=std::size_t(pixels->width)*pixels->height) {
      plan.block(item.owner,"Missing image resource: the decoded pixels are unavailable. Relink or update the image, then analyze again.");continue;
    }
    AppearanceImage image;image.owner=item.owner;image.begin=i;image.end=i+1;image.key=item.image_key;
    image.source=std::move(pixels);image.rect=item.local_bounds;image.bind=item_matrix(item);image.range=lottie_range_bounds(plan,item);
    plan.image_items[i]=plan.images.size();plan.images.push_back(std::move(image));
  }
}
void convert_appearance(Planner& plan,const EvaluatedScene& scene) {
  auto& result=plan.result;
  for(auto& image:plan.images) {
    check(plan.stop);
    if(!image.raster) {image.soft_alpha=soft(*image.source,plan.stop);continue;}
    // Snap to the composition pixel grid with a two-pixel antialiasing guard; the
    // row's recipe density renders that region with more pixels per composition pixel.
    const double base=result.scale,pad=2;
    const auto chosen=plan.raster_density.find(image.owner.text());
    const int density=chosen==plan.raster_density.end()?1:chosen->second;
    const double scale=base*density;
    const auto requested=image.rect;const auto& r=image.rect;
    const double x=std::floor(r.x*base-pad)/base,y=std::floor(r.y*base-pad)/base;
    const double right=std::ceil((r.x+r.width)*base+pad)/base,bottom=std::ceil((r.y+r.height)*base+pad)/base;
    image.rect={x,y,right-x,bottom-y};
    const auto width=std::llround(image.rect.width*base)*density,height=std::llround(image.rect.height*base)*density;
    if(!std::isfinite(image.rect.width) || width<1 || height<1 || double(width)*double(height)>16.*1024*1024) {
      plan.block(image.owner,"Static effect raster exceeds the 16 Mi-pixel image budget at this output scale"+
          std::string(density>1?" and raster resolution. Choose a lower resolution.":"."));continue;
    }
    // Branch-scoped selective reconversion: an unchanged branch reuses its rendered pixels.
    auto& recorded=plan.record->rasters[image.owner.text()];
    std::shared_ptr<const LottieRaster> reused;
    if(const auto* hit=reusable_raster(plan,image,requested,density,recorded.size()))reused=hit->pixels;
    if(reused) {
      ++result.reused_results;result.rows[plan.row(image.owner)].reused=true;
      recorded.push_back({requested,density,image.end-image.begin,reused});
    }
    auto pixels=reused?*reused:[&] {
      auto isolated=scene;isolated.paint_identity=std::make_shared<const std::uint8_t>(std::uint8_t{0});
      isolated.items=std::vector<DrawItem>(scene.items.begin()+std::ptrdiff_t(image.begin),scene.items.begin()+std::ptrdiff_t(image.end));
      for(auto& item:isolated.items.edit())item.composite_scopes.clear();
      isolated.paint_scopes.clear();
      // A filter scope keeps itself and its nested scopes; an item-level effect is
      // drawn by the item's own style program and its enclosing scopes stay native.
      if(image.scope)for(std::size_t s=*image.scope;s<scene.paint_scopes.size();++s) {
        auto scope=scene.paint_scopes[s];
        if(scope.begin<image.begin || scope.end>image.end || (scope.begin==scope.end))continue;
        scope.begin-=image.begin;scope.end-=image.begin;isolated.paint_scopes.push_back(std::move(scope));
      }
      for(auto& board:isolated.artboards)board.color.alpha=0;
      isolated.artboard_color.alpha=0;isolated.full_redraw=true;
      return plan.rasterizer(isolated,image.rect,scale,plan.stop);
    }();
    check(plan.stop);
    if(!reused) {
      // Bounded: larger rasters render again rather than stay resident with the candidate.
      auto kept=pixels.rgba.size()<=kReusableRasterPixels?std::make_shared<const LottieRaster>(pixels):nullptr;
      recorded.push_back({requested,density,image.end-image.begin,std::move(kept)});
    }
    if(pixels.width!=std::uint32_t(width) || pixels.height!=std::uint32_t(height) || pixels.rgba.size()!=std::size_t(width)*std::size_t(height))
      throw std::runtime_error("The production renderer returned an unexpected effect raster size.");
    if(!reused) {result.raster_ms+=pixels.render_ms;result.readback_ms+=pixels.readback_ms;}
    result.raster_pixels+=pixels.rgba.size();result.raster_gpu_cache_bytes=std::max(result.raster_gpu_cache_bytes,pixels.gpu_cache_bytes);
    ++result.rasterized_scopes;
    image.soft_alpha=soft(pixels.rgba,plan.stop);image.pixels=std::move(pixels);
    image.range=plan.moves(image.owner)?[&] {
      const auto back=inverse(image.bind);
      if(!back)throw std::runtime_error("Static effect raster owner has a singular transform.");
      return lottie_range_rect(plan,image.owner,mapped_rect(*back,image.rect));
    }():image.rect;
    auto& row=result.rows[plan.row(image.owner)];
    if(row.status!=LottieStatus::blocked) {
      row.status=LottieStatus::raster_fallback;
      row.reason="Static effect scope rendered once by the production renderer at "+number(scale)+" px/unit ("+
          std::to_string(width)+" × "+std::to_string(height)+" px, "+(density>1?std::to_string(density)+"× raster resolution, ":std::string{})+
          "2 px padding) and reused as an image under its animated transforms.";
    }
  }
}
std::string image_asset(Planner& plan,AppearanceImage& image,Color background) {
  auto& result=plan.result;
  const auto index=std::size_t(&image-plan.images.data());
  const auto key=(image.raster?"raster:"+std::to_string(index):"image:"+image.key)+(image.flatten?"|flat":"");
  if(const auto found=plan.asset_lookup.find(key);found!=plan.asset_lookup.end()) {
    auto& asset=result.assets[found->second];++asset.references;return asset.id;
  }
  const auto started=std::chrono::steady_clock::now();
  const auto width=image.raster?image.pixels.width:image.source->width,height=image.raster?image.pixels.height:image.source->height;
  const auto decoded=image.raster?std::vector<std::array<float,4>>{}:core::float_pixels(*image.source);
  const auto& source=image.raster?image.pixels.rgba:decoded;
  std::vector<std::array<float,4>> flattened;
  if(image.flatten) {
    // Linear-light "over" onto the qualified opaque artboard: exactly what Vecto
    // composites, independent of the player's sRGB-encoded alpha blending.
    const auto b=color_in_space(background,ColorSpace::linear_srgb);flattened.resize(source.size());
    for(std::size_t i=0;i<source.size();++i) {
      if(!(i&65535))check(plan.stop);
      const auto& p=source[i];const float k=1-p[3];
      flattened[i]={p[0]+float(b.red)*k,p[1]+float(b.green)*k,p[2]+float(b.blue)*k,1.F};
    }
  }
  LottieAsset asset;asset.width=width;asset.height=height;asset.references=1;asset.rasterized=image.raster;asset.flattened=image.flatten;
  asset.png=image_io::encode_png(width,height,image.flatten?std::span<const std::array<float,4>>(flattened):std::span<const std::array<float,4>>(source),{},{},plan.stop);
  std::uint64_t hash=1469598103934665603ULL;for(const auto byte:asset.png)hash=(hash^byte)*1099511628211ULL;
  asset.id="image_"+std::to_string(result.assets.size());asset.path="images/"+hex(hash)+".png";
  result.encode_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
  plan.asset_lookup.emplace(key,result.assets.size());result.assets.push_back(std::move(asset));
  return result.assets.back().id;
}
std::string asset_json(const LottieAsset& asset,LottieAssetDelivery delivery) {
  const auto size=",\"w\":"+std::to_string(asset.width)+",\"h\":"+std::to_string(asset.height);
  if(delivery==LottieAssetDelivery::sidecar) {
    const auto slash=asset.path.rfind('/');
    return "{\"id\":"+quote(asset.id)+size+",\"u\":"+quote(asset.path.substr(0,slash+1))+",\"p\":"+quote(asset.path.substr(slash+1))+",\"e\":0}";
  }
  return "{\"id\":"+quote(asset.id)+size+",\"u\":\"\",\"p\":\"data:image/png;base64,"+svg_detail::base64(asset.png)+"\",\"e\":1}";
}
} // namespace vecto::application::lottie_detail

namespace vecto::application {
std::string_view lottie_asset_delivery_name(LottieAssetDelivery delivery) noexcept {
  return delivery==LottieAssetDelivery::sidecar?"Sidecar files":"Embedded";
}
std::size_t LottieCandidate::sidecar_bytes() const noexcept {
  if(delivery!=LottieAssetDelivery::sidecar)return 0;
  std::size_t total{};for(const auto& asset:assets)total+=asset.png.size();return total;
}
} // namespace vecto::application
