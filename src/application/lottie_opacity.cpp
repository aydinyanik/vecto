#include "lottie_internal.hpp"
#include <stdexcept>

namespace vecto::application::lottie_detail {
void expand_scopes(EvaluatedScene& scene,std::stop_token stop) {
  if(!scene.paint_scopes.empty())return;
  std::vector<ObjectCompositeScope> active;
  std::vector<std::size_t> stack;
  const std::vector<ObjectCompositeScope> empty;
  for(std::size_t i=0;i<=scene.items.size();++i) {
    check(stop);
    const auto& next=i<scene.items.size()?scene.items[i].composite_scopes:empty;
    std::size_t common{};
    while(common<active.size() && common<next.size() && active[common]==next[common])++common;
    while(active.size()>common) {
      scene.paint_scopes[stack.back()].end=i;stack.pop_back();active.pop_back();
    }
    for(auto level=common;level<next.size();++level) {
      const auto& value=next[level];EvaluatedPaintScope scope;
      scope.owner=value.object;scope.begin=i;scope.opacity=value.opacity;scope.blend_mode=value.blend_mode;
      stack.push_back(scene.paint_scopes.size());scene.paint_scopes.push_back(scope);active.push_back(value);
    }
  }
}
namespace {
bool text_fill(const DrawItem& item,const EvaluatedAppearanceEntry& entry) {
  return entry.kind==AppearanceEntryKind::fill && !entry.tag && item.text_paint_plan &&
      !item.text_paint_plan->batches.empty();
}
struct Paints { std::size_t visible{};bool translucent{}; };
Paints paints(const DrawItem& item,std::stop_token stop) {
  Paints result;
  if(!item.paint_visible || !item.path || item.path->elements.empty())return result;
  const auto add=[&](Color color,double opacity) {
    check(stop);const double alpha=color.alpha*opacity;
    if(alpha>0) { ++result.visible;result.translucent|=alpha<1; }
  };
  if(item.appearance_resolved)for(const auto& entry:item.appearance_program) {
    if(text_fill(item,entry)) {
      for(const auto& batch:item.text_paint_plan->batches)if(batch.path)add(batch.color,entry.opacity);
    } else if(gradient_material(entry)) {
      bool visible{},translucent{};
      for(const auto& ramp_stop:entry.material.stops) {
        check(stop);
        visible|=ramp_stop.color.alpha*entry.opacity>0;translucent|=ramp_stop.color.alpha*entry.opacity<1;
      }
      if(visible) {++result.visible;result.translucent|=translucent;}
    } else add(entry.color,entry.opacity);
  } else add(item.role==DrawRole::stroke && item.stroke?item.stroke->color:item.color,1);
  return result;
}
bool finite_bounds(Rect bounds) {
  return !bounds.empty() && std::isfinite(bounds.x) && std::isfinite(bounds.y) &&
      std::isfinite(bounds.width) && std::isfinite(bounds.height) &&
      std::isfinite(bounds.x+bounds.width) && std::isfinite(bounds.y+bounds.height);
}
// sRGB colors and composite alpha of the visible paints (gradients report their stops).
struct Paint { Color color; double alpha{}; bool gradient{}; };
std::vector<Paint> paint_list(const DrawItem& item,double opacity,std::stop_token stop) {
  std::vector<Paint> result;
  if(!item.paint_visible || !item.path || item.path->elements.empty())return result;
  const auto add=[&](Color color,double alpha,bool gradient) {
    check(stop);if(alpha>0)result.push_back({color_in_space(color,ColorSpace::srgb),alpha*opacity,gradient});
  };
  if(item.appearance_resolved)for(const auto& entry:item.appearance_program) {
    if(text_fill(item,entry)) {
      for(const auto& batch:item.text_paint_plan->batches)if(batch.path)add(batch.color,batch.color.alpha*entry.opacity,false);
    } else if(gradient_material(entry)) {
      for(const auto& ramp_stop:entry.material.stops)add(ramp_stop.color,ramp_stop.color.alpha*entry.opacity,true);
    } else add(entry.color,entry.color.alpha*entry.opacity,false);
  } else {
    const auto color=item.role==DrawRole::stroke && item.stroke?item.stroke->color:item.color;add(color,color.alpha,false);
  }
  return result;
}
// Earlier paint: whole-range bounds plus its sRGB colors when it is static opaque solid paint.
struct Backdrop { Rect bounds; std::vector<Color> colors{}; bool known{}; };
enum class Mode { blocked, precompose, alpha };
struct Converter {
  Planner& plan;
  EvaluatedScene& scene;
  Color background;
  // Final evaluation supplies artboard-local visual bounds, including strokes.
  // Moving earlier paint contributes conservative whole-range bounds instead.
  // Earlier paint is kept even if subsequently occluded: false positives block
  // conservatively instead of guessing the color behind a translucent vector.
  std::vector<Backdrop> previous{};
  std::size_t cursor{}, overlap_checks{};
  // Deformed paint has no whole-range bounds here. Artwork painted before any
  // deformed paint keeps a qualified backdrop; later or deformed artwork does not.
  bool deformed_before{}, bent{};
  std::unordered_set<std::string> keyed{}; // Animated object opacities given a precomposition.
  double measured{}; // Worst sRGB/linear difference of the last measured backdrop.
  double tolerance() const {return plan.tolerances.temporal_color_channel;}
  bool transparent() const {return scene.artboard_color.alpha==0;}
  std::string units(double error) const {return number(std::round(error*255*100)/100)+"/255";}
  bool deformed(const DrawItem& item) const {
    return std::ranges::any_of(item.modifiers,[&](const Uuid& id){return plan.deformations.contains(id.text());});
  }
  std::vector<const Backdrop*> below(Rect bounds,const std::vector<Backdrop>& earlier) {
    std::vector<const Backdrop*> result;const double padding=2/plan.result.scale; // Two output pixels guard AA coverage.
    for(const auto& prior:earlier) {
      check(plan.stop);
      if(++overlap_checks>1000000)throw std::runtime_error("Lottie opacity exceeds the 1,000,000 overlap-check budget");
      const auto& p=prior.bounds;
      if(!finite_bounds(p) || !(bounds.x+bounds.width+padding<p.x || p.x+p.width+padding<bounds.x ||
          bounds.y+bounds.height+padding<p.y || p.y+p.height+padding<bounds.y))result.push_back(&prior);
    }
    return result;
  }
  // Opaque static solid colors of an item, or nothing when its paint is unknown to later backdrops.
  std::optional<std::vector<Color>> opaque_colors(const DrawItem& item) const {
    if(item.image_pixels || plan.instance(item) || std::ranges::any_of(item.style_program,[](const auto& s){return !s.effects.empty();}))
      return std::nullopt;
    for(const auto& entry:item.appearance_program)
      if(entry.brush_family!=BrushFamily::none || plan.paint_sources.contains(paint_key(item.owner,entry)))return std::nullopt;
    std::vector<Color> colors;
    for(const auto& paint:paint_list(item,1,plan.stop)) {
      if(paint.gradient || paint.alpha<1-1e-9)return std::nullopt;
      colors.push_back(paint.color);
    }
    return colors;
  }
  void remember(Rect bounds,const DrawItem* item=nullptr) {
    if(previous.size()>=10000)throw std::runtime_error("Lottie exceeds the 10,000 layer candidate budget");
    Backdrop value{bounds};
    if(item)if(auto colors=opaque_colors(*item)) {value.colors=std::move(*colors);value.known=true;}
    previous.push_back(std::move(value));
  }
  void describe(const Uuid& owner,const std::string& reason) {
    auto& row=plan.result.rows[plan.row(owner)];if(row.status==LottieStatus::blocked)return;
    plan.native_scopes.insert(owner.text());
    if(row.reason.find(reason)==std::string::npos) {
      if(!row.reason.empty())row.reason+=' ';row.reason+=reason;
    }
  }
  // Unobstructed: precompose over the opaque artboard. Otherwise emit true Lottie alpha where
  // the players' sRGB-encoded blend matches Vecto's linear light within the color tolerance:
  // exactly over a transparent artboard, or measured against known opaque earlier colors.
  // `soft` measures every alpha (animated opacity, blurred edges); `precomposable` is false
  // when a single precomposed color cannot represent the paint (soft blur edges).
  Mode backdrop(const Uuid& owner,Rect bounds,const std::vector<Paint>& paints,bool soft,bool precomposable=true) {
    std::string reason;measured=0;
    if(deformed_before || bent)reason="requires whole-range backdrop qualification when artwork is deformed.";
    else if(!finite_bounds(bounds))reason="requires finite, nonempty visual bounds.";
    if(!reason.empty()) {plan.block(owner,"Vecto's linear-color opacity conversion "+reason);return Mode::blocked;}
    const auto under=below(bounds,previous);
    if(under.empty() && transparent())return Mode::alpha;
    if(under.empty() && precomposable)return Mode::precompose;
    std::vector<Color> colors;if(!transparent())colors.push_back(color_in_space(scene.artboard_color,ColorSpace::srgb));
    for(const auto* prior:under) {
      if(!prior->known) {
        plan.block(owner,"Vecto's linear-color opacity conversion cannot resolve earlier overlapping artwork; the backdrop must be unobstructed or opaque solid paint.");
        return Mode::blocked;
      }
      colors.insert(colors.end(),prior->colors.begin(),prior->colors.end());
    }
    for(const auto& paint:paints)for(const auto& color:colors) {
      check(plan.stop);
      measured=std::max(measured,soft?soft_alpha_error(paint.color,color):alpha_blend_error(paint.color,paint.alpha,color));
    }
    if(measured<=tolerance()+1e-12)return Mode::alpha;
    plan.block(owner,"Players blend alpha in sRGB-encoded values and Vecto in linear light; over this backdrop the measured difference is "+
        units(measured)+", above the "+units(tolerance())+" color tolerance."+
        (precomposable?" The precomposed conversion requires a backdrop without earlier overlapping artwork.":""));
    return Mode::blocked;
  }
  std::string alpha_reason() const {
    return transparent() && measured==0?"True Lottie alpha over the transparent artboard; no earlier artwork lies below its whole-range bounds.":
        "True Lottie alpha: the sRGB-encoded player blend differs from Vecto's linear light by at most "+units(measured)+" over the measured backdrop.";
  }
  // Sampled occurrences keep the existing opaque-artboard precomposition (LOTTIE-005).
  bool unobstructed(const Uuid& owner,Rect bounds,const std::vector<Backdrop>& earlier) {
    std::string reason;
    if(plan.moves(owner))reason="requires a static position; moving translucent artwork needs whole-range backdrop qualification.";
    else if(deformed_before || bent)reason="requires whole-range backdrop qualification when artwork is deformed.";
    else if(scene.artboard_color.alpha!=1)reason="requires an opaque artboard background.";
    else if(!finite_bounds(bounds))reason="requires finite, nonempty visual bounds.";
    else if(!below(bounds,earlier).empty())reason="cannot resolve earlier overlapping artwork; the backdrop must be unobstructed.";
    if(reason.empty())return true;
    plan.block(owner,"Vecto's linear-color opacity conversion "+reason);return false;
  }
  // LOTTIE-007: an image layer covers its whole-range rectangle. Fractional alpha is
  // flattened over an opaque artboard, or kept over a transparent one, where nothing
  // earlier lies below.
  void image(AppearanceImage& value) {
    if(value.soft_alpha) {
      std::string reason;
      if(deformed_before)reason="requires whole-range backdrop qualification when artwork is deformed.";
      else if(!finite_bounds(value.range))reason="requires finite, nonempty whole-range bounds.";
      else if(!below(value.range,previous).empty())reason="cannot resolve earlier overlapping artwork below its whole-range rectangle.";
      if(!reason.empty())plan.block(value.owner,"Fractional image alpha blends in sRGB in players; Vecto's linear-light result "+reason);
      else if(transparent())describe(value.owner,"Fractional image alpha kept as true Lottie alpha over the transparent artboard.");
      else value.flatten=true;
    }
    remember(value.range);
  }
  bool contains_images(std::size_t begin,std::size_t end,std::size_t scopes_begin,std::size_t scopes_end) const {
    for(auto i=begin;i<end;++i)if(plan.image_items.contains(i))return true;
    for(auto s=scopes_begin;s<scopes_end;++s)if(plan.image_scopes.contains(s))return true;
    return false;
  }
  void converted(const Uuid& owner) {
    auto& row=plan.result.rows[plan.row(owner)];if(row.status==LottieStatus::blocked)return;
    row.status=LottieStatus::vector_conversion;
    const std::string reason="Solid colors precomposed in linear sRGB over the opaque artboard background; vector geometry and source intent retained.";
    if(row.reason.find(reason)==std::string::npos) {
      if(!row.reason.empty())row.reason+=' ';row.reason+=reason;
    }
  }
  Color composite(Color value,double opacity) const {
    const double alpha=value.alpha*opacity;
    if(alpha==0)return value;
    value=color_in_space(value,ColorSpace::linear_srgb);
    return {value.red*alpha+background.red*(1-alpha),value.green*alpha+background.green*(1-alpha),
        value.blue*alpha+background.blue*(1-alpha),1.,ColorSpace::linear_srgb};
  }
  void recolor(DrawItem& item,double opacity) {
    check(plan.stop);bool text_converted{};
    if(item.appearance_resolved)for(auto& entry:item.appearance_program) {
      if(entry.opacity==0)continue;
      // Retain the qualified backdrop recipe, not just its bind-pose color.
      // Animated paint reuses this same linear compositing operation over time.
      if(plan.paint_sources.contains(paint_key(item.owner,entry)))
        plan.paint_backdrops[paint_key(item.owner,entry)]=opacity;
      if(gradient_material(entry)) {
        plan.paint_backdrops[paint_key(item.owner,entry)]=
            (plan.paint_sources.contains(paint_key(item.owner,entry))?1:entry.opacity)*opacity;
        entry.opacity=1;
      } else if(text_fill(item,entry)) {
        // A paint plan is shared immutable evaluator output. Clone only its color
        // recipe; never mutate shared glyph paths or the captured document.
        if(!text_converted) {
          auto text=std::make_shared<TextPaintPlan>(*item.text_paint_plan);
          for(auto& batch:text->batches) { check(plan.stop);batch.color=composite(batch.color,entry.opacity*opacity); }
          item.text_paint_plan=std::move(text);text_converted=true;
        }
        entry.opacity=1;
      } else if(entry.color.alpha>0) {
        entry.color=composite(entry.color,entry.opacity*opacity);entry.opacity=1;
      }
      if(entry.tag)converted(*entry.tag);
    } else if(item.role==DrawRole::stroke && item.stroke)item.stroke->color=composite(item.stroke->color,opacity);
    else item.color=composite(item.color,opacity);
    converted(item.owner);
  }
  // True alpha keeps the evaluated paint; animated paint opacity becomes a keyed `o`.
  bool keep_alpha(const DrawItem& item,const std::string& reason) {
    for(const auto& entry:item.appearance_program) {
      if(gradient_material(entry) && (plan.paint_sources.contains(paint_key(item.owner,entry)) ||
          std::ranges::any_of(entry.material.stops,[&](const auto& s){return s.color.alpha*entry.opacity<1;}))) {
        plan.block(item.owner,"Vecto's linear-color gradient opacity conversion requires an opaque artboard background; true Lottie alpha for translucent gradients is not qualified.");
        return false;
      }
      if(plan.paint_sources.contains(paint_key(item.owner,entry)))plan.alpha_paints.insert(paint_key(item.owner,entry));
      if(entry.tag)describe(*entry.tag,reason);
    }
    describe(item.owner,reason);return true;
  }
  void group(EvaluatedPaintScope& scope,std::size_t nested_end) {
    const bool animated=plan.node_opacities.contains(scope.owner.text());
    if(animated)keyed.insert(scope.owner.text());
    if(contains_images(scope.begin,scope.end,cursor,nested_end)) {
      plan.block(scope.owner,"Vecto's linear-color group opacity over image or effect-raster content is not qualified; set the group opacity to 100%.");return;
    }
    for(auto n=cursor;n<nested_end;++n) {
      check(plan.stop);const auto& nested=scene.paint_scopes[n];
      if(nested.opacity!=1 || plan.node_opacities.contains(nested.owner.text()) ||
          (nested.blend_mode!=BlendMode::normal && nested.blend_mode!=BlendMode::pass_through)) {
        plan.block(scope.owner,"Vecto's linear-color group opacity conversion requires fully opaque nested scopes without blend modes.");return;
      }
    }
    std::optional<Rect> bounds;std::vector<Rect> inside;std::vector<Paint> colors;
    bent=false;for(auto i=scope.begin;i<scope.end;++i)bent|=deformed(scene.items[i]);
    const struct After {bool& before;bool& bent;~After(){before|=bent;bent=false;}} after{deformed_before,bent};
    for(auto i=scope.begin;i<scope.end;++i) {
      check(plan.stop);const auto& item=scene.items[i];const auto paint=paints(item,plan.stop);
      if(!paint.visible)continue;
      const auto b=lottie_range_bounds(plan,item);
      if(!finite_bounds(b)) {(void)backdrop(scope.owner,b,{},false);return;}
      if(paint.translucent) {
        if(paint.visible!=1) {
          plan.block(scope.owner,"Vecto's linear-color group opacity conversion requires opaque child paint or one translucent paint per child.");return;
        }
        for(const auto& r:inside)if(!below(b,{Backdrop{r}}).empty()) {
          plan.block(scope.owner,"Vecto's linear-color group opacity conversion requires opaque child paint where children overlap; translucent paint over earlier children composites in linear light.");return;
        }
      }
      inside.push_back(b);
      if(!bounds)bounds=b;
      else {
        const double x=std::min(bounds->x,b.x),y=std::min(bounds->y,b.y);
        *bounds={x,y,std::max(bounds->x+bounds->width,b.x+b.width)-x,std::max(bounds->y+bounds->height,b.y+b.height)-y};
      }
      for(const auto& p:paint_list(item,scope.opacity,plan.stop))colors.push_back(p);
    }
    if(!bounds)return;
    const auto mode=backdrop(scope.owner,*bounds,colors,animated);
    if(mode==Mode::blocked)return;
    if(mode==Mode::precompose) {
      if(animated) {
        double worst{};const auto board=color_in_space(scene.artboard_color,ColorSpace::srgb);
        for(const auto& p:colors)worst=std::max(worst,soft_alpha_error(p.color,board));
        plan.block(scope.owner,"Animated object opacity over an opaque backdrop: players blend in sRGB-encoded values and Vecto in linear light (up to "+
            units(worst)+" here, above "+units(tolerance())+"); keyed precomposition colors for every child paint are not qualified.");
        return;
      }
      for(auto i=scope.begin;i<scope.end;++i)if(paints(scene.items[i],plan.stop).visible)recolor(scene.items[i],scope.opacity);
      scope.opacity=1;converted(scope.owner);
    } else {
      const auto reason=alpha_reason();
      for(auto i=scope.begin;i<scope.end;++i)if(paints(scene.items[i],plan.stop).visible && !keep_alpha(scene.items[i],reason))return;
      describe(scope.owner,std::string("Isolated opacity exported as a Lottie precomposition with ")+(animated?"keyed ":"")+"layer opacity. "+reason);
    }
    remember(*bounds);
  }
  // A qualified scope blend mode becomes the precomposition layer's `bm`.
  void blend(std::size_t index,std::size_t nested_end,bool isolated) {
    auto& scope=scene.paint_scopes[index];
    const auto code=lottie_blend_code(scope.blend_mode);
    std::string reason;
    if(!code)reason="this blend mode has no Lottie equivalent.";
    else if(isolated)reason="it lies inside an isolated group; players blend precomposition content against the whole composition, Vecto only against the group.";
    else if(scope.opacity!=1 || plan.node_opacities.contains(scope.owner.text()))reason="a blended scope with opacity is not qualified; set its opacity to 100%.";
    else if(contains_images(scope.begin,scope.end,cursor,nested_end))reason="blended image or effect-raster content is not qualified.";
    else if(deformed_before)reason="requires whole-range backdrop qualification when artwork is deformed.";
    for(auto n=cursor;reason.empty() && n<nested_end;++n) {
      const auto& nested=scene.paint_scopes[n];
      if(nested.opacity!=1 || plan.node_opacities.contains(nested.owner.text()) || nested.filter_layer || !nested.filters.empty() ||
          (nested.blend_mode!=BlendMode::normal && nested.blend_mode!=BlendMode::pass_through))
        reason="nested opacity, blending or filters inside a blended scope are not qualified.";
    }
    std::vector<Color> sources;std::optional<Rect> bounds;
    for(auto i=scope.begin;reason.empty() && i<scope.end;++i) {
      check(plan.stop);const auto& item=scene.items[i];
      if(!paints(item,plan.stop).visible)continue;
      const auto colors=opaque_colors(item);
      if(deformed(item))reason="requires whole-range backdrop qualification when artwork is deformed.";
      else if(!colors)reason="only opaque static solid paint is blended natively; gradients, translucency, brushes, effects and animated paint are not qualified.";
      else if(const auto b=lottie_range_bounds(plan,item);!finite_bounds(b))reason="requires finite, nonempty visual bounds.";
      else {
        bounds=bounds?united(*bounds,b):b;sources.insert(sources.end(),colors->begin(),colors->end());
      }
    }
    double error{};
    if(reason.empty() && bounds) {
      std::vector<Color> backdrops;if(!transparent())backdrops.push_back(color_in_space(scene.artboard_color,ColorSpace::srgb));
      for(const auto* prior:below(*bounds,previous)) {
        if(!prior->known) {reason="cannot resolve earlier overlapping artwork below the blended content; only opaque solid backdrops are measured.";break;}
        backdrops.insert(backdrops.end(),prior->colors.begin(),prior->colors.end());
      }
      for(const auto& s:sources)for(const auto& b:backdrops)error=std::max(error,blend_mode_error(scope.blend_mode,s,b));
      if(reason.empty() && error>tolerance()+1e-12)
        reason="players blend in sRGB-encoded values and Vecto in linear light; for these colors the measured difference is "+
            units(error)+", above the "+units(tolerance())+" color tolerance.";
    }
    const auto name=std::string(blend_mode_display_name(scope.blend_mode));
    if(!reason.empty()) {plan.block(scope.owner,"Native Lottie blend mode "+name+": "+reason);return;}
    plan.scope_blends[index]=*code;
    describe(scope.owner,"Native Lottie blend mode "+name+" (bm "+std::to_string(*code)+"): the sRGB-encoded player blend matches Vecto's linear light within "+
        units(error)+" over the measured backdrop colors.");
    if(bounds)remember(*bounds);
  }
  void blur(const DrawItem& item,const NativeBlur& value) {
    const auto bounds=lottie_range_bounds(plan,item);
    if(backdrop(item.owner,bounds,{{color_in_space(value.color,ColorSpace::srgb),1}},true,false)==Mode::blocked)return;
    describe(item.owner,"Native Lottie Gaussian Blur (ef 29, Blurriness = radius / "+number(lottie_blur_sigma)+" in layer units"+
        (value.animated?", keyed":"")+"). Soft edges: "+alpha_reason());
    remember(bounds);
  }
  void range(std::size_t begin,std::size_t end,std::size_t depth=0,bool isolated=false) {
    if(depth>128)throw std::runtime_error("Lottie exceeds the 128-level scope budget");
    for(auto i=begin;i<end;) {
      check(plan.stop);
      if(cursor<scene.paint_scopes.size() && scene.paint_scopes[cursor].begin==i) {
        const auto scope_index=cursor;
        auto& scope=scene.paint_scopes[cursor++];
        if(scope.end<=i || scope.end>end)throw std::runtime_error("Non-laminar Lottie paint scope");
        if(const auto raster=plan.image_scopes.find(scope_index);raster!=plan.image_scopes.end()) {
          while(cursor<scene.paint_scopes.size() && scene.paint_scopes[cursor].begin<scope.end)++cursor;
          image(plan.images[raster->second]);i=scope.end;continue;
        }
        auto nested_end=cursor;
        while(nested_end<scene.paint_scopes.size() && scene.paint_scopes[nested_end].begin<scope.end) {
          check(plan.stop);++nested_end;
        }
        if(scope.blend_mode!=BlendMode::normal && scope.blend_mode!=BlendMode::pass_through) {
          blend(scope_index,nested_end,isolated);cursor=nested_end;
        } else if(scope.opacity==1)range(i,scope.end,depth+1,isolated || scope.blend_mode!=BlendMode::pass_through || scope.filter_layer);
        else {
          if(scope.opacity>0)group(scope,nested_end);
          else for(auto n=i;n<scope.end;++n) {deformed_before|=deformed(scene.items[n]);remember(lottie_range_bounds(plan,scene.items[n]));}
          cursor=nested_end;
        }
        i=scope.end;
      } else {
        if(cursor<scene.paint_scopes.size() && scene.paint_scopes[cursor].begin<i)
          throw std::runtime_error("Unordered Lottie paint scopes");
        auto& item=scene.items[i++];bent=deformed(item);
        const struct After {bool& before;bool& bent;~After(){before|=bent;bent=false;}} after{deformed_before,bent};
        if(const auto found=plan.image_items.find(i-1);found!=plan.image_items.end()) {image(plan.images[found->second]);continue;}
        if(const auto found=plan.native_blurs.find(i-1);found!=plan.native_blurs.end()) {blur(item,found->second);continue;}
        if(const auto* emitted=plan.instance_layers(item)) {
          // Sampled occurrence opacity becomes an opaque-equivalent color over the
          // artboard; its whole-range bounds must keep that backdrop unobstructed.
          if(emitted->size()==1) {
            const auto& instance=plan.instances[emitted->front()];
            if(!instance.color.empty() && unobstructed(item.owner,instance.bounds,previous))converted(item.owner);
            remember(instance.bounds);continue;
          }
          // Lives of one host are obstructions only where their windows overlap.
          const auto before=previous.size();
          for(std::size_t k=0;k<emitted->size();++k) {
            const auto& instance=plan.instances[(*emitted)[k]];
            if(instance.color.empty())continue;
            const auto window=[&](const InstanceTrack& t) {
              return t.life.value_or(std::pair{double(plan.result.source_start),double(plan.result.source_end)+1});
            };
            const auto [window_begin,window_end]=window(instance);
            auto earlier=std::vector<Backdrop>(previous.begin(),previous.begin()+std::ptrdiff_t(before));
            for(std::size_t e=0;e<k;++e) {
              const auto& other=plan.instances[(*emitted)[e]];const auto [b,x]=window(other);
              if(b<window_end && window_begin<x)earlier.push_back({other.bounds});
            }
            if(unobstructed(item.owner,instance.bounds,earlier))converted(item.owner);
          }
          for(const auto t:*emitted)remember(plan.instances[t].bounds);
          continue;
        }
        const auto paint=paints(item,plan.stop);
        if(!paint.visible)continue;
        const auto bounds=lottie_range_bounds(plan,item);
        if(paint.translucent) {
          if(paint.visible!=1)plan.block(item.owner,"Vecto's linear-color opacity conversion requires a single paint; overlapping appearance layers need separate qualification.");
          else {
            const bool animated=std::ranges::any_of(item.appearance_program,[&](const auto& entry) {
              return plan.paint_sources.contains(paint_key(item.owner,entry));
            });
            const auto mode=backdrop(item.owner,bounds,paint_list(item,1,plan.stop),animated);
            if(mode==Mode::precompose)recolor(item,1);
            else if(mode==Mode::alpha)(void)keep_alpha(item,alpha_reason());
          }
        }
        remember(bounds,&item);
      }
    }
  }
};
}
void convert_opacity(Planner& plan,EvaluatedScene& scene) {
  Converter converter{plan,scene,color_in_space(scene.artboard_color,ColorSpace::linear_srgb)};
  converter.range(0,scene.items.size());
  // Keyed object opacity needs its own precomposition; anything else (inside an effect
  // raster, a blend scope or a sampled host) would freeze or lose it.
  for(const auto& scope:scene.paint_scopes)
    if(plan.node_opacities.contains(scope.owner.text()) && !converter.keyed.contains(scope.owner.text()))
      plan.block(scope.owner,"Animated object opacity needs an isolated Lottie precomposition with keyed layer opacity; this scope cannot provide one.");
}
} // namespace vecto::application::lottie_detail
