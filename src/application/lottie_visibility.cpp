#include "lottie_internal.hpp"
#include "vecto/core/visibility_ranges.hpp"
#include <stdexcept>

namespace vecto::application::lottie_detail {
void prepare_visibility(Planner& plan,OutputSnapshot& snapshot) {
  std::vector<AnimationSample> neutral;std::vector<Uuid> changed;
  for(const auto& track:plan.document.base_animation_tracks()) {
    check(plan.stop);
    if(!track.enabled || track.keys.empty() || track.property!=kNodeVisibility)continue;
    const auto* board=plan.document.owning_artboard(track.owner);
    if(!board || board->id!=plan.result.artboard || track.owner==board->id)continue;
    plan.visibility_tracks.emplace(track.owner.text(),&track);
    neutral.push_back({track.id,track.owner,track.property,std::int64_t(Visibility::on)});
    changed.push_back(track.owner);(void)snapshot.document.set_animation_track_enabled(track.id,false);
  }
  if(!neutral.empty())apply_animation_samples(snapshot.document,neutral,snapshot.source_revision+1,changed);
  // Dependency scanning and the single bind-pose evaluation see every branch
  // that may become visible, including nested initially hidden groups.
  plan.potential=&snapshot.document;
}
void qualify_visibility(Planner& plan) {
  for(const auto& [owner,track]:plan.visibility_tracks) {
    check(plan.stop);if(!plan.dependencies.contains(owner) || frame_path_owner(plan,track->owner))continue;
    if(!plan.reusable_branch(track->owner)) {
      plan.block(track->owner,"Animated visibility feeding processed or referenced geometry needs dependency-aware conversion.");continue;
    }
    plan.accepted_tracks.insert(track->id.text());
    auto& row=plan.result.rows[plan.row(track->owner)];
    if(row.status!=LottieStatus::blocked) {row.status=LottieStatus::native;row.reason="Discrete visibility with inherited group state.";}
  }
}
void convert_visibility(Planner& plan,const EvaluatedScene& scene) {
  const double start=plan.result.source_start,end=double(plan.result.source_end)+1;
  for(const auto& item:scene.items) {
    check(plan.stop);if(plan.visibility_opacities.contains(item.owner.text()) || frame_path_owner(plan,item.owner))continue;
    std::vector<const AnimationTrack*> tracks;
    for(auto id=std::optional{item.owner};id;id=plan.document.parent_of(*id))
      if(const auto it=plan.visibility_tracks.find(id->text());it!=plan.visibility_tracks.end())tracks.push_back(it->second);
    if(tracks.empty())continue;
    try {
      if(!item.modifiers.empty() || (!item.source.text().empty() && item.source!=item.owner))
        throw std::runtime_error("Animated visibility on processed geometry needs a dependency-aware converter.");
      std::set<double> times{start,end};
      for(const auto* track:tracks)animation_event_times(*track,start,end,times,plan.stop);
      // Match the render: the nearest non-Inherit value up the hierarchy decides,
      // so an explicit On child stays visible under an Off ancestor.
      const auto visible=[&](double frame) {
        for(const auto* track:tracks) {
          const auto sample=sample_track(*track,frame);
          if(!sample || !std::holds_alternative<std::int64_t>(*sample))throw std::runtime_error("Invalid discrete visibility sample.");
        }
        return effective_visibility_at(plan.document,item.owner,frame);
      };
      std::vector<std::pair<double,bool>> keys;
      for(const auto frame:times) {
        check(plan.stop);const bool value=visible(frame);
        if(frame<end && value!=visible(std::nextafter(frame,end)))
          throw std::runtime_error("An isolated visibility boundary value needs timed conversion.");
        if(keys.empty() || keys.back().second!=value)keys.emplace_back(frame,value);
      }
      MotionProperty property;
      if(keys.size()==1)property.json=std::string("{\"a\":0,\"k\":")+(keys.front().second?"100}":"0}");
      else {
        property.json="{\"a\":1,\"k\":[";property.keys=keys.size();
        for(const auto& [frame,value]:keys) {
          if(property.json.back()!='[')property.json+=',';
          property.json+="{\"t\":"+number(plan.result.output_frame(frame))+",\"s\":["+(value?std::string("100"):"0")+"],\"h\":1}";
        }
        property.json+="]}";
      }
      plan.visibility_opacities.emplace(item.owner.text(),std::move(property));
      auto& row=plan.result.rows[plan.row(item.owner)];
      if(row.status!=LottieStatus::blocked)row.reason+=" Discrete inherited visibility; geometry stored once.";
    } catch(const std::exception& error) { check(plan.stop);plan.block(item.owner,error.what()); }
  }
}
} // namespace vecto::application::lottie_detail
