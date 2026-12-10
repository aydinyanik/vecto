#include "skia_layer_3d_draw.hpp"
#include "include/core/SkTileMode.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/core/SkSamplingOptions.h"
#include "include/effects/SkRuntimeEffect.h"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/effect_backdrop.hpp"
#include "vecto/core/rect_geometry.hpp"
#include <algorithm>
#include <bit>
#include <unordered_map>

namespace vecto::renderer {
namespace {
thread_local const SceneDrawOverrides* active_layers;
struct PresentationKeyHash {
  std::size_t operator()(const solid::LayerRenderKey& key) const noexcept {
    return core::Layer3DKeyHash{}(key.layer)^(std::size_t(key.session)*1099511628211ULL);
  }
};
bool overlaps(core::Rect a,core::Rect b) {
  return a.x<b.x+b.width && b.x<a.x+a.width && a.y<b.y+b.height && b.y<a.y+a.height;
}
template<class Styles> core::Rect sampling_bounds(const Styles& styles,core::Rect input,core::Rect visual,
                                                 core::AffineTransform placement={}) {
  auto bounds=visual;
  for (const auto& style:styles) for (const auto& effect:style.effects)
    if (core::effect_reads_backdrop(effect))
      bounds=core::united(bounds,core::transformed_bounds(core::effect_backdrop_sampling_bounds(effect,input),placement));
  return bounds;
}
}
Layer3DDrawScope::Layer3DDrawScope(const SceneDrawOverrides* overrides) : previous_(active_layers) {
  if (overrides) effective_=*overrides;
  if (previous_) {
    if (!effective_.layers_3d) effective_.layers_3d=previous_->layers_3d;
    if (!effective_.source_raster_layer) effective_.source_raster_layer=previous_->source_raster_layer;
  }
  active_layers=&effective_;
}
Layer3DDrawScope::~Layer3DDrawScope() {active_layers=previous_;}
std::uint64_t layer_3d_presentation_identity(const Layer3DDrawProvider* provider) noexcept {
  if (!provider) return 0;
  auto result=provider->presentation_revision;
  const auto add=[&](std::uint64_t value) {result=(result^value)*1099511628211ULL;};
  for (const auto& body:provider->bodies) {
    add(body.presentation_revision);add(body.generation);add(body.retirement);add(static_cast<unsigned>(body.state));
    add(body.session);add(body.film_epoch);add(body.dependencies.program);add(body.dependencies.artwork);
    add(body.dependencies.prefix);
    for (const auto& child:body.dependencies.children) {
      add(core::Layer3DKeyHash{}(child.scene.layer.layer));add(child.scene.layer.session);
      add(child.scene.generation);add(child.scene.retirement);add(child.film_epoch);
      add(child.composition);add(child.presentation);
    }
    for (const auto value:{body.mapping.xx,body.mapping.xy,body.mapping.x0,body.mapping.yx,body.mapping.yy,body.mapping.y0})
      add(std::bit_cast<std::uint64_t>(value));
    add(core::Layer3DKeyHash{}(body.key));
    for (const auto value:{body.world.x,body.world.y,body.world.width,body.world.height}) add(std::bit_cast<std::uint64_t>(value));
  }
  return result;
}
std::vector<Layer3DPresentationStamp> layer_3d_presentation_stamps(
    const core::EvaluatedScene& scene,const Layer3DDrawProvider* layers) {
  std::vector<Layer3DPresentationStamp> result;
  if (!layers) return result;
  std::unordered_map<core::Layer3DKey,const core::Layer3DScope*,core::Layer3DKeyHash> scopes;
  if (scene.layers_3d) for (const auto& layer:scene.layers_3d->layers) scopes.emplace(layer.key,&layer);
  for (const auto& body:layers->bodies) {
    auto bounds=body.world;
    if (const auto found=scopes.find(body.key);found!=scopes.end()) {
      const auto& layer=*found->second;
      if (layer.projected_output_bounds) bounds=*layer.projected_output_bounds;
      if (layer.boundary_scope<scene.paint_scopes.size()) {
        const auto visual=scene.paint_scopes[layer.boundary_scope].visual_bounds;
        if (!visual.empty()) bounds=core::united(bounds,visual);
      }
    }
    const Layer3DDrawProvider one{std::span<const PreparedLayer3DBody>(&body,1),0};
    result.push_back({{body.session,body.key},layer_3d_presentation_identity(&one),bounds});
  }
  return result;
}
std::optional<core::Rect> layer_3d_presentation_damage(const core::EvaluatedScene& scene,
    std::span<const Layer3DPresentationStamp> before,std::span<const Layer3DPresentationStamp> after) {
  std::unordered_map<solid::LayerRenderKey,const Layer3DPresentationStamp*,PresentationKeyHash> old;
  for (const auto& value:before) old.emplace(value.key,&value);
  std::optional<core::Rect> dirty;
  const auto add=[&](core::Rect bounds) {if (!bounds.empty()) dirty=dirty ? core::united(*dirty,bounds) : bounds;};
  for (const auto& value:after) {
    const auto found=old.find(value.key);
    if (found==old.end()) add(value.bounds);
    else {
      if (value.identity!=found->second->identity || value.bounds!=found->second->bounds) {
        add(value.bounds);add(found->second->bounds);
      }
      old.erase(found);
    }
  }
  for (const auto& [key,value]:old) {(void)key;add(value->bounds);}
  if (!dirty) return {};
  bool expanded;
  do {
    expanded=false;
    const auto include=[&](const auto& styles,core::Rect visual,core::Rect input,core::AffineTransform placement) {
      if (!core::reads_effect_backdrop(styles) || !overlaps(*dirty,sampling_bounds(styles,input,visual,placement))) return;
      const auto next=core::united(*dirty,visual);expanded|=next!=*dirty;dirty=next;
    };
    for (const auto& item:scene.items) include(item.style_program,item.visual_bounds,item.local_bounds,item.world_matrix);
    for (const auto& scope:scene.paint_scopes) include(scope.filters,scope.visual_bounds,scope.input_bounds,{});
  } while (expanded);
  return dirty;
}
std::vector<std::uint64_t> layer_3d_scope_identities(const core::EvaluatedScene& scene,const Layer3DDrawProvider* layers) {
  std::vector<std::uint64_t> identities(scene.paint_scopes.size());
  if (!scene.layers_3d || !layers) return identities;
  std::vector<std::size_t> ancestry;
  std::vector<Layer3DPresentationStamp> backdrop;
  const auto stamps=layer_3d_presentation_stamps(scene,layers);
  const auto receive=[&](const auto& styles,core::Rect visual,core::Rect input,core::AffineTransform placement) {
    if (!core::reads_effect_backdrop(styles)) return;
    const auto sampled=sampling_bounds(styles,input,visual,placement);
    for (auto& prior:backdrop) if (overlaps(sampled,prior.bounds)) {
      for (const auto scope:ancestry) identities.at(scope)=(identities[scope]^prior.identity)*1099511628211ULL;
      prior.bounds=core::united(prior.bounds,visual);
    }
  };
  using Op=core::Layer3DPaintOperation;
  const auto visit=[&](auto&& self,const auto& program)->void {
    for (const auto& command:program) {
      if (command.operation==Op::enter_scope) {
        ancestry.push_back(command.index);
        const auto& scope=scene.paint_scopes.at(command.index);
        receive(scope.filters,scope.visual_bounds,scope.input_bounds,{});
      }
      else if (command.operation==Op::leave_scope) ancestry.pop_back();
      else if (command.operation==Op::draw_item) {
        const auto& item=scene.items[command.index];
        receive(item.style_program,item.visual_bounds,item.local_bounds,item.world_matrix);
      }
      else if (command.operation==Op::draw_layer) {
        const auto& layer=scene.layers_3d->layers.at(command.index);
        if (const auto* body=layers->find(layer.key)) {
          const Layer3DDrawProvider one{std::span<const PreparedLayer3DBody>(body,1),0};
          const auto identity=layer_3d_presentation_identity(&one);
          for (const auto scope:ancestry) identities.at(scope)=(identities[scope]^identity)*1099511628211ULL;
          const auto stamp=std::ranges::find_if(stamps,[&](const auto& value) {return value.key.layer==layer.key;});
          if (stamp!=stamps.end()) backdrop.push_back(*stamp);
        }
        self(self,layer.body_program);
      }
    }
  };
  visit(visit,scene.layers_3d->outer_program);
  return identities;
}
const PreparedLayer3DBody* Layer3DDrawProvider::find(const core::Layer3DKey& key) const noexcept {
  const auto found=std::ranges::find(bodies,key,&PreparedLayer3DBody::key);
  return found==bodies.end() ? nullptr : &*found;
}
const PreparedLayer3DBody* Layer3DDrawProvider::find(const solid::LayerRenderKey& key) const noexcept {
  const auto found=std::ranges::find_if(bodies,[&](const auto& body) {return body.key==key.layer && body.session==key.session;});
  return found==bodies.end() ? nullptr : &*found;
}
void draw_layer_3d_catcher_shadow(SkCanvas& canvas, const Layer3DCatcherShadow& shadow, bool darken_only) {
  if (!shadow.image) return;
  SkPaint paint;
  paint.setShader(shadow.image->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear)));
  if (darken_only) {
    // dst.rgb * (1 - s), dst.a unchanged: only what is already there darkens.
    static const auto effect=SkRuntimeEffect::MakeForBlender(SkString(
        "half4 main(half4 src, half4 dst) { return half4(dst.rgb * (1 - src.a), dst.a); }")).effect;
    if (!effect) return;
    paint.setBlender(effect->makeBlender(nullptr));
  }
  SkAutoCanvasRestore restore(&canvas,true);
  canvas.concat(shadow.world_from_image);
  canvas.drawRect(SkRect::MakeIWH(shadow.image->width(),shadow.image->height()),paint);
}
void draw_layer_3d_body(SkCanvas& canvas, const PreparedLayer3DBody& body) {
  if (body.state!=Layer3DBodyState::ready || !body.image || body.world.empty()) return;
  if (!body.catcher_shadows.empty()) {
    SkAutoCanvasRestore clip(&canvas,true);
    canvas.clipRect(SkRect::MakeXYWH(float(body.world.x),float(body.world.y),float(body.world.width),float(body.world.height)));
    for (const auto& shadow:body.catcher_shadows) draw_layer_3d_catcher_shadow(canvas,shadow,!shadow.shadows_on_transparent);
  }
  SkAutoCanvasRestore restore(&canvas,true);
  canvas.translate(float(body.world.x),float(body.world.y));
  canvas.scale(float(body.world.width/body.image->width()),float(body.world.height/body.image->height()));
  SkPaint paint;
  paint.setShader(body.image->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,
      SkSamplingOptions(SkFilterMode::kLinear),nullptr));
  canvas.drawRect(SkRect::MakeWH(body.image->width(),body.image->height()),paint);
}
}
