#include "lottie_internal.hpp"
#include "../evaluation/scalar_noise_evaluator.hpp"
#include <stdexcept>

namespace vecto::application::lottie_detail {
void prepare_trim(Planner& plan,OutputSnapshot& snapshot) {
  std::vector<AnimationSample> neutral;std::vector<Uuid> changed;
  for(const auto& source:plan.document.generate_modifiers()) {
    check(plan.stop);
    if(!source.enabled || source.kind!=GenerateModifierKind::trim || frame_path_owner(plan,source.id) ||
        !in_subtree(plan.document,source.id,plan.result.root) || plan.excluded_output(source.id) ||
        !(plan.potential?*plan.potential:plan.document).effective_visibility(source.id))continue;
    AnimatedTrim trim;trim.source=&source;const auto& repeat=source.trim;
    bool animated=repeat.units==TrimUnits::distance?repeat.distance_speed!=0:repeat.speed!=0;
    bool fallback=animated;
    for(const auto& track:plan.document.base_animation_tracks()) {
      if(!track.enabled || track.keys.empty() || !in_subtree(plan.document,track.owner,source.id))continue;
      animated=true;
      if(track.owner==source.id && track.property==kTrimStart)trim.start=&track;
      else if(track.owner==source.id && track.property==kTrimEnd)trim.end=&track;
      else if(track.owner==source.id && track.property==kTrimOffset)trim.offset=&track;
      else fallback=true;
    }
    if(!animated)continue;
    const auto profile=[](const auto& points) {return evaluate_spline_profile(points,0).value_or(1.);};
    if(repeat.units!=TrimUnits::percentage || repeat.iterations!=1 || repeat.start_variation!=0 ||
        repeat.end_variation!=0 || repeat.offset_variation!=0 || repeat.speed!=0 ||
        std::lround(std::clamp(profile(repeat.count_profile),0.,kMaximumTrimsPerIteration))!=1 ||
        std::clamp(profile(repeat.length_profile),0.,1.)!=1) {
      fallback=true;
    }
    // The pinned player sorts crossed endpoints; Vecto clips/wraps them. A
    // fixed outer endpoint gives an exact draw-on/off mapping, including the
    // shared sampler's overshoot clamping, without assuming sampled ordering.
    if(!((!trim.start && source.start==0) || (!trim.end && source.end==1))) {
      fallback=true;
    }
    if(fallback) {request_frame_paths(plan,source.id);continue;}
    plan.trim_sources.emplace(source.id.text(),trim);
    for(const auto* track:{trim.start,trim.end,trim.offset})if(track) {
      plan.accepted_tracks.insert(track->id.text());(void)snapshot.document.set_animation_track_enabled(track->id,false);
    }
    neutral.push_back({{},source.id,std::string(kTrimStart),0.});
    neutral.push_back({{},source.id,std::string(kTrimEnd),1.});
    neutral.push_back({{},source.id,std::string(kTrimOffset),0.});changed.push_back(source.id);
  }
  if(!neutral.empty())apply_animation_samples(snapshot.document,neutral,snapshot.source_revision+1,changed);
}
void convert_trim(Planner& plan,EvaluatedScene& scene) {
  for(const auto& [owner,trim]:plan.trim_sources) {
    check(plan.stop);const auto& source=*trim.source;
    if(frame_path_owner(plan,source.id) || plan.result.rows[plan.row(source.id)].status==LottieStatus::blocked)continue;
    try {
      DrawItem* draw{};
      for(auto& item:scene.items)if(item.owner==source.id) {
        if(draw)throw std::runtime_error("Animated Trim currently requires one source contour; multi-contour distribution needs qualified conversion.");
        draw=&item;
      }
      if(!draw || !draw->path || std::ranges::count(draw->path->elements,PathVerb::move,&PathElement::verb)!=1 ||
          draw->modifiers.size()!=1 || draw->modifiers.front()!=source.id)
        throw std::runtime_error("Animated Trim requires one complete, reusable source contour without downstream processing.");
      bool closed=std::ranges::any_of(draw->path->elements,[](const auto& element) {return element.verb==PathVerb::close;});
      // Trim emits open fragments even for a complete closed source. Closure
      // must come from authoritative topology, never coincident endpoint guesses.
      if(const auto* children=plan.document.children_of(source.id);children && children->size()==1) {
        const auto child=children->front();
        if(is_rectangle(plan.document.find_primitive(child)))closed=true;
        else if(const auto* path=plan.document.find_path(child);path && path->contours.size()==1)closed=path->contours.front().closed;
      }
      if(!closed && (trim.offset || source.range_offset!=0))
        throw std::runtime_error("Animated open-path Trim requires zero Path Offset; clipped travel differs from the player's wrapping.");
      bool stroke{};
      for(const auto& entry:draw->appearance_program)if(entry.opacity*entry.color.alpha>0) {
        // Gradient Strokes keep their fixed mapping through Trim; their stops must be opaque too.
        if(entry.kind!=AppearanceEntryKind::stroke || entry.opacity*entry.color.alpha!=1 || (gradient_material(entry) &&
            std::ranges::any_of(entry.material.stops,[](const auto& stop){return stop.color.alpha!=1;})))
          throw std::runtime_error("Animated Trim currently requires opaque strokes; changing fill closure or translucent coverage needs conversion.");
        if(closed && (trim.offset || source.range_offset!=0) &&
            (entry.stroke_cap!=StrokeCap::round || entry.stroke_join!=StrokeJoin::round))
          throw std::runtime_error("Closed-path Trim offset currently requires round caps and joins to preserve the full-range seam.");
        stroke=true;
      }
      if(!stroke)throw std::runtime_error("Animated Trim requires an eligible centered stroke.");
      if(closed && (trim.offset || source.range_offset!=0)) {
        auto complete=std::make_shared<CanonicalPath>(*draw->path);
        if(complete->elements.back().verb!=PathVerb::close)complete->elements.push_back({PathVerb::close,{}});
        draw->path=std::move(complete);
      }
      auto start=motion_property(plan,trim.start,source.start,100);
      auto end=motion_property(plan,trim.end,source.end,100);
      auto offset=motion_property(plan,trim.offset,source.range_offset,360);
      plan.trims.emplace(owner,MotionProperty{"{\"ty\":\"tm\",\"s\":"+start.json+",\"e\":"+end.json+
          ",\"o\":"+offset.json+",\"m\":1}",start.keys+end.keys+offset.keys});
      auto& row=plan.result.rows[plan.row(source.id)];
      row.status=plan.sampled_motion.contains(owner)?LottieStatus::vector_conversion:LottieStatus::native;
      row.reason="Percentage Trim on one stroked contour; full geometry reused with native range keys.";
      if(plan.sampled_motion.contains(owner))row.reason+=" Procedural motion uses the feature-aware scalar fit ("+number(plan.tolerances.scalar_relative*100)+"% probe tolerance).";
    } catch(const std::exception&) {check(plan.stop);request_frame_paths(plan,source.id);}
  }
}
} // namespace vecto::application::lottie_detail
