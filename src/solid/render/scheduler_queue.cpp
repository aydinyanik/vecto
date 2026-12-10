#include "scheduler_queue.hpp"

#include <algorithm>
#include <stdexcept>

namespace vecto::solid {
namespace {
bool belongs(const SolidFrameInput& request, const LayerRenderKey& key) {
  return request.identity && request.identity->film.scene.layer==key;
}
bool same_film(const SolidFrameInput& a, const SolidFrameInput& b) {
  if (!a.identity || !b.identity) return !a.identity && !b.identity;
  return a.identity->film.scene.layer==b.identity->film.scene.layer &&
      a.identity->film.region==b.identity->film.region;
}
}
void SchedulerQueue::enqueue(SolidFrameInput request, bool edit) {
  if (!pending) {pending=std::move(request);pending_edit_=edit;return;}
  if (same_film(*pending,request)) {pending=std::move(request);pending_edit_=pending_edit_ || edit;return;}
  const auto found=std::ranges::find_if(waiting_,[&](const auto& value) {return same_film(value.request,request);});
  // A film keeps its place unless an edit overtakes its queued refinement.
  if (found!=waiting_.end() && (!edit || found->edit)) {found->request=std::move(request);return;}
  if (!edit) {waiting_.push_back({std::move(request),false});return;}
  if (found!=waiting_.end()) waiting_.erase(found);
  // Edits of several layers (a camera orbit edits them all) take turns: an edit
  // that always went first would leave the other layers' poses waiting.
  if (!pending_edit_) {
    waiting_.push_front({std::move(*pending),false});
    pending=std::move(request);pending_edit_=true;
    return;
  }
  const auto refinement=std::ranges::find_if(waiting_,[](const auto& value) {return !value.edit;});
  waiting_.insert(refinement,{std::move(request),true});
}
void SchedulerQueue::advance() {
  pending.reset();pending_edit_=false;
  if (!waiting_.empty()) {
    pending=std::move(waiting_.front().request);pending_edit_=waiting_.front().edit;
    waiting_.pop_front();
  }
}
void SchedulerQueue::resume(const SolidFrameInput& request) {
  if (!request.identity || !accepts(request) || (pending && same_film(*pending,request)) ||
      std::ranges::any_of(waiting_,[&](const auto& value) {return same_film(value.request,request);})) return;
  enqueue(request);
}
void SchedulerQueue::remove(const LayerRenderKey& key) {
  std::erase_if(waiting_,[&](const auto& value) {return belongs(value.request,key);});
  if (pending && belongs(*pending,key)) advance();
}
bool SchedulerQueue::submit(SolidFrameInput request, bool render) {
  bind_frame_identity(request);
  if (!request.identity) {
    // Compared with the newest unkeyed submission, not only the pending one: the worker may
    // already have adopted a newer generation, and an older one must never publish after it.
    if (request.generation<unkeyed_generation_) return false;
    unkeyed_generation_=request.generation;
    enqueue(std::move(request));return true;
  }
  const auto identity=*request.identity;
  const auto key=identity.film.scene.layer;
  auto [found,added]=layers_.try_emplace(key);
  auto& entry=found->second;
  if (!added) {
    const auto& old=entry.status.scene;
    if (identity.film.scene.retirement<old.retirement ||
        (identity.film.scene.retirement==old.retirement &&
         (entry.status.retired || identity.film.scene.generation<old.generation))) return false;
    if (identity.film.scene!=old) {remove(key);entry.regions.clear();entry.status.samples=0;entry.status.error.clear();}
  }
  if (!render && request.primary_program) {
    std::vector<core::Layer3DRegionKey> keys;
    for (std::size_t n=0;n<request.primary_program->regions.size();++n)
      keys.push_back(primary_region_key(*request.primary_program,n));
    std::erase_if(entry.regions,[&](const auto& region) {
      if (std::ranges::find(keys,region.first)!=keys.end()) return false;
      retired_films_.push_back(region.second.identity->film);return true;
    });
    std::erase_if(waiting_,[&](const auto& value) {
      return belongs(value.request,key) && !entry.regions.contains(value.request.identity->film.region);
    });
    if (pending && belongs(*pending,key) && !entry.regions.contains(pending->identity->film.region)) advance();
  }
  if (render) if (const auto previous=entry.regions.find(identity.film.region);previous!=entry.regions.end() &&
      previous->second.identity->film!=identity.film) retired_films_.push_back(previous->second.identity->film);
  entry.latest=request;entry.status.scene=identity.film.scene;entry.status.retired=false;entry.status.pending=render;
  entry.status.error.clear(); // A replacement/reduced preview is a new admission attempt.
  entry.status.message=entry.status.suspended ? "Suspended" : render ? "Queued" : "Prepared";
  if (render) {
    entry.regions.insert_or_assign(identity.film.region,request);
    if (!entry.status.suspended) enqueue(std::move(request),true);
  }
  return true;
}
bool SchedulerQueue::update_region(const LayerRenderKey& key, PrimaryRegionInput region) {
  const auto found=layers_.find(key);
  if (found==layers_.end() || found->second.status.retired) return false;
  auto request=found->second.latest;
  if (region.id.layer!=key.layer || region.session!=key.session ||
      region.generation!=request.generation || region.retirement!=found->second.status.scene.retirement) return false;
  request.primary_program=region.program;
  request.primary_region=std::make_shared<const PrimaryRegionInput>(std::move(region));
  return submit(std::move(request));
}
void SchedulerQueue::suspend(const LayerRenderKey& key, bool suspended) {
  const auto found=layers_.find(key);
  if (found==layers_.end() || found->second.status.suspended==suspended) return;
  auto& entry=found->second;entry.status.suspended=suspended;
  entry.status.message=suspended ? "Suspended" : "Queued";
  if (suspended) remove(key);
  else if (!entry.status.retired) for (const auto& [region,request]:entry.regions) {(void)region;enqueue(request);}
}
void SchedulerQueue::retire(const LayerRenderKey& key, std::uint64_t retirement) {
  auto& entry=layers_[key];
  if (retirement<entry.status.scene.retirement) return;
  remove(key);entry.regions.clear();entry.latest={};
  entry.status.scene.layer=key;entry.status.scene.retirement=retirement;
  entry.status.retired=true;entry.status.pending=false;
  entry.status.message="Retired";
}
bool SchedulerQueue::accepts(const SolidFrameInput& request) const {
  if (!request.identity) return true;
  const auto found=layers_.find(request.identity->film.scene.layer);
  if (found==layers_.end() || found->second.status.suspended || found->second.status.retired ||
      found->second.status.scene!=request.identity->film.scene) return false;
  const auto region=found->second.regions.find(request.identity->film.region);
  return region!=found->second.regions.end() && region->second.identity==request.identity;
}
std::optional<LayerRenderStatus> SchedulerQueue::status(const LayerRenderKey& key) const {
  const auto found=layers_.find(key);
  return found==layers_.end() ? std::nullopt : std::optional{found->second.status};
}
std::vector<RenderFilmKey> SchedulerQueue::take_retired_films() {
  auto result=std::move(retired_films_);retired_films_.clear();return result;
}
void SchedulerQueue::completed(const SolidFrameInput& request, unsigned samples, std::string error) {
  if (!request.identity || !accepts(request)) return;
  auto& status=layers_.at(request.identity->film.scene.layer).status;
  status.samples=samples;status.pending=false;status.error=std::move(error);
  status.message=status.error.empty() ? "Ready" : status.error.find("budget")!=std::string::npos ? "Budget suspended" : "Failed";
}
}  // namespace vecto::solid
