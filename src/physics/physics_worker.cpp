#include "vecto/core/physics_worker.hpp"
#include <algorithm>
#include <atomic>
#include <iterator>
#include "vecto/core/playback_cache.hpp"
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>
#include <stdexcept>

namespace vecto::core {
namespace {
std::size_t frame_bytes(const PhysicsFrame&);
bool same_birth_appearance(const std::vector<PhysicsDefinition>& a,const std::vector<PhysicsDefinition>& b) {
  for(std::size_t world=0;world<a.size();++world)
    for(std::size_t system=0;system<a[world].particles.size();++system) {
      const auto& x=a[world].particles[system].birth_appearance_key;
      const auto& y=b[world].particles[system].birth_appearance_key;
      if(x!=y&&(!x||!y||*x!=*y))return false;
    }
  return true;
}
PhysicsFrame sample_worlds(PhysicsSimulation& simulation, const std::shared_ptr<const std::vector<PhysicsDefinition>>& definitions,
    double time, std::stop_token stop, std::stop_token seek, std::string& failure,std::size_t reserved=0) {
  PhysicsFrame evaluated;
  evaluated.frame=time;
  try {
    const auto capacity=kPhysicsSessionBudgetBytes-16*1024*1024;
    if(reserved>=capacity)throw std::runtime_error("Physics publication exceeds the shared 2 GiB session budget");
    const auto budget=capacity-reserved;
    if (definitions) for (const auto& definition : *definitions) {
      auto value = simulation.sample(definition, time, stop, seek,budget);
      if (value.cancelled) { evaluated={};evaluated.frame=time;evaluated.cancelled=true;break; }
      evaluated.poses.insert(evaluated.poses.end(), value.poses.begin(), value.poses.end());
      evaluated.motors.insert(evaluated.motors.end(),value.motors.begin(),value.motors.end());
      evaluated.constraints.insert(evaluated.constraints.end(),value.constraints.begin(),value.constraints.end());
      evaluated.fluids.insert(evaluated.fluids.end(),std::make_move_iterator(value.fluids.begin()),std::make_move_iterator(value.fluids.end()));
      evaluated.particles.insert(evaluated.particles.end(),std::make_move_iterator(value.particles.begin()),std::make_move_iterator(value.particles.end()));
      evaluated.fractures.insert(evaluated.fractures.end(),std::make_move_iterator(value.fractures.begin()),std::make_move_iterator(value.fractures.end()));
      if(!value.warning.empty()) {if(!evaluated.warning.empty())evaluated.warning+='\n';evaluated.warning+=value.warning;}
      evaluated.replay_ticks += value.replay_ticks; evaluated.sampling_ms += value.sampling_ms;
      evaluated.world_rebuilds += value.world_rebuilds; evaluated.cache_hits += value.cache_hits;
      evaluated.soft_parallel_material_sweeps += value.soft_parallel_material_sweeps;
      evaluated.soft_motion_substeps += value.soft_motion_substeps;
      evaluated.soft_contact_refinement_ticks += value.soft_contact_refinement_ticks;
      evaluated.retained_bytes = std::max(evaluated.retained_bytes,value.retained_bytes); // simulation reports all retained worlds
      evaluated.fluid_substeps+=value.fluid_substeps;
      evaluated.fluid_pressure_iterations+=value.fluid_pressure_iterations;
      evaluated.fluid_pressure_residual=std::max(evaluated.fluid_pressure_residual,value.fluid_pressure_residual);
      evaluated.fluid_scratch_bytes=std::max(evaluated.fluid_scratch_bytes,value.fluid_scratch_bytes);
      evaluated.fluid_linear_response_error=std::max(evaluated.fluid_linear_response_error,value.fluid_linear_response_error);
      evaluated.fluid_angular_response_error=std::max(evaluated.fluid_angular_response_error,value.fluid_angular_response_error);
      evaluated.fluid_pose_error=std::max(evaluated.fluid_pose_error,value.fluid_pose_error);
    }
    if(!evaluated.cancelled&&evaluated.retained_bytes+2*frame_bytes(evaluated)>budget)
      throw std::runtime_error("Physics publication exceeds the shared 2 GiB session budget");
  } catch (const std::exception& exception) {
    failure=exception.what();simulation.reset();evaluated={};evaluated.frame=time;
  }
  return evaluated;
}
}
namespace {
std::size_t frame_bytes(const PhysicsFrame& frame) {
  std::size_t bytes=sizeof(frame)+frame.warning.capacity()+frame.poses.capacity()*sizeof(PhysicsPose)+
      frame.motors.capacity()*sizeof(PhysicsMotorState)+frame.constraints.capacity()*sizeof(PhysicsConstraintState);
  for(const auto& fluid:frame.fluids) {
    bytes+=sizeof(fluid)+fluid.particles.capacity()*sizeof(PhysicsFluidParticle)+fluid.solids.capacity()*sizeof(PhysicsFluidSolid);
    for(const auto& solid:fluid.solids)bytes+=solid.vertices.capacity()*sizeof(Point);
  }
  for(const auto& particles:frame.particles)bytes+=particles.retained_bytes;
  // Fragment shapes are shared with the simulation's retained ticks; only the per-frame lists are new.
  for(const auto& fracture:frame.fractures)
    bytes+=sizeof(fracture)+fracture.shapes.capacity()*sizeof(fracture.shapes.front())+fracture.matrices.capacity()*sizeof(AffineTransform);
  return bytes;
}
// Published results for the current worlds, so scrubbing and replaying already
// simulated frames never waits on the solver's forward progress.
constexpr std::size_t kCompletedFrameBudgetBytes=512ULL*1024*1024;
using CompletedFrame=std::shared_ptr<const PhysicsFrame>;
struct CompletedFrames {
  std::map<double,std::pair<CompletedFrame,std::size_t>> frames;
  std::size_t bytes{};
  void clear(std::vector<CompletedFrame>& retired) {
    retired.reserve(retired.size()+frames.size());
    for(auto& [frame,value]:frames)retired.push_back(std::move(value.first));
    frames.clear();bytes=0;
  }
  // Returns false when the budget dropped this frame or another frame ahead of
  // the focus. Look-ahead must then stop: the solver has already moved past the
  // dropped frame, so requesting it later would replay from the first tick.
  bool insert(double frame,CompletedFrame value,std::size_t size,double focus,std::vector<CompletedFrame>& retired) {
    // Solver history, live/native particles, publication copies and completed
    // frames share the session cap. The old independent 64 MiB result allowance
    // could otherwise double the advertised physics budget for large populations.
    const auto reserved=value->retained_bytes+16*1024*1024+2*size;
    const auto budget=reserved>=kPhysicsSessionBudgetBytes?0:
        std::min<std::size_t>(kCompletedFrameBudgetBytes,kPhysicsSessionBudgetBytes-reserved);
    bool kept=true;
    // Evict the frames farthest from the latest request first.
    const auto evict=[&] {
      const auto first=frames.begin(),last=std::prev(frames.end());
      const auto victim=std::abs(first->first-focus)>=std::abs(last->first-focus)?first:last;
      if(victim->first>focus)kept=false;
      bytes-=victim->second.second;retired.push_back(std::move(victim->second.first));frames.erase(victim);
    };
    while(bytes+size>budget&&!frames.empty())evict();
    if(size>budget)return false;
    if(const auto at=frames.find(frame);at!=frames.end()) {
      bytes-=at->second.second;retired.push_back(std::move(at->second.first));frames.erase(at);
    }
    frames.emplace(frame,std::pair{std::move(value),size});bytes+=size;
    while(bytes>budget&&frames.size()>1)evict();
    return kept&&frames.contains(frame);
  }
};
}
struct PhysicsWorker::Impl {
  mutable std::mutex mutex;
  CompletedFrames completed_frames;
  std::condition_variable condition;
  std::shared_ptr<const std::vector<PhysicsDefinition>> worlds;
  double frame{};
  std::uint64_t requested{}, completed{}, running{};
  std::stop_source cancellation; // definition changes: the world is discarded anyway
  std::stop_source seek;         // superseded times: stop at the next tick boundary
  CompletedFrame result;
  std::size_t result_bytes{};
  // Off-lock copies and retirement can outlive their cache slots. Charge the
  // immutable allocation until its last reader has actually released it.
  std::shared_ptr<std::atomic_size_t> publication_bytes=std::make_shared<std::atomic_size_t>(0);
  std::string error;
  bool shutdown{};
  bool refreshing_artwork{};
  // Idle look-ahead: the solver is sequential, so while the application renders
  // the requested frame the worker continues into the next whole frames.
  static constexpr int kLookAhead = 45;
  double ahead_base{};
  int ahead{kLookAhead};
  bool speculate() const { return worlds && completed == requested && requested == running && ahead < kLookAhead; }
  void look_ahead_from(double value) { ahead_base = std::floor(value); ahead = 0; }
  PlaybackCpuLease cpus;
  std::unique_ptr<PhysicsSimulation> synchronous;
  std::thread worker;
  Impl() : cpus(PlaybackCache::instance().reserve_cpus(1)) {
    if (cpus.count) worker = std::thread([this] { run(); });
    else synchronous = std::make_unique<PhysicsSimulation>();
  }
  ~Impl() {
    { std::lock_guard lock(mutex); shutdown = true; cancellation.request_stop(); }
    condition.notify_all(); if (worker.joinable()) worker.join();
  }
  void run() {
    PhysicsSimulation simulation;
    for (;;) {
      // Large population destruction, like publication construction, happens
      // after releasing the mutex used by the desktop request path.
      std::vector<CompletedFrame> retired;
      std::unique_lock lock(mutex);
      condition.wait(lock, [&] { return shutdown || requested != running || speculate(); });
      if (shutdown) return;
      const bool speculative = requested == running;
      const auto sequence = requested;
      const auto definitions = worlds;
      const auto time = speculative ? ahead_base + ++ahead : frame;
      if (speculative && completed_frames.frames.contains(time)) continue;
      const auto stop = cancellation.get_token();
      const auto superseded = seek.get_token();
      const auto reserved=std::max(completed_frames.bytes+result_bytes,
          publication_bytes->load(std::memory_order_relaxed))+result_bytes;
      running = sequence;
      lock.unlock();
      std::string failure;
      auto evaluated = sample_worlds(simulation, definitions, time, stop, superseded, failure,reserved);
      const auto size=frame_bytes(evaluated)+8*sizeof(void*); // shared ownership/control block
      auto storage=std::make_unique<PhysicsFrame>(std::move(evaluated));
      publication_bytes->fetch_add(size,std::memory_order_relaxed);
      CompletedFrame publication{storage.release(),[bytes=publication_bytes,size](const PhysicsFrame* value) {
        delete value;
        bytes->fetch_sub(size,std::memory_order_relaxed);
      }};
      lock.lock();
      bool kept=false;
      if (!publication->cancelled && failure.empty() && !stop.stop_requested() &&
          definitions == worlds)
        kept=completed_frames.insert(time, publication, size, frame, retired);
      if (speculative) {
        // Report failures only for requested frames. Stop at the cache capacity
        // so large populations never evict look-ahead the playhead still needs.
        if (definitions == worlds && (!failure.empty() || !kept)) ahead = kLookAhead;
        lock.unlock();
        continue;
      }
      if (sequence == requested && definitions == worlds && !stop.stop_requested()) {
        look_ahead_from(time);
        refreshing_artwork=false;
        retired.push_back(std::move(result));result=std::move(publication);result_bytes=size;
        error = std::move(failure); completed = sequence;
      }
      lock.unlock(); condition.notify_all();
    }
  }
};
PhysicsWorker::PhysicsWorker() : impl_(std::make_unique<Impl>()) {}
PhysicsWorker::~PhysicsWorker() = default;
std::shared_ptr<const PhysicsFrame> PhysicsWorker::request(std::shared_ptr<const std::vector<PhysicsDefinition>> worlds,
                                                           double frame, std::string& error) {
  auto& state = *impl_;
  if (state.synchronous) {
    error.clear();
    return std::make_shared<const PhysicsFrame>(sample_worlds(*state.synchronous, worlds, frame, {}, {}, error));
  }
  const bool particles=worlds&&std::ranges::any_of(*worlds,[](const auto& world){return !world.particles.empty();});
  std::vector<CompletedFrame> retired;
  std::shared_ptr<const std::vector<PhysicsDefinition>> retired_worlds;
  std::unique_lock lock(state.mutex);
  const bool same_worlds = state.worlds == worlds ||
      (state.worlds && worlds && *state.worlds == *worlds);
  const bool new_snapshots = same_worlds && state.worlds != worlds;
  const bool artwork_changed=new_snapshots&&!same_birth_appearance(*state.worlds,*worlds);
  if (!same_worlds||artwork_changed) {
    state.completed_frames.clear(retired);state.refreshing_artwork=artwork_changed;
  }
  else if (state.requested) {
    if (const auto at = state.completed_frames.frames.find(frame); at != state.completed_frames.frames.end()) {
      const auto snapshot=at->second.first;
      if(new_snapshots) {
        // Completed birth snapshots remain valid. Supersede work from the old
        // source snapshot at a tick boundary, without discarding the shared world.
        // A pending seek may already be ahead of this cached frame; do not send
        // an artificial backward sample merely to refresh its factories.
        if(state.completed!=state.requested)state.ahead=Impl::kLookAhead;
        state.seek.request_stop();state.seek=std::stop_source{};
        retired_worlds=std::move(state.worlds);state.worlds=std::move(worlds);state.frame=frame;
        ++state.requested;state.completed=state.running=state.requested;
        retired.push_back(std::move(state.result));state.result=snapshot;state.result_bytes=at->second.second;
        state.error.clear();state.condition.notify_all();
      } else if (frame > state.ahead_base) { state.look_ahead_from(frame); state.condition.notify_all(); }
      error.clear();lock.unlock();return snapshot;
    }
  }
  if (!state.requested || state.frame != frame || !same_worlds || new_snapshots) {
    // Forward playback coalesces onto the same solver generation. Cancelling
    // every newer time discarded partial ticks and could prevent any progress.
    if (!state.requested || !same_worlds) {
      state.cancellation.request_stop(); state.cancellation = std::stop_source{};
    } else if (frame < state.frame || artwork_changed) {
      // A backward seek keeps the solver's completed history; interrupting a
      // tick would discard the whole world and replay from the first frame.
      // An equal snapshot lets in-flight forward work finish on the same world.
      state.seek.request_stop(); state.seek = std::stop_source{};
    }
    retired_worlds=std::move(state.worlds);state.worlds = std::move(worlds); state.frame = frame;
    ++state.requested;
    // Pending birth-paint work retains a complete immutable publication. It is
    // charged while staging, but only the completed new generation is returned.
    if(!state.refreshing_artwork){retired.push_back(std::move(state.result));state.result_bytes=0;}
    state.error.clear(); state.condition.notify_all();
  }
  // Particle populations may take several fixed ticks to catch up. The caller
  // already retains its complete previous publication while this request runs.
  if(!particles)state.condition.wait_for(lock, std::chrono::milliseconds(8), [&] {
      return state.completed == state.requested;
    });
  if (state.completed != state.requested) {lock.unlock();return nullptr;}
  auto snapshot=state.result;error=state.error;lock.unlock();
  return snapshot;
}
bool PhysicsWorker::cached(const std::shared_ptr<const std::vector<PhysicsDefinition>>& worlds, double frame) const {
  auto& state = *impl_;
  if (state.synchronous) return true;
  std::lock_guard lock(state.mutex);
  return state.worlds == worlds && state.completed_frames.frames.contains(frame);
}
} // namespace vecto::core
