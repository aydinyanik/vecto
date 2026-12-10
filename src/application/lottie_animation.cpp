#include "lottie_internal.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/rig_bake.hpp"
#include <array>
#include <cmath>
#include <functional>
#include <stdexcept>

namespace vecto::application::lottie_detail {
namespace {
constexpr std::array channels{kTransformPositionX,kTransformPositionY,kTransformRotation,
    kTransformScaleX,kTransformScaleY,kTransformOriginX,kTransformOriginY};
std::string fixed(std::string value) { return "{\"a\":0,\"k\":"+value+'}'; }
std::string separated(const MotionProperty& x,const MotionProperty& y) {
  return "{\"s\":true,\"x\":"+x.json+",\"y\":"+y.json+'}';
}
std::string ks(std::string p=fixed("[0,0,0]"),std::string s=fixed("[100,100,100]"),
    std::string r=fixed("0")) {
  return "{\"p\":"+p+",\"a\":"+fixed("[0,0,0]")+",\"s\":"+s+",\"r\":"+r+",\"o\":"+fixed("100")+'}';
}
// Dense Linear track sampled per source frame, reduced within `tolerance`.
AnimationTrack sampled_track(const Planner& plan,const Uuid& owner,const std::function<double(double)>& at,double tolerance) {
  std::vector<double> values;
  for(auto f=plan.result.source_start;f<=plan.result.source_end+1;++f)values.push_back(at(double(f)));
  AnimationTrack track{make_uuid_v7(),owner,"rig.stretch.frame",AnimationValueType::number,true,{}};
  for(const auto i:reduce_linear_keys(values,tolerance)) {
    AnimationKey key(make_uuid_v7(),double(plan.result.source_start)+double(i),values[i]);
    key.interpolation=AnimationInterpolation::linear;track.keys.push_back(std::move(key));
  }
  return track;
}
double bone_number(const Document& document,const Uuid& bone,std::string_view property,double frame) {
  if(const auto* track=document.find_base_animation_track(bone,std::string(property));track&&track->enabled)
    if(const auto v=sample_track(*track,frame))if(const auto* n=std::get_if<double>(&*v))return *n;
  return std::get<double>(*bone_property_value(document,bone,property));
}
bool descendant(const Document& document,const Uuid& id,const Uuid& parent) {
  for(auto node=std::optional{id};node;node=document.parent_of(*node))if(*node==parent)return true;
  return false;
}
bool reusable(const Document& document,const Uuid& id) {
  if(const auto* text=document.find_text(id))return !text->path_binding && text->effectors.empty();
  // Source images are owner-local image layers (LOTTIE-007); video stays blocked there.
  return document.find_primitive(id) || document.find_path(id) || document.find_group(id) ||
      document.raster.find_image(id);
}
}
bool Planner::moves(const Uuid& id) const {
  for(auto node=std::optional{id};node;node=document.parent_of(*node))if(motion.contains(node->text()))return true;
  return false;
}
bool Planner::reusable_branch(const Uuid& id) const {
  if(!reusable(document,id))return false;
  for(const auto& [dependency,consumed]:dependencies)if(descendant(document,Uuid{dependency},id) &&
      (consumed || !reusable(document,Uuid{dependency})))return false;
  return true;
}
void prepare_animation(Planner& plan,OutputSnapshot& snapshot) {
  std::unordered_map<std::string,std::array<const AnimationTrack*,7>> owners;
  for(const auto& track:plan.document.base_animation_tracks()) {
    check(plan.stop);
    if(frame_path_owner(plan,track.owner))continue;
    if(!track.enabled || track.keys.empty() || !plan.dependencies.contains(track.owner.text()) ||
        track.owner==plan.result.artboard || plan.accepted_tracks.contains(track.id.text()))continue;
    const auto channel=std::ranges::find(channels,track.property);
    if(channel!=channels.end())owners[track.owner.text()][channel-channels.begin()]=&track;
  }
  std::vector<AnimationSample> neutral;std::vector<Uuid> changed;
  // Bone stretch frames are evaluation-only rig mappings: export each as outer
  // nulls on the carried children (scale along the bone, or a pivot shift for
  // child Bones), then neutralize the stretch in the snapshot so it applies once.
  std::unordered_map<std::string,std::vector<MotionTransform>> stretch_prefix;
  // Constraints baked to Direct (bake_lottie_rigs) no longer read their tracks; baked
  // chains no longer read their bones' limit tracks either.
  for(const auto& stack:plan.document.object_constraints.all())for(const auto& tag:stack.tags) {
    if(!core::constraint_tag_direct(plan.document,stack.owner,tag))continue;
    const auto members=std::string(core::kConstraintTagPrefix)+tag.id.text()+".";
    const auto bones=core::constraint_chain_bones(plan.document,stack.owner,tag);
    for(const auto& track:plan.document.base_animation_tracks())
      if((track.owner==stack.owner&&track.property.starts_with(members))||
          (track.property.starts_with("bone.limit.")&&std::ranges::count(bones,track.owner)>0))
        plan.accepted_tracks.insert(track.id.text());
  }
  for(const auto& bone:plan.document.groups()) {
    check(plan.stop);
    if(!bone.bone||!plan.dependencies.contains(bone.id.text()))continue;
    const auto* stretch_track=plan.document.find_base_animation_track(bone.id,"bone.stretch");
    if(stretch_track&&!stretch_track->enabled)stretch_track=nullptr;
    if(!stretch_track&&bone.bone->stretch==1)continue;
    const auto lambda=[&](double f){return bone_number(plan.document,bone.id,"bone.stretch",f);};
    const auto across=[&](double f){
      BoneIntent sampled=*bone.bone;
      sampled.preserve_area=bone_number(plan.document,bone.id,"bone.preserve_area",f);
      sampled.max_width_change=bone_number(plan.document,bone.id,"bone.max_width_change",f);
      return bone_width_response(sampled,lambda(f));};
    bool blocked=false;
    for(const auto& child:bone.children) {
      const auto* group=plan.document.find_group(child);
      if(group&&!group->bone&&std::ranges::any_of(plan.document.groups(),[&](const GroupIntent& g){return g.bone&&descendant(plan.document,g.id,child);}))
        {plan.block(bone.id,"Bone stretch through Groups that hold Bones is not converted for Lottie yet.");blocked=true;break;}
    }
    if(blocked)continue;
    for(const auto& child:bone.children) {
      const auto* t=plan.document.transform_of(child);
      if(!t||!reusable(plan.document,child))continue;
      auto& prefix=stretch_prefix[child.text()];
      if(bone_of(plan.document,child)) {
        const auto pivot=[&](double f,bool y){
          const auto* track=plan.document.find_base_animation_track(child,std::string(y?kTransformPositionY:kTransformPositionX));
          const auto v=track&&track->enabled?sample_track(*track,f):std::nullopt;
          const double p=v?std::get<double>(*v):(y?t->position.y:t->position.x);
          return p*((y?across(f):lambda(f))-1);
        };
        const auto x=sampled_track(plan,child,[&](double f){return pivot(f,false);},1e-4);
        const auto y=sampled_track(plan,child,[&](double f){return pivot(f,true);},1e-4);
        const auto px=motion_property(plan,&x,0),py=motion_property(plan,&y,0);
        prefix.push_back({ks(separated(px,py)),px.keys+py.keys});
      } else {
        const auto sx=motion_property(plan,stretch_track,bone.bone->stretch,1,1);
        const auto ay=sampled_track(plan,child,across,1e-5);
        const auto sy=motion_property(plan,&ay,0,1,2);
        prefix.push_back({ks(fixed("[0,0,0]"),sx.json),sx.keys});
        prefix.push_back({ks(fixed("[0,0,0]"),sy.json),sy.keys});
      }
      owners.try_emplace(child.text());
    }
    neutral.push_back({{},bone.id,"bone.stretch",1.0});
    if(stretch_track) {
      (void)snapshot.document.set_animation_track_enabled(stretch_track->id,false);
      plan.accepted_tracks.insert(stretch_track->id.text());
    }
    for(const char* id:{"bone.preserve_area","bone.max_width_change"})
      if(const auto* track=plan.document.find_base_animation_track(bone.id,id))plan.accepted_tracks.insert(track->id.text());
    changed.push_back(bone.id);
  }
  for(const auto& [owner,tracks]:owners) {
    check(plan.stop);const Uuid id{owner};
    const auto* source=plan.document.transform_of(id);
    if(!source || !reusable(plan.document,id))continue;
    if(!plan.reusable_branch(id)) {
      plan.block(id,"Animated transforms feeding instances, generators, modifiers or path-bound Text need dependency-aware geometry conversion.");continue;
    }
    try {
      const std::array bases{source->position.x,source->position.y,source->rotation,
          source->scale.x,source->scale.y,source->origin.x,source->origin.y};
      std::array<MotionProperty,7> p;
      for(std::size_t i=0;i<p.size();++i)p[i]=motion_property(plan,tracks[i],bases[i],i>=5?-1:1,i==3?1:i==4?2:0);
      if(std::ranges::any_of(p,&MotionProperty::sampled))plan.sampled_motion.insert(owner);
      auto& bounds=plan.motion_bounds[owner];for(std::size_t i=0;i<p.size();++i)bounds[i]=p[i].range;
      std::vector<MotionTransform> transforms;
      const auto input=transform_input_matrix(*source);
      if(input!=AffineTransform{}) {
        auto [outer,inner]=matrix_transforms(input);
        transforms.push_back({std::move(outer)});transforms.push_back({std::move(inner)});
      }
      // Independent scalar schedules remain independent. Null parents encode
      // T(position) * R * Sx * Sy * T(-origin), including singular/signed scales.
      if(const auto prefix=stretch_prefix.find(owner);prefix!=stretch_prefix.end())
        transforms.insert(transforms.begin(),prefix->second.begin(),prefix->second.end());
      transforms.push_back({ks(separated(p[0],p[1]),fixed("[100,100,100]"),p[2].json),p[0].keys+p[1].keys+p[2].keys});
      transforms.push_back({ks(fixed("[0,0,0]"),p[3].json),p[3].keys});
      transforms.push_back({ks(fixed("[0,0,0]"),p[4].json),p[4].keys});
      transforms.push_back({ks(separated(p[5],p[6])),p[5].keys+p[6].keys});
      plan.motion.emplace(owner,std::move(transforms));
      for(const auto* track:tracks)if(track) {
        plan.accepted_tracks.insert(track->id.text());
        (void)snapshot.document.set_animation_track_enabled(track->id,false);
      }
      changed.push_back(id);
      for(std::size_t i=0;i<channels.size();++i)
        neutral.push_back({{},id,std::string(channels[i]),i==3 || i==4?1.:0.});
      auto& row=plan.result.rows[plan.row(id)];
      if(row.status!=LottieStatus::blocked) {
        row.status=plan.sampled_motion.contains(owner)?LottieStatus::vector_conversion:LottieStatus::native;
        row.reason=plan.sampled_motion.contains(owner)?"Feature-aware procedural transform curves; reusable local vector geometry.":
            "Native transform keys; reusable local vector geometry.";
      }
    } catch(const std::exception& error) { check(plan.stop);plan.block(id,error.what()); }
  }
  // Evaluate geometry at an invertible bind pose, not at a possibly zero-scale
  // playhead. Only this worker-owned snapshot is edited; source keys/base survive.
  if(!neutral.empty())apply_animation_samples(snapshot.document,neutral,snapshot.source_revision+1,changed);
}
} // namespace vecto::application::lottie_detail
