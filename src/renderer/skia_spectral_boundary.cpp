#include "skia_spectral_boundary.hpp"
#include "skia_effect_bounds.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "include/core/SkCanvas.h"
#include <cmath>
#include "skia_adapter_conversions.hpp"
#include "skia_render_caches.hpp"
#include "skia_scene_draw_internal.hpp"
#include "vecto/geometry/variable_width_stroke.hpp"
#include "include/core/SkPathUtils.h"
#include "include/pathops/SkPathOps.h"

#include <algorithm>
#include <deque>
#include <vector>

namespace vecto::renderer {
namespace {
struct Stroke final {
  double width{}, miter{};
  core::StrokeAlignment alignment{};
  core::StrokeCap cap{};
  core::StrokeJoin join{};
  friend bool operator==(const Stroke&,const Stroke&)=default;
};
struct Coverage final {
  bool fill{};
  std::vector<Stroke> strokes;
  friend bool operator==(const Coverage&,const Coverage&)=default;
};

bool inspect(const core::DrawItem& item,const core::EvaluatedEffect* effect,Coverage& coverage) {
  if(!item.path || item.image_pixels || item.paint_raster || item.filter_input ||
     item.raster_warp || item.local_clip || item.local_clip_path || !item.appearance_layers.empty()) return false;
  const auto entries=[&](const auto& program) {
    for(const auto& entry:program) {
      if(entry.opacity<=0 || entry.color.alpha<=0) continue;
      // Partial/paint-dependent coverage is evaluated from the real GPU input.
      if(entry.opacity*entry.color.alpha<1 || entry.material.type!=core::FillMaterialType::solid ||
         entry.blend_mode!=core::BlendMode::normal || entry.blend_paint || entry.path_length_material) return false;
      if(entry.kind==core::AppearanceEntryKind::fill) {coverage.fill=true;continue;}
      if(entry.kind!=core::AppearanceEntryKind::stroke || entry.brush_enabled || entry.brush_coverage ||
         entry.perspective_stroke || !entry.dash_pattern.empty() || geometry::uses_variable_width_stroke(entry)) return false;
      if(entry.stroke_width>0) coverage.strokes.push_back({entry.stroke_width,entry.miter_limit,
          entry.stroke_alignment,entry.stroke_cap,entry.stroke_join});
    }
    return true;
  };
  if(!entries(item.appearance_program)) return false;
  for(const auto& style:item.style_program) {
    if(!entries(style.entries)) return false;
    for(const auto& previous:style.effects) {
      if(effect && previous.effect==effect->effect) return coverage.fill || !coverage.strokes.empty();
      if(previous.enabled && previous.opacity>0) return false;
    }
  }
  return !effect && (coverage.fill || !coverage.strokes.empty());
}

struct BoundaryCache final {
  struct Entry final {
    core::ContentFingerprint geometry;
    Coverage coverage;
    std::shared_ptr<const SkPath> path;
    std::size_t bytes() const {return path->approximateBytesUsed()+coverage.strokes.capacity()*sizeof(Stroke);}
  };
  std::deque<Entry> entries;
  static constexpr std::size_t budget=16*1024*1024;

  std::shared_ptr<const SkPath> get(const core::DrawItem& item,Coverage coverage) {
    const auto fingerprint=core::path_fingerprint(*item.path);
    const auto found=std::find_if(entries.begin(),entries.end(),[&](const auto& entry) {
      return entry.geometry==fingerprint && entry.coverage==coverage;
    });
    if(found!=entries.end()) {
      auto entry=std::move(*found);entries.erase(found);entries.push_front(std::move(entry));
      return entries.front().path;
    }
    const auto source=detail::sk_path(*item.path);
    auto result=coverage.fill ? source : SkPath{};
    for(const auto& stroke:coverage.strokes) {
      SkPaint paint;paint.setStyle(SkPaint::kStroke_Style);
      paint.setStrokeWidth(float(stroke.width*(stroke.alignment==core::StrokeAlignment::center?1:2)));
      paint.setStrokeCap(detail::sk_stroke_cap(stroke.cap));
      paint.setStrokeJoin(detail::sk_stroke_join(stroke.join));
      paint.setStrokeMiter(float(stroke.miter));
      auto outline=skpathutils::FillPathWithPaint(source,paint);
      if(stroke.alignment!=core::StrokeAlignment::center) {
        SkPath aligned;
        const auto operation=stroke.alignment==core::StrokeAlignment::inside?kIntersect_SkPathOp:kDifference_SkPathOp;
        if(!Op(outline,source,operation,&aligned)) return {};
        outline=std::move(aligned);
      }
      if(result.isEmpty()) result=std::move(outline);
      else {
        SkPath united;
        if(!Op(result,outline,kUnion_SkPathOp,&united)) return {};
        result=std::move(united);
      }
    }
    auto path=std::make_shared<const SkPath>(std::move(result));
    Entry entry{fingerprint,std::move(coverage),path};
    const auto bytes=entry.bytes();
    if(bytes<=budget) {
      std::size_t used=bytes;for(const auto& current:entries) used+=current.bytes();
      while(!entries.empty() && (entries.size()>=16 || used>budget)) {used-=entries.back().bytes();entries.pop_back();}
      entries.push_front(std::move(entry));
    }
    return path;
  }
};
}

std::shared_ptr<const SkPath> spectral_boundary(const core::DrawItem& item,const core::EvaluatedEffect& effect) {
  Coverage coverage;
  if(!inspect(item,&effect,coverage)) return {};
  return detail::render_caches().get<BoundaryCache>().get(item,std::move(coverage));
}
std::shared_ptr<const SkPath> spectral_input_boundary(const core::DrawItem& item) {
  Coverage coverage;
  if(!inspect(item,nullptr,coverage)) return {};
  return detail::render_caches().get<BoundaryCache>().get(item,std::move(coverage));
}
std::optional<core::Rect> spectral_viewport_bounds(SkCanvas& canvas,const core::DrawItem& item,core::Rect full,
    bool exact_scope_boundary) {
  const core::EvaluatedEffect* optical{};
  for(const auto& style:item.style_program) for(const auto& effect:style.effects) {
    if(!detail::effect_is_active(effect) || effect.type==core::EffectType::group || effect.type==core::EffectType::fx_graph) continue;
    // Other raster stages can depend on distant input. Preserve their established
    // domain until they provide an explicit regional-input contract.
    if(effect.type!=core::EffectType::spectral_refraction || optical) return std::nullopt;
    optical=&effect;
  }
  if(!optical) return std::nullopt;
  const auto clip=canvas.getLocalClipBounds();
  const double left=std::max(full.x,double(clip.left())),top=std::max(full.y,double(clip.top()));
  const double right=std::min(full.x+full.width,double(clip.right())),bottom=std::min(full.y+full.height,double(clip.bottom()));
  if(right<=left || bottom<=top) return core::Rect{};
  const auto matrix=canvas.getLocalToDeviceAs3x3();
  const double scale=std::max<double>(1e-3,std::max<double>(std::hypot(matrix.getScaleX(),matrix.getSkewY()),
                                         std::hypot(matrix.getSkewX(),matrix.getScaleY())));
  auto region=core::padded({left,top,right-left,bottom-top},2/scale);
  // Alpha transport still needs offscreen input boundaries refracting into the
  // viewport. Source bounds exclude the potentially enormous light envelope.
  if(!exact_scope_boundary && !spectral_boundary(item,*optical)) region=core::united(region,detail::local_effect_bounds(item,false));
  return region;
}
} // namespace vecto::renderer
