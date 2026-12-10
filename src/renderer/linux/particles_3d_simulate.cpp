#include "particles_3d_vulkan.hpp"
#include "particles_3d_compact.hpp"
#include "particles_3d_layers.hpp"
#include "particles_3d_lighting.hpp"
#include "particles_3d_materials.hpp"
#include "particles_3d_shadows.hpp"
#include "particles_3d_sprites.hpp"
#include "particles_3d_surface_bake.hpp"
#include "particles_3d_trails.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <ranges>

namespace vecto::renderer::particles3d {
namespace {
// The byte allowance chooses GPU residency. This secondary limit bounds retained
// frame multiplicity and policy traversal, not the size of an individual frame.
constexpr std::size_t kHistoryMetadataLimit=128;
using History=std::vector<std::shared_ptr<State>>;
std::size_t checkpoint_bytes(const State& state) {
  return (state.channels.reservation?state.channels.reservation->bytes:0)+
      (state.batches.reservation?state.batches.reservation->bytes:0)+(state.trails.reservation?state.trails.reservation->bytes:0);
}
// The active tests of a spawn Condition chain, or nullopt when one tests Speed, Position or
// Velocity. A Chance picks the same particles at every step, so only changed settings flip it.
std::optional<std::vector<core::Particle3DCondition>> spawn_tests(const core::Particle3DForceTick* tick,std::uint32_t condition) {
  std::vector<core::Particle3DCondition> tests;
  if(!condition)return tests;
  if(!tick || !tick->coordinates || condition>tick->coordinates->conditions.size())return std::nullopt;
  const auto& conditions=tick->coordinates->conditions;
  for(const auto index:conditions[condition-1].chain) {
    if(index>=conditions.size())return std::nullopt;
    auto test=conditions[index];
    if(test.bypass)continue;
    using P=core::Particle3DConditionProperty;
    if(test.property!=P::always && test.property!=P::age && test.property!=P::life &&
        test.property!=P::collisions && test.property!=P::died && test.property!=P::field)return std::nullopt;
    test.start_from_world={};test.chain.clear();tests.push_back(std::move(test));
  }
  return tests;
}
// Slots a state with `emitted_ticks` can use: every requested birth, at most Maximum.
// Shape Particles births are counted on the GPU (7.6), bounded per Source parent over the
// longest Source lifespan L: Rate spawns at most Rate x L + 1; Burst spawns Burst Count each
// time the parent starts to pass and at every Burst Interval of its age. Age and Life only
// grow (as do Collisions; Died changes once), so a chain of unchanging such tests flips at most
// once per Greater/Less test and twice per other test, and a parent starts to pass at most
// flips/2 + 1 times (once without a Condition); other chains may start once a step. Chains resolve in order; Source cycles may
// take any slot.
std::uint64_t requested_slots(const core::Particle3DFrame& frame,std::uint32_t emitted_ticks) {
  const auto capacity=std::uint64_t(frame.capacity),emitters=frame.emitters.size();
  struct Spawn final {
    double rate{},burst{},interval{},spacing{};bool rated{},bursts{},stepwise{},travel{};
    std::optional<std::vector<core::Particle3DCondition>> tests; // The first step's, while every step agrees.
  };
  std::vector<std::uint64_t> births(emitters,0),fans(emitters,1);std::vector<double> life(emitters,0),speeds(emitters,0);
  std::vector<std::optional<Spawn>> spawns(emitters);std::vector<std::vector<bool>> sources(emitters);
  for(const auto& run:frame.runs) {
    if(run.tick>=emitted_ticks || run.emitter>=emitters)continue;
    const auto e=run.emitter;
    life[e]=std::max(life[e],run.lifetime*(1+double(run.lifetime_variation)));
    speeds[e]=std::max(speeds[e],std::abs(run.speed)*(1+double(run.speed_variation)));
    // Each birth makes Branches particles.
    const std::uint64_t fan=run.branching()?run.branching()->branches:1U;fans[e]=std::max(fans[e],fan);
    if(!run.events()) {births[e]=std::min(capacity,births[e]+(run.increment[0]+1)*fan);continue;}
    auto& spawn=spawns[e];if(!spawn)spawn.emplace();
    const auto& events=*run.events();
    // Even spawns by the parents' travel (bounded below).
    if(run.branching() && run.branching()->even) {
      spawn->spacing=spawn->travel?std::min(spawn->spacing,double(run.branching()->spacing)):double(run.branching()->spacing);
      spawn->travel=true;
    }
    else if(events.emission==core::Particle3DEmission::burst) {
      spawn->bursts=true;spawn->burst=std::max(spawn->burst,std::ceil(double(events.burst_count)));
      if(events.burst_interval>0)spawn->interval=spawn->interval>0?std::min(spawn->interval,double(events.burst_interval)):events.burst_interval;
    } else {spawn->rated=true;spawn->rate=std::max(spawn->rate,double(events.rate));}
    if(!spawn->stepwise) {
      auto tests=spawn_tests(run.tick<frame.force_ticks.size()?&frame.force_ticks[run.tick]:nullptr,events.condition);
      if(!tests || (spawn->tests && *spawn->tests!=*tests)){spawn->stepwise=true;spawn->tests.reset();}
      else if(!spawn->tests)spawn->tests=std::move(tests);
    }
    sources[e].resize(emitters,false);
    // Population p>0 is emitter p-1's own births; Change Group populations may hold any emitter's.
    for(std::size_t p=1;p<events.sources.size();++p)if(events.sources[p]) {
      if(p<=emitters)sources[e][p-1]=true;
      else for(std::size_t s=0;s<emitters;++s)sources[e][s]=sources[e][s] || s!=e;
    }
  }
  double step=0;
  for(const auto& tick:frame.force_ticks)if(tick.end>tick.start)step=step>0?std::min(step,tick.end-tick.start):tick.end-tick.start;
  // Even spawns by travel: a parent's path is bounded by its initial speed and the steadiest
  // pushes of the forces (Directional and Acceleration; Wind, Drag, Attractor and Vortex up to
  // their Acceleration Cap; Turbulence by its strength), with half again as margin.
  double push=0;
  for(const auto& tick:frame.force_ticks) {
    double sum=0;
    for(const auto& force:tick.forces) {
      const auto kind=int(force.parameters[0]);
      const double vector=std::hypot(force.vector[0],force.vector[1],force.vector[2]),cap=force.parameters[2];
      if(kind==0 || kind==1)sum+=vector;
      else if(kind==2 || kind==3 || kind==6 || kind==7)sum+=cap>0 && std::isfinite(cap)?cap:std::abs(force.radial[1]);
      else if(kind==5)sum+=std::abs(force.radial[1]);
    }
    push=std::max(push,sum);
  }
  const auto limited=[&](double value){return value>=double(capacity)?capacity:std::uint64_t(std::max(0.,value));};
  for(bool resolved=true;resolved;) {
    resolved=false;
    for(std::size_t e=0;e<emitters;++e) {
      if(!spawns[e] || std::ranges::any_of(std::views::iota(std::size_t{0},emitters),
          [&](std::size_t s){return sources[e][s] && spawns[s];}))continue;
      std::uint64_t parents{};double longest=0;
      for(std::size_t s=0;s<emitters;++s)if(sources[e][s]) {parents=std::min(capacity,parents+births[s]);longest=std::max(longest,life[s]);}
      const auto& spawn=*spawns[e];
      double edges=1;
      if(spawn.stepwise)edges=step>0?std::ceil(longest/step)+1:double(capacity);
      else if(spawn.tests) {
        double flips=0;
        for(const auto& test:*spawn.tests)if(test.property!=core::Particle3DConditionProperty::always)
          flips+=test.comparison==core::Particle3DComparison::greater || test.comparison==core::Particle3DComparison::less?1:2;
        edges=std::floor(flips/2)+1;
      }
      double fastest=0;
      for(std::size_t s=0;s<emitters;++s)if(sources[e][s])fastest=std::max(fastest,speeds[s]);
      const double path=1.5*(fastest*longest+.5*push*longest*longest);
      const double per_parent=double(fans[e])*(spawn.travel?std::ceil(path/std::max(spawn.spacing,.5))+2:
          (spawn.rated?std::ceil(spawn.rate*longest)+1:0)+
          (spawn.bursts?spawn.burst*(edges+(spawn.interval>0?std::floor(longest/spawn.interval):0)):0));
      births[e]=std::min(capacity,births[e]+limited(per_parent*double(parents)));spawns[e].reset();resolved=true;
    }
  }
  std::uint64_t total{};
  for(std::size_t e=0;e<emitters;++e)total=std::min(capacity,total+(spawns[e]?capacity:births[e]));
  return total;
}
bool checkpoint_before(const State& a,const State& b) {
  if(a.tick!=b.tick)return a.tick<b.tick;
  if(a.emitted_ticks!=b.emitted_ticks)return a.emitted_ticks<b.emitted_ticks;
  return a.frame->seconds<b.frame->seconds;
}
// Share optional residency across owners, then thin their densest timeline
// interval. Keep both temporal endpoints while that owner's allowance permits.
std::size_t history_victim(const History& history,bool releasable_only) {
  std::size_t total_bytes{};
  for(const auto& state:history)total_bytes+=checkpoint_bytes(*state);
  std::size_t owner_index=history.size();double largest_share=-1;
  for(std::size_t i=0;i<history.size();++i) {
    if(releasable_only && history[i].use_count()!=1)continue;
    std::size_t bytes{},count{};
    for(const auto& state:history)if(state->frame->owner==history[i]->frame->owner) {
      bytes+=checkpoint_bytes(*state);++count;
    }
    const double share=std::max(total_bytes?double(bytes)/double(total_bytes):0.,
        double(count)/double(history.size()));
    if(share>largest_share) {largest_share=share;owner_index=i;}
  }
  if(owner_index==history.size())return owner_index;
  std::size_t victim=owner_index;bool interior_found=false;
  std::uint32_t smallest_ticks=UINT32_MAX;double smallest_seconds=INFINITY;
  for(std::size_t i=0;i<history.size();++i) {
    if(history[i]->frame->owner!=history[owner_index]->frame->owner ||
        (releasable_only && history[i].use_count()!=1))continue;
    const State* before=nullptr;const State* after=nullptr;
    for(const auto& neighbor:history) {
      if(neighbor->frame->owner!=history[i]->frame->owner)continue;
      if(checkpoint_before(*neighbor,*history[i]) && (!before || checkpoint_before(*before,*neighbor)))before=neighbor.get();
      if(checkpoint_before(*history[i],*neighbor) && (!after || checkpoint_before(*neighbor,*after)))after=neighbor.get();
    }
    if(!before || !after)continue;
    const auto ticks=after->tick-before->tick;
    const auto seconds=after->frame->seconds-before->frame->seconds;
    if(!interior_found || ticks<smallest_ticks || (ticks==smallest_ticks && seconds<smallest_seconds)) {
      victim=i;interior_found=true;smallest_ticks=ticks;smallest_seconds=seconds;
    }
  }
  return victim;
}
}
bool Cache::compact(Slot& slot,bool counter_snapshot) {
  return record_live_compaction(gpu,layout,compact_pipeline,slot,budget_,pool_,counter_snapshot);
}
bool bounded_continuation(const core::Particle3DFrame& frame,const State& state) {
  return compatible_history(frame,state);
}
bool compatible_count_history(const core::Particle3DFrame& frame,const core::Particle3DFrame& before) {
  return frame.seconds>=before.seconds && compatible_emission_prefix(frame,before,
      before.force_ticks.empty() && !before.runs.empty()?1U:std::uint32_t(before.force_ticks.size()));
}

void Cache::remember(const std::shared_ptr<State>& state) {
  if(state->preview_threshold!=16777216U)return; // Request-local preview never enters exact history.
  // Retained states of one owner agree pairwise on their common prefixes: each
  // insertion drops the states it disagrees with. Agreement with the state of
  // the longest common prefix therefore implies agreement with every other one.
  const State* furthest{};std::uint32_t furthest_ticks{};
  for(const auto& old:states_)if(old!=state && old->frame->owner==state->frame->owner) {
    const auto ticks=std::min(state->emitted_ticks,old->emitted_ticks);
    if(!furthest || ticks>furthest_ticks) {furthest=old.get();furthest_ticks=ticks;}
  }
  const bool agrees=furthest && compatible_emission_prefix(*state->frame,*furthest->frame,furthest_ticks);
  std::erase_if(states_,[&](const auto& old) {
    if(old==state || old->frame->owner!=state->frame->owner)return false;
    // A backwards request observes only a prefix. Do not discard compatible
    // future states merely because they extend beyond that observed prefix.
    if(!agrees && !compatible_emission_prefix(*state->frame,*old->frame,
        std::min(state->emitted_ticks,old->emitted_ticks)))return true;
    return old->tick==state->tick && old->emitted_ticks==state->emitted_ticks &&
        old->frame->seconds==state->frame->seconds && old->frame->capacity==state->frame->capacity;
  });
  if(std::find(states_.begin(),states_.end(),state)==states_.end())states_.push_back(state);
  // Every submitted exact frame fits until actual Vulkan reservations require
  // temporal thinning. Slot/replay/fence pins remain charged after history drops.
  std::size_t retained{};
  for(const auto& checkpoint:states_)retained+=checkpoint_bytes(*checkpoint);
  const auto limit=budget_->limit(solid::RenderAllocation::bodies)/4;
  while(!states_.empty() && (states_.size()>kHistoryMetadataLimit || retained>limit)) {
    const auto victim=history_victim(states_,false);
    retained-=checkpoint_bytes(*states_[victim]);states_.erase(states_.begin()+std::ptrdiff_t(victim));
  }
}
void Cache::evict_history_for(std::size_t bytes) {
  while(!states_.empty() && budget_->available(solid::RenderAllocation::bodies)<bytes) {
    const auto victim=history_victim(states_,true);
    if(victim==states_.size())break; // Required replay/fence/image pins remain charged.
    states_.erase(states_.begin()+std::ptrdiff_t(victim));
  }
}
// The render-only records after `window` tick records: table[window] points at the two
// output projections, the Depth Fog words, one look record per population and the Trail
// sections. Returns the Trail recording section's offset; 0 when `staging` bytes cannot hold it.
std::uint32_t append_render_records(const core::Particle3DFrame& frame_ref,std::vector<std::uint32_t>& table,
    std::size_t table_begin,std::size_t window,std::size_t staging) {
  const auto* frame=&frame_ref;
  table[window]=std::uint32_t(table.size());
  if((table.size()+40)*sizeof(std::uint32_t)>staging)return 0;
  for(const auto& output:{frame->output_from_world,frame->output_from_local})
    for(float value:projection_rows(frame->camera,output))table.push_back(std::bit_cast<std::uint32_t>(value));
  // Depth Fog (8.6): linear rgb, amount scaled by the color's alpha, near, far; word 38 the
  // lighting block and word 39 the shadow block (written below).
  const auto fog=core::color_in_space(frame->fog_color,core::ColorSpace::linear_srgb);
  for(float value:std::array<float,8>{float(fog.red),float(fog.green),float(fog.blue),float(frame->fog_amount*fog.alpha),
      float(frame->fog_near),float(frame->fog_far),0,0})table.push_back(std::bit_cast<std::uint32_t>(value));
  // Render-only records follow the two projection matrices and the fog words. Particle group
  // IDs index this table; replay compatibility deliberately ignores its contents.
  const auto look_count=std::max<std::size_t>(1,frame->looks.size());
  const auto sprites=sprite_slots(*frame);
  constexpr std::size_t look_stride=24+8*core::kParticleLookLifeSamples,trail_word=2069;
  if(look_count>(UINT32_MAX-table.size())/look_stride ||
      (table.size()+look_count*look_stride)*sizeof(std::uint32_t)>staging)return 0;
  for(std::size_t group=0;group<look_count;++group) {
    const auto look=frame->looks.empty()?core::Particle3DLook{frame->size,frame->intensity}:frame->looks[group];
    const auto color=core::color_in_space(look.color,core::ColorSpace::linear_srgb);
    // An Object look (8.7) draws as Discs here; the path tracer renders its nested objects.
    const bool object=look.shape==core::Particle3DShape::object;
    const auto drawn_shape=object?core::Particle3DShape::disc:look.shape;
    for(float value:std::array<float,8>{float(look.size),float(look.intensity),float(look.opacity*color.alpha),float(drawn_shape),
        float(color.red),float(color.green),float(color.blue),float(look.blend)})table.push_back(std::bit_cast<std::uint32_t>(value));
    for(const auto& sample:look.life)
      for(float value:std::array<float,8>{sample.size,sample.opacity,0,0,sample.color[0],sample.color[1],sample.color[2],sample.color[3]})
        table.push_back(std::bit_cast<std::uint32_t>(value));
    // Object particles the path tracer renders are left out of this image: their Visibility
    // thresholds (words 2056-2060) vanish them at every depth. The export never reads them.
    const bool traced=object && frame->objects_traced;
    const float never=std::numeric_limits<float>::max();
    for(double depth:look.visibility_depths)table.push_back(std::bit_cast<std::uint32_t>(traced?never:float(depth)));
    table.insert(table.end(),{std::uint32_t(look.visibility || traced),std::uint32_t(look.motion_blur),
        std::bit_cast<std::uint32_t>(float(look.size_variation)),std::bit_cast<std::uint32_t>(float(look.opacity_variation))});
    // Word 2065 marks the orientation (bit 0) and inherited color (bit 1) channels, an Object
    // look (bit 3, object_export.comp) and from bit 8 the first Form channel
    // (appearance.glsl); word 2066 is the first atlas slot of the look's Sprites plus one,
    // zero without artwork (tiles.comp); words 2067-2068 are the Streak Length (seconds) and
    // Max Length (artboard pixels); word 2070 the Sprite count (or an Object look's nested
    // object count) with Random Pick in bit 31, word 2071 the Pick Seed (sprite.glsl
    // spriteSlot, object_export.comp).
    const auto first=sprite_first_slot(sprites,look);
    const auto sprite=first==sprites.size()?0U:std::uint32_t(first)+1;
    const auto random_pick=look.sprite_pick==core::Particle3DSpritePick::random?1U<<31:0U;
    const auto pick=sprite?std::uint32_t(look.sprites.size())|random_pick:
        object?std::uint32_t(look.objects.size())|random_pick:0U;
    const auto layout=(frame->oriented?1U:0U)|(frame->events?2U:0U)|(frame->splat_births?4U:0U)|(object?8U:0U)|
        (form_channel(*frame)<<8);
    table.insert(table.end(),{std::bit_cast<std::uint32_t>(float(look.hue_variation)),layout,sprite,
        std::bit_cast<std::uint32_t>(float(look.streak_length)),std::bit_cast<std::uint32_t>(float(look.streak_max_length)),0U,
        pick,look.sprite_seed});
  }
  // Word 2069 of every look: the Trail render section (tiles.comp trail.glsl), then the
  // recording section trails.comp reads for the dispatched ticks.
  const auto trail_render=std::uint32_t(table.size()),trail_recording=write_trail_sections(*frame,table,table_begin,window);
  if(!trail_recording || table.size()*sizeof(std::uint32_t)>staging)return 0;
  for(std::size_t group=0;group<look_count;++group)table[trail_render-look_count*look_stride+group*look_stride+trail_word]=trail_render;
  // Word 38 after the projections: the lighting block of a lit system (8.6), 0 otherwise.
  if(particle_lit(*frame)) {
    table[table[window]+38]=append_particle_lighting(table,*frame);
    if(table.size()*sizeof(std::uint32_t)>staging)return 0;
  }
  // Word 39: the shadow block of a system casting into or reading its 3D Layer's particle
  // shadow grid (8.6, P3D-006 B), 0 otherwise.
  if(const auto block=append_particle_shadows(table,*frame)) {
    table[table[window]+39]=block;
    if(table.size()*sizeof(std::uint32_t)>staging)return 0;
  }
  // Materials on particles (shader-graph.md 5.8): records after everything above; look word 10.
  append_particle_materials(*frame,table,trail_render-look_count*look_stride,look_stride);
  if(table.size()*sizeof(std::uint32_t)>staging)return 0;
  return trail_recording;
}
bool Cache::simulate(Slot& slot,const std::shared_ptr<const core::Particle3DFrame>& frame,
    std::shared_ptr<State> previous, std::uint32_t max_ticks, std::uint32_t preview_threshold) {
  preview_threshold=std::min(preview_threshold,16777216U);
  slot.previous=std::move(previous);
  if(slot.previous && ((slot.previous->preview_threshold!=preview_threshold && slot.previous->preview_threshold!=16777216U) || !compatible_history(*frame,*slot.previous)))slot.previous.reset();
  if(!slot.previous) {
    // The latest compatible checkpoint: test candidates from the latest tick down.
    std::vector<const std::shared_ptr<State>*> candidates;
    for(const auto& state:states_)
      if(state->preview_threshold==preview_threshold || state->preview_threshold==16777216U)candidates.push_back(&state);
    std::ranges::stable_sort(candidates,[](const auto* a,const auto* b){return (*a)->tick>(*b)->tick;});
    for(const auto* state:candidates)if(compatible_history(*frame,**state)) {slot.previous=*state;break;}
  }
  slot.state=std::make_shared<State>();slot.state->frame=frame;slot.state->preview_threshold=preview_threshold;
  slot.state->tick=frame->completed_ticks;
  if(max_ticks!=UINT32_MAX)slot.state->tick=std::min(slot.state->tick,
      (slot.previous?slot.previous->tick:0)+max_ticks);
  slot.simulated_ticks=slot.state->tick-(slot.previous?slot.previous->tick:0);
  slot.state->emitted_ticks=slot.state->tick;
  if(slot.state->tick==frame->completed_ticks && frame->force_ticks.size()>frame->completed_ticks)
    ++slot.state->emitted_ticks;
  if(frame->force_ticks.empty() && !frame->runs.empty())slot.state->emitted_ticks=1;
  // Only ticks this submission dispatches are uploaded, rebased to the first one:
  // continuing a long history uploads its new ticks, not the whole history.
  const auto first_tick=slot.previous?slot.previous->tick:0;
  const auto dispatch_end=std::max(slot.state->tick,slot.state->emitted_ticks);
  const auto table_end=std::uint32_t(std::min<std::size_t>(dispatch_end,frame->force_ticks.size()));
  const auto table_begin=std::min(first_tick,table_end);
  const std::size_t window=table_end-table_begin;
  slot.table_ticks=std::uint32_t(window);
  bool heavy{},neighbours{},avoids{},surface_follows{},forms{},field_stacks{},field_tests{};
  for(auto tick=table_begin;tick<table_end;++tick) {
    const auto& input=frame->force_ticks[tick];
    heavy=heavy || std::ranges::any_of(input.forces,[](const auto& force) {return force.parameters[0]==5;});
    neighbours=neighbours || (input.coordinates && !input.coordinates->neighbours.empty());
    avoids=avoids || (input.coordinates && !input.coordinates->fields.avoids().empty());
    surface_follows=surface_follows || (input.coordinates && !input.coordinates->fields.surface_follows().empty());
    forms=forms || (input.coordinates && !input.coordinates->fields.forms().empty());
    field_stacks=field_stacks || (input.coordinates && !input.coordinates->fields.programs().empty());
    field_tests=field_tests || (input.coordinates && (std::ranges::any_of(input.coordinates->conditions,
        [](const auto& condition){return condition.field_program!=0;}) ||
        std::ranges::any_of(input.coordinates->kills,[](const auto& kill){return kill.field_program!=0;})));
  }
  heavy=heavy || field_stacks;
  // Repel and Flock add their accelerations to the staged forces' sum.
  heavy=heavy || neighbours;
  // Avoid reads its Trail lookup during the staged integration.
  heavy=heavy || avoids;
  // Follow Surface reads the distance grid pool, bound only to the staged integration.
  heavy=heavy || surface_follows;
  // Form steers in the staged integration only (form.glsl).
  heavy=heavy || forms;
  slot.state->count=std::uint32_t(requested_slots(*frame,slot.state->emitted_ticks));
  // A continuation keeps every slot of its previous state (counts only grow along a history).
  if(slot.previous)slot.state->count=std::max(slot.state->count,slot.previous->count);
  // Channels hold `count` slots each (state_words): the state's slots, not Maximum, so
  // checkpoints of a small population stay small.
  const auto stride=slot.state->count;
  const auto channels=state_words(*frame);
  const auto bytes=VkDeviceSize(std::max(stride,1U))*channels*sizeof(std::uint32_t);
  // Trail histories hold one row per word for the slots this state can use.
  const auto trail_rows=trail_words(*frame);
  const auto trail_bytes=VkDeviceSize(slot.state->count)*trail_rows*sizeof(std::uint32_t);
  // Force influence and Condition lanes (field.comp) follow the 27 force lanes.
  const auto scratch_bytes=heavy?VkDeviceSize(slot.state->count)*(field_stacks?29:27)*sizeof(float):0;
  // Neighbour grid (grid_layout.glsl): hash buckets at least half the slots, sorted by 4-bit
  // digits with one key bit above the bucket bits for the sentinel.
  std::uint32_t grid_bits=7;
  while(grid_bits<23 && (VkDeviceSize(1)<<grid_bits)*2<slot.state->count)grid_bits+=4;
  const auto neighbour_bytes=neighbours?(64+3*VkDeviceSize(slot.state->count)+16*((VkDeviceSize(slot.state->count)+255)/256)+
      2*(VkDeviceSize(1)<<grid_bits)+8*VkDeviceSize(slot.state->count))*sizeof(std::uint32_t):0;
  // Avoid's Trail lookup (avoid_layout.glsl) takes the same buffer once the neighbour kernels
  // are done with it: one node per Trail segment and hash buckets for at least half of them.
  VkDeviceSize avoid_nodes{};
  if(avoids)for(const auto& trail:frame->trails)avoid_nodes+=VkDeviceSize(trail.ring)*slot.state->count;
  std::uint32_t avoid_bits=10;
  while(avoid_bits<22 && (VkDeviceSize(1)<<avoid_bits)*2<avoid_nodes)++avoid_bits;
  const auto avoid_bytes=avoid_nodes?(64+(VkDeviceSize(1)<<avoid_bits)+4*VkDeviceSize(slot.state->count)+avoid_nodes)*sizeof(std::uint32_t):0;
  const auto grid_bytes=std::max(neighbour_bytes,avoid_bytes);
  const auto run_count=std::uint32_t(frame->runs.size());
  const auto fraction_offset=(VkDeviceSize(run_count)+1)*64;
  const auto batch_bytes=fraction_offset+frame->emitters.size()*16; // Four words per emitter (schedule.comp).
  const auto free_bytes=(VkDeviceSize(slot.state->count)+(slot.state->count+255)/256+4)*4;
  // Shape Particles event records (events.comp): header, block prefixes, nine words a record.
  const auto event_bytes=frame->events?(256+(VkDeviceSize(stride)+255)/256+9*VkDeviceSize(stride))*4:0;
  // Evict unpinned history before admission; no waits or particle readbacks.
  evict_history_for(bytes+trail_bytes+scratch_bytes+grid_bytes+batch_bytes+free_bytes+event_bytes);
  // Channels, batches and trails are cleared below; uploads are written in full.
  if(!slot.state->channels.allocate(gpu,bytes,false,budget_,pool_))return false;
  if(trail_bytes && !slot.state->trails.allocate(gpu,trail_bytes,false,budget_,pool_))return false;
  // Offsets, canonical timing/frame metadata, force, collider, speed, kill, turn, follow and
  // neighbour records, two output projections.
  if(window>(UINT32_MAX-41)/41 ||
      (window*41+41)*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
  std::vector<std::uint32_t> table(window*41+1);
  // Follow Path table references, patched once the shared tables follow the records.
  std::vector<std::pair<std::size_t,const core::Particle3DPath*>> path_references;
  // Form target table references, patched once the shared tables follow the records.
  std::vector<std::pair<std::size_t,const core::Particle3DShapeSource*>> form_references;
  // Table words that hold the first word of an Avoid or Follow Surface distance grid in the resident grid pool,
  // filled once the pool is acquired.
  std::vector<std::pair<std::size_t,std::shared_ptr<const core::Particle3DSurfaceGrid>>> surface_references;
  // Each tick's Condition record offsets, for the spawn Conditions of Shape Particles rows.
  std::vector<std::vector<std::uint32_t>> tick_conditions(window);
  std::vector<std::vector<std::uint32_t>> tick_kills(window); // Each Kill record's table offset.
  std::vector<std::vector<SurfaceBake>> tick_bakes(window); // Posable grids each tick bakes first.
  for(std::size_t tick=0;tick<window;++tick) {
    table[tick]=std::uint32_t(table.size());
    const auto& input=frame->force_ticks[table_begin+tick];const auto metadata=window+1+tick*40;
    // Each record's last word names its nearest Condition (one plus its index), patched to
    // the Condition record's offset once the tick's Conditions follow the records.
    std::vector<std::pair<std::size_t,std::uint32_t>> condition_words;
    table[metadata]=std::bit_cast<std::uint32_t>(float(input.start));
    table[metadata+1]=std::bit_cast<std::uint32_t>(float(input.end));
    table[metadata+2]=std::bit_cast<std::uint32_t>(float(input.end-input.start));
    table[metadata+3]=std::uint32_t(input.space);
    const core::Particle3DCoordinateFrame identity;
    const auto& coordinates=input.coordinates?*input.coordinates:identity;
    for(std::size_t word=0;word<12;++word) {
      table[metadata+4+word]=std::bit_cast<std::uint32_t>(float(coordinates.world_from_local.m[word]));
      table[metadata+16+word]=std::bit_cast<std::uint32_t>(float(coordinates.local_from_world.m[word]));
    }
    for(const auto& force:input.forces) {
      // Fixed signal payload followed by length/count and exact sampled spline knots.
      static_assert(offsetof(core::Particle3DForce,condition)==15*sizeof(std::uint32_t));
      static_assert(offsetof(core::Particle3DForce,remap)==108*sizeof(std::uint32_t));
      const auto words=111+force.remap.size()*6+force.group_weights.size();
      if(words>UINT32_MAX-table.size() ||
          (table.size()+words)*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
      const auto start=table.size();table.resize(start+words);
      std::memcpy(table.data()+start,&force,108*sizeof(std::uint32_t));
      table[start+108]=std::uint32_t(words);table[start+109]=std::uint32_t(force.remap.size());
      if(!force.remap.empty())std::memcpy(table.data()+start+110,force.remap.data(),force.remap.size()*sizeof(force.remap.front()));
      const auto group_start=start+110+force.remap.size()*6;
      table[group_start]=std::uint32_t(force.group_weights.size());
      for(std::size_t group=0;group<force.group_weights.size();++group)
        table[group_start+1+group]=std::bit_cast<std::uint32_t>(force.group_weights[group]);
      condition_words.push_back({start+15,force.condition});
    }
    // Collide records (collide.glsl): header, four poses, then population flags.
    table[metadata+28]=std::uint32_t(table.size());
    for(const auto& collider:coordinates.colliders) {
      const auto words=61+collider.populations.size();
      if(words>UINT32_MAX-table.size() ||
          (table.size()+words)*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
      const auto start=table.size();table.resize(start+words);
      const auto f=[](float value){return std::bit_cast<std::uint32_t>(value);};
      std::ranges::copy(std::array<std::uint32_t,12>{std::uint32_t(words),std::uint32_t(collider.shape),std::uint32_t(collider.side),
          std::uint32_t(collider.response),f(collider.bounce),f(collider.friction),f(collider.radius),std::uint32_t(collider.populations.size()),
          f(collider.half_extent[0]),f(collider.half_extent[1]),f(collider.half_extent[2]),0},table.begin()+std::ptrdiff_t(start));
      std::size_t at=start+12;
      for(const auto* pose:{&collider.start_from_world,&collider.end_from_world,&collider.world_from_start,&collider.world_from_end})
        for(float value:*pose)table[at++]=f(value);
      for(float value:collider.populations)table[at++]=f(value);
      condition_words.push_back({at,collider.condition});
    }
    // Speed records (speed.glsl): stride, mode, two values, population count and flags.
    table[metadata+29]=std::uint32_t(table.size());
    for(const auto& speed:coordinates.speeds) {
      const auto words=6+speed.populations.size();
      if(words>UINT32_MAX-table.size() ||
          (table.size()+words)*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
      const auto f=[](float value){return std::bit_cast<std::uint32_t>(value);};
      for(const auto word:{std::uint32_t(words),std::uint32_t(speed.mode),f(speed.first),f(speed.second),std::uint32_t(speed.populations.size())})
        table.push_back(word);
      for(float value:speed.populations)table.push_back(f(value));
      condition_words.push_back({table.size(),speed.condition});table.push_back(0);
    }
    // Kill records (kill.glsl): header, Region's two from-world poses, then population flags.
    table[metadata+30]=std::uint32_t(table.size());
    for(const auto& kill:coordinates.kills) {
      const bool region=kill.mode==core::Particle3DKillMode::region;
      const auto words=13+(region?24:0)+kill.populations.size();
      if(words>UINT32_MAX-table.size() ||
          (table.size()+words)*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
      const auto f=[](float value){return std::bit_cast<std::uint32_t>(value);};
      const auto& shape=kill.region;
      tick_kills[tick].push_back(std::uint32_t(table.size()));
      const bool from_field=kill.mode==core::Particle3DKillMode::field;
      for(const auto word:{std::uint32_t(words),std::uint32_t(kill.mode),f(kill.first),f(kill.second),std::uint32_t(kill.populations.size()),
          from_field?kill.field_bit:std::uint32_t(shape.shape),std::uint32_t(shape.side),f(shape.radius),f(shape.half_extent[0]),f(shape.half_extent[1]),
          f(shape.half_extent[2]),kill.seed})
        table.push_back(word);
      if(region)
        for(const auto* pose:{&shape.start_from_world,&shape.end_from_world})
          for(float value:*pose)table.push_back(f(value));
      for(float value:kill.populations)table.push_back(f(value));
      condition_words.push_back({table.size(),kill.condition});table.push_back(0);
    }
    // Spin and Align records (orient.glsl): stride, role, axis, rate, variation, strength,
    // Spin axis xyz, seed, population count, then population flags.
    table[metadata+31]=std::uint32_t(table.size());
    for(const auto& turn:coordinates.turns) {
      const auto words=12+turn.populations.size();
      if(words>UINT32_MAX-table.size() ||
          (table.size()+words)*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
      const auto f=[](float value){return std::bit_cast<std::uint32_t>(value);};
      const bool spin=turn.role==core::Particle3DRole::spin;
      for(const auto word:{std::uint32_t(words),spin?0U:1U,spin?std::uint32_t(turn.spin_axis):std::uint32_t(turn.align_axis),
          f(turn.rate),f(turn.variation),f(turn.strength),f(turn.axis[0]),f(turn.axis[1]),f(turn.axis[2]),turn.seed,
          std::uint32_t(turn.populations.size())})
        table.push_back(word);
      for(float value:turn.populations)table.push_back(f(value));
      condition_words.push_back({table.size(),turn.condition});table.push_back(0);
    }
    // Follow Path records (follow.glsl): stride, end, speed, strength, tube radius, range, path
    // table offset, population count, three poses, then population flags.
    table[metadata+32]=std::uint32_t(table.size());
    for(const auto& follow:coordinates.follows) {
      const auto words=45+follow.populations.size();
      if(!follow.path || words>UINT32_MAX-table.size() ||
          (table.size()+words)*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
      const auto f=[](float value){return std::bit_cast<std::uint32_t>(value);};
      path_references.push_back({table.size()+6,follow.path.get()});
      for(const auto word:{std::uint32_t(words),std::uint32_t(follow.end),f(follow.speed),f(follow.strength),f(follow.radius),
          f(follow.range),0U,std::uint32_t(follow.populations.size())})
        table.push_back(word);
      for(const auto* pose:{&follow.start_from_world,&follow.world_from_start,&follow.world_from_end})
        for(float value:*pose)table.push_back(f(value));
      for(float value:follow.populations)table.push_back(f(value));
      condition_words.push_back({table.size(),follow.condition});table.push_back(0);
    }
    // Repel and Flock records (grid_layout.glsl): stride, role, mode, neighbours, radius,
    // three values, population count, then population flags.
    table[metadata+33]=std::uint32_t(table.size());
    for(const auto& neighbour:coordinates.neighbours) {
      const auto words=10+neighbour.populations.size();
      if(words>UINT32_MAX-table.size() ||
          (table.size()+words)*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
      const auto f=[](float value){return std::bit_cast<std::uint32_t>(value);};
      for(const auto word:{std::uint32_t(words),neighbour.role==core::Particle3DRole::flock?1U:0U,std::uint32_t(neighbour.mode),
          std::uint32_t(neighbour.neighbours),f(neighbour.radius),f(neighbour.first),f(neighbour.second),f(neighbour.third),
          std::uint32_t(neighbour.populations.size())})
        table.push_back(word);
      for(float value:neighbour.populations)table.push_back(f(value));
      condition_words.push_back({table.size(),neighbour.condition});table.push_back(0);
    }
    // Change Group records (change.glsl): stride, population count, destination population
    // per population (UINT32_MAX: unchanged), then the Condition word.
    table[metadata+34]=std::uint32_t(table.size());
    for(const auto& change:coordinates.changes) {
      const auto words=3+change.targets.size();
      if(words>UINT32_MAX-table.size() ||
          (table.size()+words)*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
      table.insert(table.end(),{std::uint32_t(words),std::uint32_t(change.targets.size())});
      table.insert(table.end(),change.targets.begin(),change.targets.end());
      condition_words.push_back({table.size(),change.condition});table.push_back(0);
    }
    // Grid Flow records (gridflow.glsl): stride, first state channel, Change, Plane, Turn, Snap
    // to Grid, Distance, Time, Variation, Heading Angle, its Variation and Chance, Pitch Angle,
    // its Variation and Chance, Constrain, Cell Size, Seed, the start-from-world and
    // world-from-start poses, population count, population flags, then the Condition word.
    table[metadata+35]=std::uint32_t(table.size());
    for(const auto& grid:coordinates.fields.grid_flows()) {
      const auto words=44+grid.populations.size();
      if(words>UINT32_MAX-table.size() ||
          (table.size()+words)*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
      const auto f=[](float value){return std::bit_cast<std::uint32_t>(value);};
      table.insert(table.end(),{std::uint32_t(words),grid_flow_channel(*frame),std::uint32_t(grid.change),std::uint32_t(grid.plane),
          std::uint32_t(grid.turn),grid.snap?1U:0U,f(grid.distance),f(grid.time),f(grid.variation),f(grid.heading),
          f(grid.heading_variation),f(grid.heading_chance),f(grid.pitch),f(grid.pitch_variation),f(grid.pitch_chance),
          f(grid.constrain),f(grid.cell),grid.seed});
      for(float value:grid.start_from_world)table.push_back(f(value));
      for(float value:grid.world_from_start)table.push_back(f(value));
      table.push_back(std::uint32_t(grid.populations.size()));
      for(float value:grid.populations)table.push_back(f(value));
      condition_words.push_back({table.size(),grid.condition});table.push_back(0);
    }
    // Avoid records (avoid_layout.glsl): stride, state channel, On Detection, If No Direction
    // Is Free, flags (bit 0 Own Trail, bit 1 Avoid Trails), Detection Distance, Variation,
    // Thickness, Turn Angle, Max Tries, Seed, population count, population flags, the avoided
    // objects (avoid_surface.glsl: count, Margin, then per object its grid's first word in the
    // grid pool, its scale and three poses), then the Condition word.
    table[metadata+36]=std::uint32_t(table.size());
    for(const auto& avoid:coordinates.fields.avoids()) {
      const auto words=15+avoid.populations.size()+avoid.surfaces.size()*core::kParticleAvoidSurfaceWords;
      if(words>UINT32_MAX-table.size() ||
          (table.size()+words)*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
      const auto f=[](float value){return std::bit_cast<std::uint32_t>(value);};
      table.insert(table.end(),{std::uint32_t(words),avoid_channel(*frame),std::uint32_t(avoid.response),std::uint32_t(avoid.blocked),
          (avoid.own?1U:0U)|(avoid.trails?2U:0U),f(avoid.distance),f(avoid.variation),f(avoid.thickness),f(avoid.turn_angle),
          avoid.tries,avoid.seed,std::uint32_t(avoid.populations.size())});
      for(float value:avoid.populations)table.push_back(f(value));
      table.push_back(std::uint32_t(avoid.surfaces.size()));
      table.push_back(f(avoid.margin));
      for(const auto& surface:avoid.surfaces) {
        surface_references.push_back({table.size(),surface.grid});
        table.push_back(0);
        table.push_back(f(surface.scale));
        for(const auto* pose:{&surface.start_from_world,&surface.end_from_world,&surface.world_from_start})
          for(float value:*pose)table.push_back(f(value));
      }
      condition_words.push_back({table.size(),avoid.condition});table.push_back(0);
    }
    // Follow Surface records (surface_follow.glsl): stride, flags (bit 0 Follow Surface
    // Movement, bit 1 Separate), Capture Distance, Pull, Pull Variation, Offset, Offset
    // Variation, Friction, Seed, Adhesion, Adhesion Variation, population count, population flags, the followed objects (count, then per object
    // its grid's first word in the grid pool, its scale and the start-from-world,
    // end-from-world and world-from-end poses), then the Condition word.
    table[metadata+37]=std::uint32_t(table.size());
    for(const auto& follow:coordinates.fields.surface_follows()) {
      const auto words=14+follow.populations.size()+follow.surfaces.size()*core::kParticleFollowedSurfaceWords;
      if(words>UINT32_MAX-table.size() ||
          (table.size()+words)*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
      const auto f=[](float value){return std::bit_cast<std::uint32_t>(value);};
      const auto flags=(follow.movement?1U:0U)|(follow.separate?2U:0U);
      table.insert(table.end(),{std::uint32_t(words),flags,f(follow.distance),f(follow.pull),
          f(follow.pull_variation),f(follow.offset),f(follow.offset_variation),f(follow.friction),follow.seed,
          f(follow.adhesion),f(follow.adhesion_variation),std::uint32_t(follow.populations.size())});
      for(float value:follow.populations)table.push_back(f(value));
      table.push_back(std::uint32_t(follow.surfaces.size()));
      for(const auto& surface:follow.surfaces) {
        surface_references.push_back({table.size(),surface.grid});
        table.push_back(0);
        table.push_back(f(surface.scale));
        for(const auto* pose:{&surface.start_from_world,&surface.end_from_world,&surface.world_from_end})
          for(float value:*pose)table.push_back(f(value));
      }
      condition_words.push_back({table.size(),follow.condition});table.push_back(0);
    }
    // Form records (form.glsl): stride, flags (bit 0 Braking, bit 1 Particle Speed, bits 2-3 On
    // Arrival, bit 4 Random, bits 5-7 Operation, bit 8 Align to Normal), the Form state channel,
    // the Form index, Time, Time Variation, Min Speed, Brake Distance, Strength, Tolerance, Offset,
    // Offset Variation, Color Amount, Seed, Align Distance, Align Strength, population count,
    // target count, total weight, total entries; per target its table and pose offsets, its
    // cumulative weight and first entry, entry count, a spare word and the world-from-start and
    // world-from-end poses; then population flags and the Condition word.
    table[metadata+38]=std::uint32_t(table.size());
    for(const auto& form:coordinates.fields.forms()) {
      const auto words=21+form.targets.size()*core::kParticleFormTargetWords+form.populations.size();
      if(form.targets.empty() || words>UINT32_MAX-table.size() ||
          (table.size()+words)*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
      const auto f=[](float value){return std::bit_cast<std::uint32_t>(value);};
      const auto flags=(form.braking?1U:0U)|(form.approach==core::Particle3DFormApproach::speed?2U:0U)|
          (std::uint32_t(form.arrival)<<2)|(form.distribution==core::Particle3DFormDistribution::random?16U:0U)|
          (std::uint32_t(form.operation)<<5)|(form.align?256U:0U);
      float total{};std::uint32_t entries{};
      for(const auto& target:form.targets){total+=target.weight;entries+=target.entries;}
      table.insert(table.end(),{std::uint32_t(words),flags,form_channel(*frame),form.index,f(form.time),f(form.time_variation),
          f(form.min_speed),f(form.brake_distance),f(form.strength),f(form.tolerance),f(form.offset),f(form.offset_variation),
          f(form.color),form.seed,f(form.align_distance),f(form.align_strength),std::uint32_t(form.populations.size()),
          std::uint32_t(form.targets.size()),f(total),entries});
      float weight{};std::uint32_t first{};
      for(const auto& target:form.targets) {
        weight+=target.weight;
        form_references.push_back({table.size(),target.table.get()});
        form_references.push_back({table.size()+1,target.pose.get()});
        table.insert(table.end(),{0U,0U,f(weight),first,target.entries,0U});
        first+=target.entries;
        for(const auto* pose:{&target.world_from_start,&target.world_from_end})
          for(float value:*pose)table.push_back(f(value));
      }
      for(float value:form.populations)table.push_back(f(value));
      condition_words.push_back({table.size(),form.condition});table.push_back(0);
    }
    // Condition records (condition.glsl): stride, property, extract, comparison, combine,
    // bypass, value, value 2, tolerance, chance, seed, start-from-world pose, chain length,
    // then the table offsets of the chain's records, outermost first.
    table[metadata+39]=std::uint32_t(table.size());
    std::vector<std::uint32_t> condition_offsets;condition_offsets.reserve(coordinates.conditions.size());
    for(std::size_t at=table.size();const auto& condition:coordinates.conditions) {
      condition_offsets.push_back(std::uint32_t(at));at+=24+condition.chain.size();
    }
    for(const auto& condition:coordinates.conditions) {
      const auto words=24+condition.chain.size();
      if(words>UINT32_MAX-table.size() ||
          (table.size()+words)*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
      const auto f=[](float value){return std::bit_cast<std::uint32_t>(value);};
      const bool field=condition.property==core::Particle3DConditionProperty::field;
      table.insert(table.end(),{std::uint32_t(words),std::uint32_t(condition.property),field?condition.field_bit:std::uint32_t(condition.extract),
          std::uint32_t(condition.comparison),std::uint32_t(condition.combine),condition.bypass?1U:0U,f(condition.value),
          f(condition.value_2),f(condition.tolerance),f(condition.chance),condition.seed});
      for(float value:condition.start_from_world)table.push_back(f(value));
      table.push_back(std::uint32_t(condition.chain.size()));
      for(const auto index:condition.chain)table.push_back(condition_offsets[index]);
    }
    for(const auto& [at,condition]:condition_words)table[at]=condition?condition_offsets[condition-1]:0U;
    tick_conditions[tick]=std::move(condition_offsets);
    // Posable grids (deforming glTF models) the Avoid and Follow Surface records read: their
    // step's pose words, after every record section so no section's walk reaches them.
    if(!append_surface_bakes(table,coordinates,surface_references,tick_bakes[tick],
        budget_->available(solid::RenderAllocation::staging)/sizeof(std::uint32_t)))return false;
  }
  const auto trail_recording=append_render_records(*frame,table,table_begin,window,budget_->available(solid::RenderAllocation::staging));
  if(!trail_recording)return false;
  // Birth motion only for the runs this submission dispatches.
  const auto row_of=[&](std::uint32_t tick) {
    std::size_t low{},high=frame->runs.size();
    while(low<high) {const auto middle=(low+high)/2;if(frame->runs[middle].tick<tick)low=middle+1;else high=middle;}
    return low;
  };
  const auto rows_begin=row_of(first_tick),rows_end=row_of(dispatch_end);
  std::vector<std::uint32_t> motion_offsets;motion_offsets.reserve(rows_end-rows_begin);
  for(auto r=rows_begin;r<rows_end;++r) {
    const auto& run=frame->runs[r];
    const auto* branching=run.branching();
    if(!run.motion && !branching){motion_offsets.push_back(0);continue;}
    // Even births and branch fans (birth push ids.w bits 13-15 and 19) put eight words before
    // the motion count: Spacing, Jitter, Branch Angle, its variation, Roll, its variation (radians),
    // the Even point count and a spare word. Without motion the count is zero.
    std::size_t words=branching?9:1;
    if(run.motion)for(const auto& segment:run.motion->segments)words+=3+25*segment.operations.size();
    if(words>UINT32_MAX-table.size() ||
        (table.size()+words)*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
    if(branching) {
      for(const float value:{branching->spacing,branching->jitter,branching->angle,branching->angle_variation,branching->roll,
          branching->roll_variation})table.push_back(std::bit_cast<std::uint32_t>(value));
      table.push_back(branching->points);table.push_back(0);
    }
    motion_offsets.push_back(std::uint32_t(table.size()));table.push_back(run.motion?std::uint32_t(run.motion->segments.size()):0U);
    if(run.motion)for(const auto& segment:run.motion->segments) {
      table.push_back(std::bit_cast<std::uint32_t>(float(segment.start)));
      table.push_back(std::bit_cast<std::uint32_t>(float(segment.end)));
      table.push_back(std::uint32_t(segment.operations.size()));
      for(const auto& operation:segment.operations) {
        table.push_back(operation.kind);
        for(double value:operation.first)table.push_back(std::bit_cast<std::uint32_t>(float(value)));
        for(double value:operation.last)table.push_back(std::bit_cast<std::uint32_t>(float(value)));
      }
    }
  }
  // Shape-, Image- and Object-mode birth tables and Object poses, once per distinct table of
  // the dispatched runs.
  std::vector<std::uint32_t> source_offsets,pose_offsets;source_offsets.reserve(rows_end-rows_begin);pose_offsets.reserve(rows_end-rows_begin);
  std::vector<std::pair<const core::Particle3DShapeSource*,std::uint32_t>> written;
  // Inherit Color textures (binding 12) stay resident; tables name them by their first word.
  std::vector<std::shared_ptr<const core::Particle3DTexels>> textures;
  for(auto r=rows_begin;r<rows_end;++r)if(const auto& source=frame->runs[r].source)
    for(const auto& texels:source->textures)if(std::ranges::find(textures,texels)==textures.end())textures.push_back(texels);
  // Form targets read their models' base colour textures too (form.glsl).
  for(const auto& [word,target]:form_references)if(target)
    for(const auto& texels:target->textures)if(std::ranges::find(textures,texels)==textures.end())textures.push_back(texels);
  slot.texels.reset();slot.texel_staging.reset();
  // Emit From Splats binds the capture's static records where textures go (binding 12), so a
  // system with it draws glTF Inherit Color untextured (gaussian-splats.md 10, item 12).
  if(frame->splat_births)textures.clear();
  if(!textures.empty() && !(slot.texels=texels_.acquire(gpu,budget_,textures,slot.command,slot.texel_staging)))return false;
  const auto write_table=[&](const core::Particle3DShapeSource* source,std::vector<std::uint32_t>& offsets) {
    if(!source){offsets.push_back(0);return true;}
    const auto found=std::ranges::find_if(written,[&](const auto& entry){return entry.first==source;});
    if(found!=written.end()){offsets.push_back(found->second);return true;}
    if(source->words.size()>UINT32_MAX-table.size() ||
        (table.size()+source->words.size())*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
    const auto start=table.size();
    written.push_back({source,std::uint32_t(start)});offsets.push_back(std::uint32_t(start));
    table.insert(table.end(),source->words.begin(),source->words.end());
    for(const auto& [word,texture]:source->texture_words) {
      const auto first=frame->splat_births?std::optional<std::uint32_t>(UINT32_MAX):
          slot.texels?slot.texels->first_word(source->textures.at(texture).get()):std::nullopt;
      if(!first || word>=source->words.size())return false;
      table[start+word]=*first;
    }
    return true;
  };
  for(auto r=rows_begin;r<rows_end;++r)
    if(!write_table(frame->runs[r].source.get(),source_offsets) || !write_table(frame->runs[r].pose().get(),pose_offsets))return false;
  // Form target tables and poses share the written Shape tables (a missing pose stays 0).
  for(std::vector<std::uint32_t> form_offsets;const auto& [word,target]:form_references) {
    if(!write_table(target,form_offsets))return false;
    table[word]=form_offsets.back();
  }
  // Shape Particles Source flags (events.comp): population count, then one flag each.
  std::vector<std::uint32_t> mask_offsets;mask_offsets.reserve(rows_end-rows_begin);
  std::vector<std::pair<const std::vector<std::uint32_t>*,std::uint32_t>> masks;
  for(auto r=rows_begin;r<rows_end;++r) {
    const auto* sources=frame->runs[r].events()?&frame->runs[r].events()->sources:nullptr;
    if(!sources){mask_offsets.push_back(0);continue;}
    const auto found=std::ranges::find_if(masks,[&](const auto& entry){return entry.first==sources;});
    if(found!=masks.end()){mask_offsets.push_back(found->second);continue;}
    if(sources->size()+1>UINT32_MAX-table.size() ||
        (table.size()+sources->size()+1)*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
    masks.push_back({sources,std::uint32_t(table.size())});mask_offsets.push_back(std::uint32_t(table.size()));
    table.push_back(std::uint32_t(sources->size()));table.insert(table.end(),sources->begin(),sources->end());
  }
  // Follow Path tables, once per distinct table of the dispatched ticks.
  std::vector<std::pair<const core::Particle3DPath*,std::uint32_t>> paths;
  for(const auto& [word,path]:path_references) {
    auto found=std::ranges::find_if(paths,[&](const auto& entry){return entry.first==path;});
    if(found==paths.end()) {
      if(path->words.size()>UINT32_MAX-table.size() ||
          (table.size()+path->words.size())*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
      paths.push_back({path,std::uint32_t(table.size())});found=paths.end()-1;
      table.insert(table.end(),path->words.begin(),path->words.end());
    }
    table[word]=found->second;
  }
  // Avoid and Follow Surface distance grids (binding 13) stay resident; the records name them by their first word.
  std::vector<std::shared_ptr<const core::Particle3DSurfaceGrid>> grids;
  for(const auto& [word,grid]:surface_references)
    if(std::ranges::find(grids,grid)==grids.end())grids.push_back(grid);
  slot.surfaces.reset();slot.surface_staging.reset();
  if(!grids.empty() && !(slot.surfaces=surfaces_.acquire(gpu,budget_,grids,slot.command,slot.surface_staging)))return false;
  for(const auto& [word,grid]:surface_references) {
    const auto first=slot.surfaces->first_word(grid.get());
    if(!first)return false;
    table[word]=*first;
  }
  // Field programs (field.comp), once per distinct program of the dispatched ticks.
  std::unordered_map<const std::vector<std::uint32_t>*,std::uint32_t> field_offsets;
  for(auto tick=table_begin;tick<table_end;++tick) {
    const auto& coordinates=frame->force_ticks[tick].coordinates;
    if(!coordinates)continue;
    for(const auto& program:coordinates->fields.programs()) {
      if(field_offsets.contains(program.words.get()))continue;
      if(program.words->size()>UINT32_MAX-table.size() ||
          (table.size()+program.words->size())*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
      // Path Field tables share the Follow Path list: one copy per distinct table.
      std::vector<std::uint32_t> path_offsets;
      for(const auto& [word,path]:program.paths) {
        auto found=std::ranges::find_if(paths,[&,table_of=path.get()](const auto& entry){return entry.first==table_of;});
        if(found==paths.end()) {
          if(path->words.size()>UINT32_MAX-table.size() ||
              (table.size()+path->words.size())*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
          paths.push_back({path.get(),std::uint32_t(table.size())});found=paths.end()-1;
          table.insert(table.end(),path->words.begin(),path->words.end());
        }
        path_offsets.push_back(found->second);
      }
      if((table.size()+program.words->size())*sizeof(std::uint32_t)>budget_->available(solid::RenderAllocation::staging))return false;
      const auto program_at=std::uint32_t(table.size());
      field_offsets.emplace(program.words.get(),program_at);
      table.insert(table.end(),program.words->begin(),program.words->end());
      for(std::size_t index=0;index<program.paths.size();++index)
        table[program_at+program.paths[index].first]=path_offsets[index];
    }
  }
  slot.forces=std::make_unique<Buffer>();
  if(!slot.forces->allocate(gpu,table.size()*sizeof(std::uint32_t),true,budget_,pool_) ||
      !slot.forces->write(table.data(),table.size()*sizeof(std::uint32_t)))return false;
  if(heavy) {
    // Six curl partials, four scalar samples each, plus xyz acceleration. Reused
    // for every force/tick; independent of force count and retained history.
    slot.scratch=std::make_unique<Buffer>();
    if(!slot.scratch->allocate(gpu,scratch_bytes,false,budget_,pool_,slot.command))return false;
  }
  if(grid_bytes) {
    slot.grid=std::make_unique<Buffer>();
    if(!slot.grid->allocate(gpu,grid_bytes,false,budget_,pool_,slot.command))return false;
  }
  if(VkDeviceSize(run_count)*32>budget_->available(solid::RenderAllocation::staging))return false;
  // Word 6 of a Shape Particles row is its consumer index in its tick plus one (schedule.comp).
  std::vector<std::array<std::uint32_t,8>> birth_inputs;birth_inputs.reserve(frame->runs.size());
  std::uint32_t consumer{},consumer_tick{};
  for(const auto& run:frame->runs) {
    if(run.tick!=consumer_tick){consumer=0;consumer_tick=run.tick;}
    birth_inputs.push_back({run.increment[0],run.increment[1],run.increment[2],run.emitter,
        std::bit_cast<std::uint32_t>(float(run.start)),std::bit_cast<std::uint32_t>(float(run.interval)),run.events()?++consumer:0U,
        run.branching()?run.branching()->branches:1U}); // Particles per birth (schedule.comp).
  }
  slot.birth_inputs=std::make_unique<Buffer>();slot.free_slots=std::make_unique<Buffer>();
  slot.events.reset();
  if(event_bytes) {
    slot.events=std::make_unique<Buffer>();
    if(!slot.events->allocate(gpu,event_bytes,false,budget_,pool_))return false;
  }
  if(!slot.birth_inputs->allocate(gpu,birth_inputs.size()*sizeof(birth_inputs.front()),true,budget_,pool_) ||
      (!birth_inputs.empty() && !slot.birth_inputs->write(birth_inputs.data(),birth_inputs.size()*sizeof(birth_inputs.front()))) ||
      !slot.state->batches.allocate(gpu,batch_bytes,false,budget_,pool_) ||
      !slot.free_slots->allocate(gpu,free_bytes,false,budget_,pool_,slot.command))return false;
  VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,14};
  VkDescriptorPoolCreateInfo pool{};pool.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  pool.maxSets=1;pool.poolSizeCount=1;pool.pPoolSizes=&size;
  if(!slot.descriptors && vkCreateDescriptorPool(gpu.device,&pool,nullptr,&slot.descriptors)!=VK_SUCCESS)return false;
  VkDescriptorSetAllocateInfo allocation{};allocation.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  allocation.descriptorPool=slot.descriptors;allocation.descriptorSetCount=1;allocation.pSetLayouts=&bindings;
  if(vkAllocateDescriptorSets(gpu.device,&allocation,&slot.set)!=VK_SUCCESS)return false;
  const auto& input_channels=slot.previous?slot.previous->channels:slot.state->channels;
  const auto& scratch=slot.scratch?*slot.scratch:slot.state->channels;
  // Without Trails binding 9 holds the channels, without Repel or Flock binding 10, without
  // Shape Particles binding 11, without Inherit Color textures binding 12, without avoided
  // objects binding 13; no kernel reads them then. Binding 8 belongs to the depth sort recorded
  // after this.
  const auto& trails=trail_rows?slot.state->trails:slot.state->channels;
  const auto& grid=slot.grid?*slot.grid:slot.state->channels;
  const auto& events=slot.events?*slot.events:slot.state->channels;
  const auto& texels=slot.splat_capture?slot.splat_capture->channels:slot.texels?*slot.texels->buffer:slot.state->channels;
  const auto& surfaces=slot.surfaces?*slot.surfaces->buffer:slot.state->channels;
  const std::array<VkDescriptorBufferInfo,13> buffers{{
      {input_channels.buffer,0,input_channels.size},{slot.state->channels.buffer,0,slot.state->channels.size},
      {slot.forces->buffer,0,slot.forces->size},{scratch.buffer,0,scratch.size},
      {slot.state->channels.buffer,0,slot.state->channels.size},
      {slot.birth_inputs->buffer,0,slot.birth_inputs->size},{slot.free_slots->buffer,0,slot.free_slots->size},
      {slot.state->batches.buffer,0,slot.state->batches.size},{trails.buffer,0,trails.size},{grid.buffer,0,grid.size},
      {events.buffer,0,events.size},{texels.buffer,0,texels.size},{surfaces.buffer,0,surfaces.size}}};
  std::array<VkWriteDescriptorSet,13> writes{};
  for(std::uint32_t i=0;i<writes.size();++i) {
    auto& write=writes[i];write.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet=slot.set;write.dstBinding=i<8?i:i+1;write.descriptorCount=1;
    write.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;write.pBufferInfo=&buffers[i];
  }
  vkUpdateDescriptorSets(gpu.device,std::uint32_t(writes.size()),writes.data(),0,nullptr);
  if(slot.timing) {
    vkCmdResetQueryPool(slot.command,slot.timing,0,3);
    vkCmdWriteTimestamp(slot.command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,slot.timing,0);
  }
  VkMemoryBarrier memory{};memory.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  memory.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT|VK_ACCESS_TRANSFER_WRITE_BIT;
  memory.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT|VK_ACCESS_INDIRECT_COMMAND_READ_BIT|VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT;
  const auto barrier=[&] {
    vkCmdPipelineBarrier(slot.command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&memory,0,nullptr,0,nullptr);
  };
  vkCmdFillBuffer(slot.command,slot.state->channels.buffer,0,slot.state->channels.size,0);
  vkCmdFillBuffer(slot.command,slot.state->batches.buffer,0,slot.state->batches.size,0);
  if(trail_rows)vkCmdFillBuffer(slot.command,slot.state->trails.buffer,0,slot.state->trails.size,0);
  if(slot.previous) {
    barrier();
    std::array<VkBufferCopy,kMaximumStateWords> regions{};
    const auto copied=VkDeviceSize(std::min(slot.previous->count,stride))*4;
    for(std::uint32_t channel=0;channel<channels;++channel)
      regions[channel]={VkDeviceSize(channel)*slot.previous->count*4,VkDeviceSize(channel)*stride*4,copied};
    if(copied)vkCmdCopyBuffer(slot.command,slot.previous->channels.buffer,slot.state->channels.buffer,channels,regions.data());
    // Trail rows keep their slots; compatible histories share the layout (compatible_history).
    if(trail_rows && slot.previous->trails.buffer) {
      const auto old_count=VkDeviceSize(slot.previous->trails.size/4/trail_rows),new_count=VkDeviceSize(slot.state->count);
      std::vector<VkBufferCopy> rows;rows.reserve(trail_rows);
      for(VkDeviceSize row=0;row<trail_rows;row+=1) {
        // Sample rows hold four words per slot.
        const bool sample=row>0 && trail_sample_row(*frame,std::uint32_t(row));
        const VkDeviceSize words=sample?4:1;
        rows.push_back({row*old_count*4,row*new_count*4,std::min(old_count,new_count)*4*words});
        if(sample)row+=3;
      }
      if(old_count && new_count)vkCmdCopyBuffer(slot.command,slot.previous->trails.buffer,slot.state->trails.buffer,
          std::uint32_t(rows.size()),rows.data());
    }
    const VkDeviceSize old_fraction_offset=(slot.previous->frame->runs.size()+1)*64;
    const VkBufferCopy copy{0,0,std::min(old_fraction_offset,fraction_offset)};
    vkCmdCopyBuffer(slot.command,slot.previous->batches.buffer,slot.state->batches.buffer,1,&copy);
    if(!frame->emitters.empty()) {
      const VkBufferCopy fractions{old_fraction_offset,fraction_offset,frame->emitters.size()*16};
      vkCmdCopyBuffer(slot.command,slot.previous->batches.buffer,slot.state->batches.buffer,1,&fractions);
    }
  }
  barrier();
  vkCmdBindDescriptorSets(slot.command,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&slot.set,0,nullptr);
  const auto push=[&](VkPipeline pipeline,const SimulationPush& p) {
    vkCmdBindPipeline(slot.command,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);
    vkCmdPushConstants(slot.command,layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(p),&p);
  };
  const bool any_local_space=std::ranges::any_of(frame->force_ticks,[](const core::Particle3DForceTick& input) {
    return input.space!=core::Particle3DSpace::world;
  });
  auto row=std::uint32_t(rows_begin);
  // The step each posable grid holds, so a model holding still is not baked again.
  std::vector<std::pair<const core::Particle3DSurfaceGrid*,const core::Particle3DSurfacePose*>> baked;
  for(auto tick=first_tick;tick<dispatch_end;++tick) {
    const auto first_row=row;while(row<run_count && frame->runs[row].tick==tick)++row;
    if(!slot.previous || tick>=slot.previous->emitted_ticks) {
      // Shape Particles: record the previous step's spawns before the scheduler frees its
      // dead slots (events.comp); each Particles row of this tick is one consumer.
      for(auto r=first_row;r<row;++r) {
        const auto& run=frame->runs[r];if(!run.events())continue;
        const auto& births=*run.events();const auto& conditions=tick_conditions[tick-table_begin];
        SimulationPush e;e.ticks={tick-table_begin,0,stride,slot.table_ticks};
        e.emission={float(frame->force_ticks[tick].start),float(frame->force_ticks[tick?tick-1:tick].start),births.rate,births.burst_interval};
        e.ids={std::uint32_t(births.emission),std::uint32_t(births.burst_count),birth_inputs[r][6]-1,0};
        e.slots={mask_offsets[r-rows_begin],tick,preview_threshold,
            births.condition && births.condition<=conditions.size()?conditions[births.condition-1]:0U};
        e.capacity={births.edge,std::bit_cast<std::uint32_t>(births.start),std::bit_cast<std::uint32_t>(births.end),0};
        // Even: one spawn every Spacing of travel (emission.z), moved by up to Jitter (emission.w);
        // capacity.w names the travel channel, ticks.y seeds the offsets.
        if(const auto* branching=run.branching(); branching && branching->even && frame->travel) {
          e.emission[2]=branching->spacing;e.emission[3]=branching->jitter;
          e.capacity[3]=travel_channel(*frame);e.ticks[1]=run.seed;
        }
        for(std::uint32_t pass=0;pass<3;++pass) {
          e.ids[3]=pass;push(events_pipeline,e);
          if(pass==1)vkCmdDispatch(slot.command,1,1,1);
          else vkCmdDispatchIndirect(slot.command,slot.state->batches.buffer,16);
          barrier();
        }
      }
      // Admission stops at the state's slots too (their trails, scratch and free lists).
      SimulationPush p;p.slots={first_row,row,4,std::min(slot.state->count,
          tick<frame->force_ticks.size()?std::min(frame->force_ticks[tick].maximum,frame->capacity):frame->capacity)};
      p.capacity[0]=std::uint32_t(fraction_offset/4);
      p.ids[0]=trail_rows?slot.state->count:0; // A dead particle's slot waits for its trail (schedule.comp).
      p.ticks[2]=stride;p.emission[0]=float(tick<frame->force_ticks.size()?frame->force_ticks[tick].start:frame->simulation_start);
      push(schedule,p);vkCmdDispatch(slot.command,1,1,1);barrier();
      for(std::uint32_t pass=0;pass<4;++pass) {
        p.slots[2]=pass;push(schedule,p);
        if(pass==1 || pass==3)vkCmdDispatch(slot.command,1,1,1);
        else vkCmdDispatchIndirect(slot.command,slot.state->batches.buffer,16);
        barrier();
      }
      for(auto r=first_row;r<row;++r) {
        const auto& run=frame->runs[r];SimulationPush birth;const auto& m=run.artboard_from_emitter.m;
        for(unsigned i=0;i<4;++i) {birth.x[i]=float(m[i]);birth.y[i]=float(m[4+i]);birth.z[i]=float(m[8+i]);}
        birth.x[3]=float(m[3]-frame->origin.x);birth.y[3]=float(m[7]-frame->origin.y);birth.z[3]=float(m[11]-frame->origin.z);
        birth.emission={float(run.start),float(run.interval),float(run.lifetime),float(run.speed)};
        // Shape in the low byte, Emit From above it, bit 9 for an oriented state, bit 10 for
        // event channels (bit 11 with Inherit Color: the parent's or the Image cell's), Branches - 1 in
        // bits 13-15, Direction in bits 16-18, Even at bit 19 (the motion block's parameters), the first
        // Form channel from bit 24 (cleared for each birth); Box passes Depth
        // where round shapes pass Radius. Rotation Variation replaces the unused second tick.
        birth.ids={run.group,std::bit_cast<std::uint32_t>(float(run.height)),run.seed,
            std::uint32_t(run.shape)|std::uint32_t(run.emit_from)<<8|(frame->oriented?1U<<9:0U)|(frame->events?1U<<10:0U)|
            ((run.events() && run.events()->inherit_color) || run.inherit_color?1U<<11:0U)|(frame->splat_births?1U<<12:0U)|
            std::uint32_t(run.direction)<<16|form_channel(*frame)<<24|
            (run.branching()?(run.branching()->branches-1)<<13|(run.branching()->even?1U<<19:0U):0U)};
        birth.ticks={tick+1,std::bit_cast<std::uint32_t>(run.rotation_variation),stride,slot.table_ticks};
        birth.slots={std::bit_cast<std::uint32_t>(float(run.spread)),std::bit_cast<std::uint32_t>(float(run.speed_variation)),
            std::bit_cast<std::uint32_t>(float(run.lifetime_variation)),std::bit_cast<std::uint32_t>(float(run.inherit_velocity))};
        // Shape, Image and Object modes pass their birth table offset where the analytic shapes
        // pass a size (Object its pose offset in place of Width), Shape Particles its consumer index.
        const bool tabled=run.shape==core::Particle3DEmitterShape::shape || run.shape==core::Particle3DEmitterShape::image ||
            run.shape==core::Particle3DEmitterShape::object;
        birth.capacity={tabled?source_offsets[r-rows_begin]:
            run.events()?birth_inputs[r][6]-1:
            std::bit_cast<std::uint32_t>(float(run.shape==core::Particle3DEmitterShape::box?run.depth:run.radius)),
            run.shape==core::Particle3DEmitterShape::object?pose_offsets[r-rows_begin]:std::bit_cast<std::uint32_t>(float(run.width)),
            motion_offsets[r-rows_begin],r};
        push(compute,birth);vkCmdDispatchIndirect(slot.command,slot.state->batches.buffer,(VkDeviceSize(r)*16+16+9)*4);
      }
      barrier();
    }
    if(tick>=slot.state->tick)continue;
    // Bits 8-15: the Avoid state channel (avoid.glsl), bits 16-23 the first travel channel
    // (events.comp), or zero.
    const auto base_flags=(frame->oriented?1U:0U)|(field_tests?4U:0U)|(avoid_channel(*frame)<<8)|(travel_channel(*frame)<<16);
    SimulationPush p;p.capacity[1]=preview_threshold;p.slots[2]=slot.state->count;p.ids[3]=base_flags;
    p.slots[0]=frame->events?tick+1:0; // Death mark stamp (events.comp).
    p.ticks={tick-table_begin,tick-table_begin+1,stride,slot.table_ticks};
    const auto stage=[&](VkPipeline pipeline,std::uint32_t lanes=1) {
      push(pipeline,p);
      vkCmdDispatchIndirect(slot.command,slot.state->batches.buffer,lanes==24?52:lanes==6?40:16);
      barrier();
    };
    // Record trail positions after the step; trails.comp reads the step's end state.
    const auto record_trails=[&] {
      if(!trail_rows)return;
      SimulationPush trail=p;trail.ids={trail_recording,slot.state->count,grid_flow_channel(*frame),0};
      push(trails_pipeline,trail);vkCmdDispatchIndirect(slot.command,slot.state->batches.buffer,16);barrier();
    };
    if(!heavy) {p.capacity[3]=UINT32_MAX;stage(compute);record_trails();continue;}
    // The first Force resets each particle's sum, so only a tick without Forces clears it, and
    // particles change frame only in a history that uses Local space.
    if(frame->force_ticks[tick].forces.empty()){p.capacity[3]=2;stage(forces);}
    if(any_local_space){p.capacity[3]=3;stage(forces);}
    p.capacity[3]=0;
    const auto& step=frame->force_ticks[tick].coordinates;
    const auto program_offset=[&](std::uint32_t program) {
      return field_offsets.at(step->fields.programs()[program-1].words.get());
    };
    // Field Conditions first, at the same step-start state the Forces and operators read.
    if(step)for(std::size_t index=0;index<step->conditions.size();++index) {
      const auto& condition=step->conditions[index];
      if(!condition.field_program)continue;
      p.ids[0]=program_offset(condition.field_program);
      p.ids[1]=tick_conditions[tick-table_begin][index];
      p.ids[2]=condition.field_bit;
      stage(fields_pipeline);
    }
    // Kill Fields draw each particle's death into the same lane (ids.w bit 3).
    if(step)for(std::size_t index=0;index<step->kills.size();++index) {
      const auto& kill=step->kills[index];
      if(!kill.field_program)continue;
      p.ids[0]=program_offset(kill.field_program);
      p.ids[1]=tick_kills[tick-table_begin][index];
      p.ids[2]=kill.field_bit;
      p.ids[3]=base_flags|8U;
      stage(fields_pipeline);
    }
    p.ids[0]=0;p.ids[1]=0;p.ids[2]=0;p.ids[3]=base_flags;
    std::size_t force_index=0;
    std::uint32_t influence_program=0; // What lane 27 holds; consecutive Forces may share it.
    for(auto offset=table[tick-table_begin];offset<table[window+1+(tick-table_begin)*40+28];offset+=table[offset+108],++force_index) {
      p.capacity[2]=offset;
      if(std::bit_cast<float>(table[offset+4])==5)
        stage(noise,std::bit_cast<float>(table[offset+26])!=0?24:6);
      const auto program=step && force_index<step->fields.force_programs().size()?step->fields.force_programs()[force_index]:0U;
      if(program && program!=influence_program) {
        p.ids[0]=program_offset(program);
        stage(fields_pipeline);
        p.ids[0]=0;
        influence_program=program;
      }
      p.ids[3]=base_flags|(program?2U:0U);
      stage(forces);
      p.ids[3]=base_flags;
    }
    if(const auto& input=frame->force_ticks[tick];input.coordinates && !input.coordinates->neighbours.empty()) {
      // Repel and Flock: rebuild the neighbour grid from the step start (grid.comp), then add
      // their accelerations (neighbours.comp). Empty buckets read [0, 0); the keys, lists
      // and histograms are rewritten every tick.
      const auto starts=(64+3*VkDeviceSize(slot.state->count)+16*((VkDeviceSize(slot.state->count)+255)/256))*4;
      vkCmdFillBuffer(slot.command,slot.grid->buffer,starts,2*(VkDeviceSize(1)<<grid_bits)*4,0);barrier();
      SimulationPush grid=p;const auto digits=(grid_bits+1)/4;grid.ids={digits,grid_bits,0,base_flags};
      const auto grid_stage=[&](std::uint32_t mode) {
        grid.capacity[3]=mode;push(grid_pipeline,grid);
        if(mode==2)vkCmdDispatch(slot.command,16,1,1); // One workgroup per digit value.
        else vkCmdDispatchIndirect(slot.command,slot.state->batches.buffer,16);
        barrier();
      };
      grid_stage(0);
      for(std::uint32_t digit=0;digit<digits;++digit) {grid.ids[2]=digit;grid_stage(1);grid_stage(2);grid_stage(3);}
      grid_stage(4);
      push(neighbours_pipeline,grid);vkCmdDispatchIndirect(slot.command,slot.state->batches.buffer,16);barrier();
    }
    if(const auto& input=frame->force_ticks[tick];avoid_nodes && input.coordinates &&
        std::ranges::any_of(input.coordinates->fields.avoids(),&core::Particle3DAvoid::trails)) {
      // Avoid: rebuild the Trail lookup from the step start (avoidgrid.comp); integration
      // reads it (avoid.glsl). Empty buckets read zero; nodes are rewritten as they are linked.
      vkCmdFillBuffer(slot.command,slot.grid->buffer,0,(64+(VkDeviceSize(1)<<avoid_bits))*4,0);barrier();
      SimulationPush lookup=p;lookup.ids={trail_recording,avoid_bits,0,base_flags};
      for(std::uint32_t mode=0;mode<2;++mode) {
        lookup.capacity[3]=mode;push(avoid_pipeline,lookup);
        vkCmdDispatchIndirect(slot.command,slot.state->batches.buffer,16);barrier();
      }
      p.ids[0]=trail_recording;p.ids[1]=avoid_bits;
    }
    // Posable grids at the step start (surfacebake.comp), then the integration that reads them.
    if(tick>=table_begin && tick<table_end && !record_surface_bakes(slot.command,surface_bake_pipeline,p,
        tick_bakes[tick-table_begin],baked,push,barrier))return false;
    p.capacity[3]=1;stage(forces);record_trails();
  }
  memory.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
  vkCmdPipelineBarrier(slot.command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,
      VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,0,1,&memory,0,nullptr,0,nullptr);
  if(slot.timing)vkCmdWriteTimestamp(slot.command,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,slot.timing,1);
  return true;
}
}
