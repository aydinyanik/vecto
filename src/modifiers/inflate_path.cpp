#include "inflate_prepared_cache.hpp"
#include "inflate_strength_blend.hpp"
#include "path_field_influence.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>

namespace vecto::core {
BendEvaluationResult evaluate_inflate_path(const std::shared_ptr<const CanonicalPath>& input,
    const BendIntent& intent, const BendEvaluationContext& context) {
  if (!valid_deformer_intent(intent)) return {input, "Inflate / Deflate parameters are invalid", 0, true};
  auto prepared=context.inflate_prepared_cache ? context.inflate_prepared_cache->get(input,intent.inflate.tension) :
      prepare_inflate_path(input,intent.inflate.tension);
  if (prepared->warning) return {input,prepared->warning,0,true};
  const auto warning=prepared->open ?
      std::optional<std::string>{"Inflate / Deflate leaves open contours unchanged"} : std::nullopt;
  auto* settled_cache=!context.field_value && !context.influence && !context.component_influence ?
      context.inflate_prepared_cache : nullptr;
  if (settled_cache)
    if (const auto output=settled_cache->output(prepared,intent.inflate))
      return inflate_detail::blend_inflate_strength(input,output,*prepared,intent,context,warning);
  std::vector<InflateContourState> contours(prepared->contours);
  auto output = std::make_shared<CanonicalPath>();
  output->fill_rule = input->fill_rule;
  const bool localized = context.field_value || context.influence || context.component_influence;
  auto skins=prepared->skins;
  std::size_t first{};
  bool bounds_empty = true;
  const auto append = [&](PathElement element, std::size_t source) {
    const auto index = output->elements.size();
    output->elements.push_back(element);
    const std::size_t count = element.verb == PathVerb::cubic ? 3 :
        element.verb == PathVerb::quadratic ? 2 : element.verb == PathVerb::close ? 0 : 1;
    for (std::size_t j = 0; j < count; ++j) {
      const auto p = element.points[j];
      auto& bounds = output->bounds;
      if (bounds_empty) { bounds = {p.x,p.y,0,0}; bounds_empty = false; }
      else {
        const auto x = std::min(bounds.x, p.x), y = std::min(bounds.y, p.y);
        bounds = {x, y, std::max(bounds.x+bounds.width, p.x)-x,
                       std::max(bounds.y+bounds.height, p.y)-y};
      }
    }
    // Copy only the provenance records that cover this source element.
    for (const auto& range : input->selections)
      if (source >= range.first && source < range.end) {
        auto selection = range;
        selection.first = index; selection.end = index+1; output->selections.push_back(std::move(selection));
      }
    for (const auto& range : input->point_anchors)
      if (source >= range.first && source < range.end) {
        auto anchor = range;
        anchor.first = index; anchor.end = index+1; output->point_anchors.push_back(std::move(anchor));
      }
  };
  parallel_work(skins.size(),
      prepared->points*context.parallel_field_sample_work,[&](std::size_t index) {
    auto& skin=skins[index];
    PathFieldInfluence influence{context, *input, &intent};
    influence.element(skin.first);
    for (std::size_t i = 0; i < skin.rest.size(); ++i) {
      influence.element(skin.sources[i]);
      const auto [value,mask]=influence.value_and_amount(skin.rest[i],skin.parameters[i]);
      skin.drive[i] = value*mask;
    }
  });
  inflate_detail::update_skin_targets(skins,localized);
  if (!inflate_detail::solve(contours,skins,prepared->reference,intent.inflate,localized))
    return {input,"Inflate / Deflate numerical failure: source skin could not be initialized",0,true};
  first = 0;
  std::size_t skin_index{};
  for (std::size_t c = 0; c < prepared->contours; ++c) {
    std::size_t end = first+1;
    while (end < input->elements.size() && input->elements[end].verb != PathVerb::move) ++end;
    if (skin_index < skins.size() && skins[skin_index].contour == c) {
      const auto& skin = skins[skin_index++];
      const auto& p = contours[c].positions;
      append({PathVerb::move, {{inflate_detail::cubic(p,0)[0], {}, {}}}},first);
      for (std::size_t i = 0; i < p.size(); ++i) {
        const auto curve = inflate_detail::cubic(p,i);
        append({PathVerb::cubic, {{curve[1],curve[2],curve[3]}}},skin.sources[(i+1)%p.size()]);
      }
      append({PathVerb::close,{}},end-1);
    } else for (std::size_t i = first; i < end; ++i) append(input->elements[i],i);
    first = end;
  }
  if (settled_cache) settled_cache->retain_output(prepared,intent.inflate,output);
  return inflate_detail::blend_inflate_strength(input,output,*prepared,intent,context,warning);
}
} // namespace vecto::core
