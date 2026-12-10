#pragma once
#include "vecto/core/evaluator.hpp"
#include <string_view>
#include <unordered_map>

namespace vecto::core {
// A layout frame is a source visibility constraint, not another elastic skin.
// Consume it before fitting or inflation so it cannot reject/cut warped glyphs.
inline std::optional<std::string> prepare_deformer_text_clip(DrawItem& item,std::string_view name) {
  if (!item.text_layout || (!item.local_clip && !item.local_clip_path)) return {};
  auto clip = item.local_clip_path;
  if (!clip) {
    const auto b = *item.local_clip;
    auto rectangle = std::make_shared<CanonicalPath>(); rectangle->bounds = b;
    rectangle->elements = {{PathVerb::move,{{{b.x,b.y}}}},
        {PathVerb::line,{{{b.x+b.width,b.y}}}},
        {PathVerb::line,{{{b.x+b.width,b.y+b.height}}}},
        {PathVerb::line,{{{b.x,b.y+b.height}}}}, {PathVerb::close,{}}};
    clip = std::move(rectangle);
  }
  std::unordered_map<const CanonicalPath*,std::shared_ptr<const CanonicalPath>> clipped;
  std::optional<std::string> warning;
  const auto visible = [&](const std::shared_ptr<const CanonicalPath>& path) {
    if (!path) return path;
    if (const auto found = clipped.find(path.get()); found != clipped.end()) return found->second;
    // The common, fully visible case keeps the original path and all provenance.
    if (item.local_clip && !item.local_clip_path) {
      const auto b = *item.local_clip, p = path->bounds;
      if (p.x >= b.x && p.y >= b.y && p.x+p.width <= b.x+b.width && p.y+p.height <= b.y+b.height)
        return path;
    }
    auto result = evaluate_boolean_paths({path,clip},BooleanMode::intersection,
        {EvaluationQuality::final,.01});
    if (result.warning || !result.path) {
      warning = std::string(name)+" text clipping failed: "+result.warning.value_or("missing visible path");
      return path;
    }
    clipped.emplace(path.get(),result.path);
    return result.path;
  };
  auto path = visible(item.path);
  auto paint = item.text_paint_plan ? std::make_shared<TextPaintPlan>(*item.text_paint_plan) : nullptr;
  if (paint) for (auto& batch : paint->batches) batch.path = visible(batch.path);
  if (warning) return warning;
  item.path = std::move(path); item.text_paint_plan = std::move(paint);
  item.local_clip.reset(); item.local_clip_path.reset();
  return {};
}
} // namespace vecto::core
