#include "particles_3d_operators.hpp"
#include "particles_3d_fields.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/spatial.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <unordered_set>

namespace vecto::core {
namespace {
std::array<float,12> words(const SpatialMatrix& matrix) {
  std::array<float,12> result{};
  for(std::size_t i=0;i<12;++i)result[i]=float(matrix.m[i]);
  return result;
}
}

namespace {
// Condition lane bits the step's Field Conditions and Kill Fields already hold.
std::size_t field_bits_used(const Particle3DCoordinateFrame& step) {
  const auto holds=[](const auto& record){return record.field_program!=0;};
  return std::size_t(std::ranges::count_if(step.conditions,holds)+std::ranges::count_if(step.kills,holds));
}
// The nearest Particle Group above `id` inside `system`; nullopt at system level.
std::optional<Uuid> operator_scope(const Document& document,const Uuid& system,const Uuid& id) {
  for(auto owner=document.parent_of(id);owner && *owner!=system;owner=document.parent_of(*owner))
    if(const auto* parent=document.find_group(*owner);parent && parent->particles_3d && parent->particles_3d->role==Particle3DRole::group)
      return *owner;
  return std::nullopt;
}
// Whether a population of `group` belongs to `scope`: that group or one nested in it.
bool in_scope(const Document& document,const Uuid& group,const Uuid& scope) {
  for(auto owner=std::optional{group};owner;owner=document.parent_of(*owner))if(*owner==scope)return true;
  return false;
}
// Visible Change Group operators below the system, outside emitters and nested systems.
template<class Visit> void change_groups(const Document& document,const GroupIntent& root,Visit&& visit) {
  std::vector<Uuid> pending(root.children.rbegin(),root.children.rend());
  while(!pending.empty()) {
    const auto id=pending.back();pending.pop_back();
    const auto* group=document.find_group(id);
    if(!group || group->visibility==Visibility::off)continue;
    if(group->particles_3d) {
      const auto role=group->particles_3d->role;
      if(role==Particle3DRole::system || particle_3d_emitter(role))continue;
      if(role==Particle3DRole::change_group){visit(*group);continue;}
    }
    for(auto it=group->children.rbegin();it!=group->children.rend();++it)pending.push_back(*it);
  }
}
}

std::vector<Particle3DPopulation> particle_3d_populations(const Document& document,const Uuid& system,
    std::vector<Particle3DPopulation> populations) {
  const auto* root=document.find_group(system);
  if(!root)return populations;
  // Pairs a Change Group reaches from any population in its scope, until none are new; the
  // layout is structural, so it ignores animated enabled states.
  std::vector<std::pair<std::optional<Uuid>,Uuid>> changes;
  change_groups(document,*root,[&](const GroupIntent& group) {
    const auto& target=group.particles_3d->target;
    if(const auto* found=document.find_group(target);!target.empty() && found && found->particles_3d &&
        found->particles_3d->role==Particle3DRole::group && in_scope(document,target,system))
      changes.emplace_back(operator_scope(document,system,group.id),target);
  });
  for(bool added=true;added;) {
    added=false;
    for(const auto& [scope,target]:changes)
      for(std::size_t p=1;p<populations.size();++p) {
        if(scope && !in_scope(document,populations[p].group,*scope))continue;
        const Particle3DPopulation pair{populations[p].emitter,target};
        if(std::ranges::find(populations,pair)!=populations.end())continue;
        if(populations.size()+1>=(1U<<29))throw std::runtime_error("Too many 3D particle groups");
        populations.push_back(pair);added=true;
      }
  }
  return populations;
}

std::vector<std::uint32_t> particle_3d_event_sources(const Document& document,
    const std::vector<Particle3DPopulation>& populations,const Uuid& system,const Uuid& source,std::uint32_t emitter,
    std::span<const Uuid> emitters) {
  std::vector<std::uint32_t> result(populations.size(),0);
  // Another emitter: its own population only, not the particles a Change Group moved.
  const auto* chosen=source.empty()?nullptr:document.find_group(source);
  if(chosen && chosen->particles_3d && particle_3d_emitter(chosen->particles_3d->role)) {
    for(std::size_t p=1;p<populations.size() && p<=emitters.size();++p)
      if(emitters[p-1]==source && populations[p].emitter!=emitter)result[p]=1;
    return result;
  }
  for(std::size_t p=1;p<populations.size();++p)
    if(populations[p].emitter!=emitter && (source.empty() || source==system || in_scope(document,populations[p].group,source)))result[p]=1;
  return result;
}
std::uint32_t Particle3DOperatorSampler::condition(const Uuid& id) const noexcept {
  for(std::size_t index=0;index<sources_.size() && index<recorded_.size();++index)
    if(sources_[index].group->id==id && sources_[index].group->particles_3d->role==Particle3DRole::condition)return recorded_[index];
  return 0;
}

Particle3DOperatorSampler::Particle3DOperatorSampler(const Document& document,const Uuid& system,
    const std::vector<Particle3DPopulation>& populations,double fps)
    :document_(document),fps_(fps) {
  const auto* root=document.find_group(system);
  if(!root)return;
  // Operators anywhere below the system, except inside emitters (whose children are Shape
  // sources) and nested systems. Conditions are sources too, before the operators they hold.
  constexpr auto none=std::numeric_limits<std::size_t>::max();
  std::vector<std::pair<Uuid,std::size_t>> pending;
  for(auto it=root->children.rbegin();it!=root->children.rend();++it)pending.emplace_back(*it,none);
  while(!pending.empty()) {
    const auto [id,condition]=pending.back();pending.pop_back();
    const auto* group=document.find_group(id);
    if(!group || group->visibility==Visibility::off)continue;
    auto inner=condition;
    if(group->particles_3d) {
      const auto role=group->particles_3d->role;
      if(role==Particle3DRole::system || particle_3d_emitter(role))continue;
      if(particle_3d_operator(role)) {
        auto& source=sources_.emplace_back();source.group=group;source.condition=condition;
        source.seed=2166136261U;
        for(const unsigned char c:id.text())source.seed=(source.seed^c)*16777619U;
        turns_|=role==Particle3DRole::spin || role==Particle3DRole::align;
        grid_flows_|=role==Particle3DRole::grid_flow;
        avoids_|=role==Particle3DRole::avoid;
        if(role==Particle3DRole::form) {
          if(forms_>=kParticle3DFormLimit)
            throw std::runtime_error("A 3D particle system holds at most "+std::to_string(kParticle3DFormLimit)+" Form operators. Remove one.");
          source.form_index=forms_++;
          // Align to Normal turns particles, so a Form that has it or keys it orients the system.
          const auto* align=document.find_raw_only_animation_track(id,kParticle3DFormAlign);
          turns_|=group->particles_3d->form_align || (align && align->enabled);
        }
        if(const auto scope=operator_scope(document,system,id)) {
          // Population 0 is the unused system default.
          source.populations.assign(populations.size(),0);
          for(std::size_t p=1;p<populations.size();++p)
            if(in_scope(document,populations[p].group,*scope))source.populations[p]=1;
        }
        if(role==Particle3DRole::change_group) {
          const auto& target=group->particles_3d->target;
          source.targets.assign(populations.size(),std::numeric_limits<std::uint32_t>::max());
          for(std::size_t p=1;p<populations.size() && !target.empty();++p) {
            if(populations[p].group==target || (!source.populations.empty() && source.populations[p]==0))continue;
            const auto found=std::ranges::find(populations,Particle3DPopulation{populations[p].emitter,target});
            if(found!=populations.end())source.targets[p]=std::uint32_t(found-populations.begin());
          }
          continue;
        }
        if(role==Particle3DRole::condition)inner=sources_.size()-1; // Still placed: Position reads its frame.
        else if(role==Particle3DRole::speed || role==Particle3DRole::align || role==Particle3DRole::repel ||
            role==Particle3DRole::flock)continue; // No placement.
        if(role==Particle3DRole::follow || role==Particle3DRole::form) {
          // Nested paths (Form: target shapes) sampled at each step start when animated, else read once.
          source.path_owners=particle_3d_shape_owners(document,id);source.path_evaluated=particle_3d_shape_evaluated(document,id);
          const std::unordered_set<Uuid> owners(source.path_owners.begin(),source.path_owners.end());
          source.path_animated=std::ranges::any_of(document.raw_only_animation_tracks(),[&](const AnimationTrack& track) {
            return track.enabled && owners.contains(track.owner);
          }) || (source.path_evaluated && particle_3d_shape_time_driven(document,source.path_owners));
        }
        if(const auto* list=particle_3d_object_list(role)) {
          // Avoid, Follow Surface and Form: the listed objects that still exist, up to the limit;
          // the first step reads each.
          for(const auto& object:(*group->particles_3d).*list->member) {
            if(source.surfaces.size()>=kParticle3DAvoidObjectLimit)break;
            if(!document.contains_node(object))continue;
            auto& surface=source.surfaces.emplace_back();
            surface.object=object;
            surface.placement_tracks=placement_tracks(object);
          }
          if(role!=Particle3DRole::form)continue; // No placement.
        }
        source.placement_tracks=placement_tracks(id);
        if(role!=Particle3DRole::condition)continue;
      }
    }
    for(auto it=group->children.rbegin();it!=group->children.rend();++it)pending.emplace_back(*it,inner);
  }
}
std::vector<const AnimationTrack*> Particle3DOperatorSampler::placement_tracks(const Uuid& node) const {
  std::vector<const AnimationTrack*> result;
  std::unordered_set<Uuid> ancestry;
  for(auto owner=std::optional{node};owner;owner=document_.parent_of(*owner))ancestry.insert(*owner);
  for(const auto& track:document_.raw_only_animation_tracks())
    if(track.enabled && ancestry.contains(track.owner) &&
        (track.property.starts_with("transform.") || track.property.starts_with("spatial.")))
      result.push_back(&track);
  return result;
}
std::optional<SpatialMatrix> Particle3DOperatorSampler::placement(Source& source,double frame) {
  return placement(source.group->id,source.placement_tracks,source.still,frame);
}
std::optional<SpatialMatrix> Particle3DOperatorSampler::placement(const Uuid& node,
    const std::vector<const AnimationTrack*>& tracks,std::optional<SpatialMatrix>& still,double frame) {
  if(tracks.empty()) {
    if(!still)still=spatial_world(document_,node);
    return still;
  }
  // Every sample writes the same placement channels, so one detached copy serves all.
  samples_.clear();changed_.clear();
  for(const auto* track:tracks)
    if(const auto value=sample_track(*track,frame)) {
      samples_.push_back({track->id,track->owner,track->property,*value});changed_.push_back(track->owner);
    }
  if(!placed_)placed_=document_;
  apply_animation_samples(*placed_,samples_,document_.mutation_revision(),changed_);
  return spatial_world(*placed_,node);
}
std::optional<Particle3DOperatorSampler::ReadSurface> Particle3DOperatorSampler::read_surface(Source::Surface& surface,
    SpatialPoint origin,double start,double end,std::uint32_t resolution,std::string_view noun,std::size_t path_bytes,
    std::size_t& new_grid_bytes) {
  auto first=placement(surface.object,surface.placement_tracks,surface.still,start);
  auto last=placement(surface.object,surface.placement_tracks,surface.still,end);
  if(!first || !last)return std::nullopt;
  for(auto* pose:{&*first,&*last}) {pose->m[3]-=origin.x;pose->m[7]-=origin.y;pose->m[11]-=origin.z;}
  const auto first_inverse=inverse(*first),last_inverse=inverse(*last);
  if(!first_inverse || !last_inverse)return std::nullopt; // Zero scale.
  std::shared_ptr<const Particle3DSurfacePose> pose;
  auto grid=surface.source.grid(document_,surface.object,start,end,fps_,resolution,capture_,pose);
  if(!grid)return std::nullopt;
  // A grid the step before held costs nothing more; a new one must fit what is left.
  if(grid!=surface.last) {
    const auto bytes=grid->words.size()*sizeof(std::uint32_t);
    if(bytes>path_bytes-std::min(path_bytes,new_grid_bytes))
      throw std::runtime_error("3D particle "+std::string(noun)+" needs "+std::to_string(bytes)+" bytes of distance grid for \""+
          std::string(document_.name_of(surface.object))+"\"; the simulation input limit leaves "+
          std::to_string(path_bytes-std::min(path_bytes,new_grid_bytes))+". Lower Resolution or remove an object.");
    new_grid_bytes+=bytes;
    surface.last=grid;
  }
  const auto& m=first->m;
  const double volume=std::abs(m[0]*(m[5]*m[10]-m[6]*m[9])-m[1]*(m[4]*m[10]-m[6]*m[8])+m[2]*(m[4]*m[9]-m[5]*m[8]));
  return ReadSurface{std::move(grid),std::move(pose),*first_inverse,*last_inverse,*first,*last,float(std::cbrt(volume))};
}
std::vector<Particle3DFormedTarget> Particle3DOperatorSampler::form_targets(Source& source,Particle3DFormOperation operation,
    SpatialPoint origin,double start,double end,std::size_t path_bytes) {
  std::vector<Particle3DFormedTarget> targets;
  // The length of one frame unit in document pixels, from the authored (unanimated) placement,
  // so the shares stay fixed while a target moves or scales.
  const auto unit=[&](const Uuid& node) {
    const auto world=spatial_world(document_,node);
    if(!world)return 1.;
    const auto& m=world->m;
    const double scale=std::cbrt(std::abs(m[0]*(m[5]*m[10]-m[6]*m[9])-m[1]*(m[4]*m[10]-m[6]*m[8])+m[2]*(m[4]*m[9]-m[5]*m[8])));
    return std::isfinite(scale)?scale:1.;
  };
  const auto add=[&](std::shared_ptr<const Particle3DShapeSource> table,std::shared_ptr<const Particle3DShapeSource> pose,
      std::optional<SpatialMatrix> first,std::optional<SpatialMatrix> last,const Uuid& node) {
    if(!table || !first || !last)return;
    for(auto* placed:{&*first,&*last}) {placed->m[3]-=origin.x;placed->m[7]-=origin.y;placed->m[11]-=origin.z;}
    if(!inverse(*first))return; // Zero scale: nothing to form on.
    auto& target=targets.emplace_back();
    target.weight=particle_3d_form_weight(*table,operation,unit(node));
    target.entries=table->words.at(0);
    target.world_from_start=words(*first);
    target.world_from_end=words(*last);
    target.table=std::move(table);
    target.pose=std::move(pose);
  };
  // The nested shapes, re-read at each step start when animated.
  const auto kind=particle_3d_form_shape_kind(operation);
  if(!source.shape_kind || source.path_animated || *source.shape_kind!=kind) {
    if(!capture_)capture_=std::make_unique<Particle3DShapeCapture>();
    const Particle3DShapeContext context{capture_.get(),&document_,start};
    if(source.path_animated) {
      const auto sampled=sampled_owners_at_frame(document_,start,source.path_owners);
      source.shape=particle_3d_form_shapes(*sampled,source.group->id,operation,source.shape,path_bytes,context);
    } else source.shape=particle_3d_form_shapes(document_,source.group->id,operation,source.shape,path_bytes,context);
    source.shape_kind=kind;
  }
  if(source.shape)add(source.shape,nullptr,placement(source,start),placement(source,end),source.group->id);
  // The listed objects in their own frames.
  for(auto& surface:source.surfaces) {
    auto read=surface.form.read(document_,surface.object,operation,start/fps_,end/fps_,fps_,path_bytes,capture_);
    if(!read)continue;
    add(std::move(read->table),std::move(read->pose),placement(surface.object,surface.placement_tracks,surface.still,start),
        placement(surface.object,surface.placement_tracks,surface.still,end),surface.object);
  }
  // A Form whose targets all have no share forms nothing.
  if(std::ranges::none_of(targets,[](const auto& target){return target.weight>0;}))targets.clear();
  return targets;
}
void Particle3DOperatorSampler::sample(SpatialPoint origin,double start,double end,Particle3DCoordinateFrame& step,
    std::size_t path_bytes,Particle3DFieldCompiler* fields) {
  // One plus each Condition source's index in step.conditions; zero while it is disabled.
  recorded_.assign(sources_.size(),0);
  std::size_t new_grid_bytes{}; // Distance grids this step adds to the retained inputs.
  for(std::size_t index=0;index<sources_.size();++index) {
    auto& source=sources_[index];
    if(!particle_3d_enabled_at(document_,*source.group,start))continue;
    const auto settings=particle_3d_sample(document_,*source.group,start);
    const auto condition=source.condition<recorded_.size()?recorded_[source.condition]:0U;
    if(settings.role==Particle3DRole::condition) {
      auto& record=step.conditions.emplace_back();
      record.property=settings.condition_property;record.extract=settings.condition_extract;
      record.comparison=settings.condition_comparison;record.combine=settings.condition_combine;
      record.bypass=settings.condition_bypass;record.value=float(settings.condition_value);
      record.value_2=float(settings.condition_value_2);record.tolerance=float(settings.condition_tolerance);
      record.chance=float(settings.condition_chance);record.seed=std::uint32_t(settings.condition_seed);
      if(condition)record.chain=step.conditions[condition-1].chain;
      record.chain.push_back(std::uint32_t(step.conditions.size()-1));
      if(record.property==Particle3DConditionProperty::position || record.property==Particle3DConditionProperty::velocity)
        if(auto pose=placement(source,start)) {
          pose->m[3]-=origin.x;pose->m[7]-=origin.y;pose->m[11]-=origin.z;
          if(const auto inverted=inverse(*pose))record.start_from_world=words(*inverted); // Zero scale maps to the origin.
        }
      if(record.property==Particle3DConditionProperty::field) {
        const auto used=field_bits_used(step);
        const auto program=fields && used<kParticleFieldConditionLimit?
            fields->compile(source.group->id,kParticle3DConditionFieldChannel,origin,start,step):0U;
        if(program) {
          record.field_program=program;
          record.field_bit=std::uint32_t(used);
        } else {
          // Nothing to run: an empty stack reads as full influence, so the test is constant. A
          // Condition past the lane's 32 bits never passes (particle_3d_condition_warning).
          const auto compare=[&](float value) {
            const auto low=std::min(record.value,record.value_2),high=std::max(record.value,record.value_2);
            switch(record.comparison) {
              case Particle3DComparison::greater: return value>record.value;
              case Particle3DComparison::less: return value<record.value;
              case Particle3DComparison::equal: return std::abs(value-record.value)<=record.tolerance;
              case Particle3DComparison::not_equal: return std::abs(value-record.value)>record.tolerance;
              case Particle3DComparison::between: return value>=low && value<=high;
              case Particle3DComparison::outside: return value<low || value>high;
            }
            return false;
          };
          record.property=Particle3DConditionProperty::always;
          if(!fields || used>=kParticleFieldConditionLimit || !compare(1))record.chance=0;
        }
      }
      recorded_[index]=std::uint32_t(step.conditions.size());
      continue;
    }
    if(settings.role==Particle3DRole::change_group) {
      if(std::ranges::all_of(source.targets,[](std::uint32_t target){return target==std::numeric_limits<std::uint32_t>::max();}))continue;
      step.changes.push_back({source.targets,condition});
      continue;
    }
    if(settings.role==Particle3DRole::follow) {
      if(!source.path || source.path_animated) {
        if(source.path_evaluated && !capture_)capture_=std::make_unique<Particle3DShapeCapture>();
        const Particle3DShapeContext context{capture_.get(),&document_,start};
        if(source.path_animated) {
          const auto sampled=sampled_owners_at_frame(document_,start,source.path_owners);
          source.path=particle_3d_path_source(*sampled,source.group->id,source.path,path_bytes,context);
        } else source.path=particle_3d_path_source(document_,source.group->id,source.path,path_bytes,context);
      }
      if(!source.path)continue; // No nested path.
      auto first=placement(source,start),last=placement(source,end);
      if(!first || !last)continue;
      for(auto* pose:{&*first,&*last}) {pose->m[3]-=origin.x;pose->m[7]-=origin.y;pose->m[11]-=origin.z;}
      const auto first_inverse=inverse(*first);
      if(!first_inverse)continue; // Zero scale: no path.
      auto& follow=step.follows.emplace_back();follow.end=settings.follow_end;follow.speed=float(settings.follow_speed);
      follow.strength=float(settings.follow_strength);follow.radius=float(settings.follow_radius);follow.range=float(settings.follow_range);
      follow.start_from_world=words(*first_inverse);follow.world_from_start=words(*first);follow.world_from_end=words(*last);
      follow.path=source.path;follow.populations=source.populations;follow.condition=condition;
      continue;
    }
    if(settings.role==Particle3DRole::form) {
      auto targets=form_targets(source,settings.form_operation,origin,start,end,path_bytes);
      if(targets.empty())continue; // Nothing to form on.
      auto& form=step.fields.edit().forms.emplace_back();
      form.operation=settings.form_operation;
      form.distribution=settings.form_distribution;
      form.approach=settings.form_approach;
      form.arrival=settings.form_arrival;
      form.braking=settings.form_braking;
      form.align=settings.form_align;
      form.time=float(settings.form_time);
      form.time_variation=float(settings.form_time_variation);
      form.min_speed=float(settings.form_min_speed);
      form.brake_distance=float(settings.form_brake_distance);
      form.strength=float(settings.form_strength);
      form.tolerance=float(settings.form_tolerance);
      form.offset=float(settings.form_offset);
      form.offset_variation=float(settings.form_offset_variation);
      form.color=float(settings.form_color);
      form.align_distance=float(settings.form_align_distance);
      form.align_strength=float(settings.form_align_strength);
      form.seed=std::uint32_t(settings.form_seed);
      form.index=source.form_index;
      form.targets=std::move(targets);
      form.populations=source.populations;
      form.condition=condition;
      continue;
    }
    if(settings.role==Particle3DRole::spin || settings.role==Particle3DRole::align) {
      auto& turn=step.turns.emplace_back();turn.role=settings.role;turn.seed=source.seed;turn.populations=source.populations;
      turn.condition=condition;
      if(settings.role==Particle3DRole::align) {
        turn.align_axis=settings.align_axis;turn.strength=float(settings.align_strength);continue;
      }
      turn.spin_axis=settings.spin_axis;turn.rate=float(settings.spin_rate*std::numbers::pi/180);
      turn.variation=float(settings.spin_variation);
      if(turn.spin_axis==Particle3DSpinAxis::random)continue;
      // The Spin object's local axis in artboard space at the step start.
      const auto pose=placement(source,start);const auto column=std::size_t(turn.spin_axis)-1;
      const double x=pose?pose->m[column]:0,y=pose?pose->m[4+column]:0,z=pose?pose->m[8+column]:0,length=std::hypot(x,y,z);
      if(!(length>0) || !std::isfinite(length)) {step.turns.pop_back();continue;} // Zero scale: no axis.
      turn.axis={float(x/length),float(y/length),float(z/length)};
      continue;
    }
    if(settings.role==Particle3DRole::repel || settings.role==Particle3DRole::flock) {
      const bool repel=settings.role==Particle3DRole::repel;
      auto& record=step.neighbours.emplace_back();record.role=settings.role;record.mode=settings.neighbour_mode;
      record.neighbours=settings.neighbours;record.populations=source.populations;record.condition=condition;
      record.radius=float(repel?settings.repel_radius:settings.flock_radius);
      record.first=float(repel?settings.repel_strength:settings.flock_separation);
      if(!repel){record.second=float(settings.flock_alignment);record.third=float(settings.flock_cohesion);}
      // No reach or no effect: no grid for it.
      if(!(record.radius>0) || (record.first==0 && record.second==0 && record.third==0))step.neighbours.pop_back();
      continue;
    }
    if(settings.role==Particle3DRole::grid_flow) {
      // Directions and the lattice live in the object's frame at the step start.
      auto pose=placement(source,start);
      if(!pose)continue;
      pose->m[3]-=origin.x;pose->m[7]-=origin.y;pose->m[11]-=origin.z;
      const auto inverted=inverse(*pose);
      if(!inverted)continue; // Zero scale: no directions.
      auto& grid=step.fields.edit().grid_flows.emplace_back();
      const auto radians=[](double degrees){return float(degrees*std::numbers::pi/180);};
      grid.change=settings.grid_change;
      grid.plane=settings.grid_plane;
      grid.turn=settings.grid_turn;
      grid.snap=settings.grid_snap;
      grid.distance=float(settings.grid_distance);
      grid.time=float(settings.grid_time);
      grid.variation=float(settings.grid_variation);
      grid.heading=radians(settings.grid_heading);
      grid.heading_variation=radians(settings.grid_heading_variation);
      grid.heading_chance=float(settings.grid_heading_chance);
      grid.pitch=radians(settings.grid_pitch);
      grid.pitch_variation=radians(settings.grid_pitch_variation);
      grid.pitch_chance=float(settings.grid_pitch_chance);
      grid.constrain=float(settings.grid_constrain);
      grid.cell=float(settings.grid_cell);
      grid.seed=std::uint32_t(settings.grid_seed);
      grid.start_from_world=words(*inverted);
      grid.world_from_start=words(*pose);
      grid.populations=source.populations;
      grid.condition=condition;
      continue;
    }
    if(settings.role==Particle3DRole::avoid) {
      auto& avoid=step.fields.edit().avoids.emplace_back();
      avoid.response=settings.avoid_response;
      avoid.blocked=settings.avoid_blocked;
      avoid.own=settings.avoid_own;
      avoid.distance=float(settings.avoid_distance);
      avoid.variation=float(settings.avoid_variation);
      avoid.thickness=float(settings.avoid_thickness);
      avoid.turn_angle=float(settings.avoid_turn_angle*std::numbers::pi/180);
      avoid.tries=std::uint32_t(settings.avoid_tries);
      avoid.seed=std::uint32_t(settings.avoid_seed);
      avoid.populations=source.populations;
      avoid.condition=condition;
      avoid.trails=settings.avoid_trails;
      avoid.margin=float(settings.avoid_margin);
      for(auto& surface:source.surfaces) {
        auto read=read_surface(surface,origin,start,end,std::uint32_t(settings.avoid_resolution),"Avoid",path_bytes,new_grid_bytes);
        if(!read)continue; // No surface there, or zero scale: nothing to avoid.
        auto& record=avoid.surfaces.emplace_back();
        record.grid=std::move(read->grid);
        record.pose=std::move(read->pose);
        record.start_from_world=words(read->start_from_world);
        record.end_from_world=words(read->end_from_world);
        record.world_from_start=words(read->world_from_start);
        record.scale=read->scale;
      }
      continue;
    }
    if(settings.role==Particle3DRole::surface_follow) {
      auto& follow=step.fields.edit().surface_follows.emplace_back();
      follow.movement=settings.surface_movement;
      follow.distance=float(settings.surface_distance);
      follow.pull=float(settings.surface_pull);
      follow.pull_variation=float(settings.surface_pull_variation);
      follow.offset=float(settings.surface_offset);
      follow.offset_variation=float(settings.surface_offset_variation);
      follow.friction=float(settings.surface_friction);
      follow.separate=settings.surface_separate;
      follow.adhesion=float(settings.surface_adhesion);
      follow.adhesion_variation=float(settings.surface_adhesion_variation);
      follow.seed=std::uint32_t(settings.surface_seed);
      follow.populations=source.populations;
      follow.condition=condition;
      for(auto& surface:source.surfaces) {
        auto read=read_surface(surface,origin,start,end,std::uint32_t(settings.surface_resolution),"Follow Surface",path_bytes,
            new_grid_bytes);
        if(!read)continue; // No surface there, or zero scale: nothing to follow.
        auto& record=follow.surfaces.emplace_back();
        record.grid=std::move(read->grid);
        record.pose=std::move(read->pose);
        record.start_from_world=words(read->start_from_world);
        record.end_from_world=words(read->end_from_world);
        record.world_from_end=words(read->world_from_end);
        record.scale=read->scale;
      }
      continue;
    }
    if(settings.role==Particle3DRole::speed) {
      auto& speed=step.speeds.emplace_back();speed.mode=settings.speed_mode;speed.populations=source.populations;
      speed.condition=condition;
      if(speed.mode==Particle3DSpeedMode::limit){speed.first=float(settings.speed_minimum);speed.second=float(settings.speed_maximum);}
      else speed.first=float(speed.mode==Particle3DSpeedMode::set?settings.speed_target:settings.speed_scale);
      continue;
    }
    const bool kill=settings.role==Particle3DRole::kill;
    if(kill && settings.kill_mode==Particle3DKillMode::field) {
      // Past the lane's 32 bits, or with Rate 0, nothing dies. field.comp draws for each particle.
      const auto used=field_bits_used(step);
      if(!fields || used>=kParticleFieldConditionLimit || !(settings.kill_rate>0))continue;
      auto program=fields->compile(source.group->id,kParticle3DKillFieldChannel,origin,start,step);
      if(!program)program=Particle3DFieldCompiler::empty_program(step);
      auto& record=step.kills.emplace_back();record.mode=settings.kill_mode;record.populations=source.populations;
      record.condition=condition;record.first=float(settings.kill_rate);
      record.field_program=program;record.field_bit=std::uint32_t(used);
      record.seed=2166136261U;
      for(const unsigned char c:source.group->id.text())record.seed=(record.seed^c)*16777619U;
      continue;
    }
    if(kill && settings.kill_mode!=Particle3DKillMode::region) {
      auto& record=step.kills.emplace_back();record.mode=settings.kill_mode;record.populations=source.populations;
      record.condition=condition;
      if(record.mode==Particle3DKillMode::age)record.first=float(settings.kill_age);
      else if(record.mode==Particle3DKillMode::collisions)record.first=float(settings.kill_collisions);
      else {record.first=float(settings.kill_minimum);record.second=float(settings.kill_maximum);}
      continue;
    }
    auto first=placement(source,start),last=placement(source,end);
    if(!first || !last)continue;
    for(auto* pose:{&*first,&*last}) {pose->m[3]-=origin.x;pose->m[7]-=origin.y;pose->m[11]-=origin.z;}
    const auto first_inverse=inverse(*first),last_inverse=inverse(*last);
    if(!first_inverse || !last_inverse)continue; // Zero scale: nothing to hit or contain.
    Particle3DCollider* collider{};
    double radius{},width{},height{},depth{};
    if(kill) {
      auto& record=step.kills.emplace_back();record.mode=Particle3DKillMode::region;record.populations=source.populations;
      record.condition=condition;
      collider=&record.region;collider->shape=settings.kill_shape;collider->side=settings.kill_side;
      radius=settings.kill_radius;width=settings.kill_width;height=settings.kill_height;depth=settings.kill_depth;
    } else {
      collider=&step.colliders.emplace_back();
      collider->shape=settings.collide_shape;collider->side=settings.collide_side;collider->response=settings.collision;
      collider->bounce=float(settings.bounce);collider->friction=float(settings.friction);collider->populations=source.populations;
      collider->condition=condition;
      radius=settings.collide_radius;width=settings.collide_width;height=settings.collide_height;depth=settings.collide_depth;
    }
    collider->radius=float(radius);
    if(collider->shape==Particle3DColliderShape::box)collider->half_extent={float(width/2),float(height/2),float(depth/2)};
    if(collider->shape==Particle3DColliderShape::capsule)collider->half_extent={0,float(std::max(0.,height/2-radius)),0};
    collider->world_from_start=words(*first);collider->world_from_end=words(*last);
    collider->start_from_world=words(*first_inverse);collider->end_from_world=words(*last_inverse);
  }
}
std::size_t Particle3DOperatorSampler::bytes(const Particle3DCoordinateFrame& step,const Particle3DCoordinateFrame* previous) {
  std::size_t bytes=sizeof(Particle3DCoordinateFrame)+step.colliders.capacity()*sizeof(Particle3DCollider);
  bytes+=step.speeds.capacity()*sizeof(Particle3DSpeed)+step.kills.capacity()*sizeof(Particle3DKill);
  bytes+=step.turns.capacity()*sizeof(Particle3DTurn)+step.follows.capacity()*sizeof(Particle3DFollow);
  bytes+=step.neighbours.capacity()*sizeof(Particle3DNeighbour);
  const auto populations=[&](const auto& records){for(const auto& record:records)bytes+=record.populations.capacity()*sizeof(float);};
  populations(step.colliders);populations(step.speeds);populations(step.kills);populations(step.turns);populations(step.follows);
  populations(step.neighbours);
  bytes+=step.changes.capacity()*sizeof(Particle3DChange)+step.conditions.capacity()*sizeof(Particle3DCondition);
  populations(step.fields.grid_flows());
  populations(step.fields.avoids());
  populations(step.fields.surface_follows());
  populations(step.fields.forms());
  // A distance grid or posed model's step an Avoid or Follow Surface operator of the previous
  // step holds costs nothing more.
  const auto held=[&](const void* shared,const auto member) {
    if(!previous)return false;
    const auto in=[&](const auto& records) {
      return std::ranges::any_of(records,[&](const auto& kept) {
        return std::ranges::any_of(kept.surfaces,[&](const auto& other){return member(other)==shared;});
      });
    };
    return in(previous->fields.avoids()) || in(previous->fields.surface_follows());
  };
  const auto grid_of=[](const auto& surface)->const void* {return surface.grid.get();};
  const auto pose_of=[](const auto& surface)->const void* {return surface.pose.get();};
  const auto grids=[&](const auto& records,std::size_t record_bytes) {
    for(const auto& record:records) {
      bytes+=record.surfaces.capacity()*record_bytes;
      for(const auto& surface:record.surfaces) {
        if(!held(surface.grid.get(),grid_of))bytes+=sizeof(Particle3DSurfaceGrid)+surface.grid->words.capacity()*sizeof(std::uint32_t);
        if(surface.pose && !held(surface.pose.get(),pose_of))
          bytes+=sizeof(Particle3DSurfacePose)+surface.pose->words.capacity()*sizeof(std::uint32_t);
      }
    }
  };
  grids(step.fields.avoids(),sizeof(Particle3DAvoidSurface));
  grids(step.fields.surface_follows(),sizeof(Particle3DFollowedSurface));
  if(!step.fields.programs().empty() || !step.fields.grid_flows().empty() || !step.fields.avoids().empty() ||
      !step.fields.surface_follows().empty() || !step.fields.forms().empty()) {
    bytes+=sizeof(Particle3DStepFields::Data)+step.fields.programs().capacity()*sizeof(Particle3DFieldProgram)+
        step.fields.force_programs().capacity()*sizeof(std::uint32_t)+
        step.fields.grid_flows().capacity()*sizeof(Particle3DGridFlow)+
        step.fields.avoids().capacity()*sizeof(Particle3DAvoid)+
        step.fields.surface_follows().capacity()*sizeof(Particle3DSurfaceFollow)+
        step.fields.forms().capacity()*sizeof(Particle3DForm);
    // A program shared with the previous step costs nothing more.
    for(const auto& program:step.fields.programs()) {
      const bool shared=previous && std::ranges::find(previous->fields.programs(),program.words,&Particle3DFieldProgram::words)!=previous->fields.programs().end();
      if(!shared)bytes+=program.words->capacity()*sizeof(std::uint32_t);
    }
  }
  for(const auto& change:step.changes)bytes+=change.targets.capacity()*sizeof(std::uint32_t);
  for(const auto& condition:step.conditions)bytes+=condition.chain.capacity()*sizeof(std::uint32_t);
  for(const auto& follow:step.follows)
    if(follow.path && !(previous && std::ranges::any_of(previous->follows,[&](const auto& kept){return kept.path==follow.path;})))
      bytes+=sizeof(Particle3DPath)+follow.path->words.capacity()*sizeof(std::uint32_t);
  // Form target tables and poses the previous step's Forms held cost nothing more.
  const auto form_held=[&](const Particle3DShapeSource* table) {
    return previous && std::ranges::any_of(previous->fields.forms(),[&](const auto& kept) {
      return std::ranges::any_of(kept.targets,[&](const auto& other){return other.table.get()==table || other.pose.get()==table;});
    });
  };
  for(const auto& form:step.fields.forms()) {
    bytes+=form.targets.capacity()*sizeof(Particle3DFormedTarget);
    for(const auto& target:form.targets)
      for(const auto* table:{target.table.get(),target.pose.get()})
        if(table && !form_held(table))bytes+=sizeof(Particle3DShapeSource)+table->words.capacity()*sizeof(std::uint32_t);
  }
  for(const auto& program:step.fields.programs())
    for(const auto& [word,path]:program.paths) {
      const bool shared=previous && std::ranges::any_of(previous->fields.programs(),[&,table=path.get()](const auto& kept) {
        return std::ranges::any_of(kept.paths,[&](const auto& other){return other.second.get()==table;});
      });
      if(!shared)bytes+=sizeof(Particle3DPath)+path->words.capacity()*sizeof(std::uint32_t);
    }
  return bytes;
}
}
