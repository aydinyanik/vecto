#include "vecto/core/material_field_map.hpp"
#include "canvas_service.hpp"
#include "render_session.hpp"
#include "renderer/skia_material_field.hpp"
#include "renderer/linux/linux_vulkan_context.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cmath>
#include <stdexcept>
#include <map>
#include <set>
#include <mutex>
#include <thread>
namespace vecto::renderer::gltf {
namespace {
const core::ResourceBudget& budget() {static const core::ResourceBudget value{4ULL<<30};return value;}
// Evaluators may run off the UI thread. Publish bounded immutable completion
// metadata separately; never let their readiness query inspect Service workers.
std::mutex completed_mutex;
std::map<std::string,std::shared_ptr<const core::GltfFrame>> completed_frames;
bool ready(const core::GltfFrame& frame) {
  const std::lock_guard lock(completed_mutex);const auto it=completed_frames.find(frame.owner.text());
  return it!=completed_frames.end() && core::same_gltf_frame(*it->second,frame);
}
void remember_ready(std::shared_ptr<const core::GltfFrame> frame) {
  const std::lock_guard lock(completed_mutex);completed_frames[frame->owner.text()]=std::move(frame);
}
void forget_ready(const std::string& owner) {const std::lock_guard lock(completed_mutex);completed_frames.erase(owner);}
class Worker final {
 public:
  std::shared_ptr<CanvasBridge> bridge;
  std::shared_ptr<const core::GltfFrame> last;
  // Live textures of `last` (set_canvas_frame_artwork); written on the UI thread under mutex_.
  std::vector<solid::SolidMaterialArtwork> artwork;
  unsigned width,height;
  uint64_t sequence{},delivered{},sampled{};
  std::atomic<bool> stopped{};
  std::atomic<std::uint64_t> rendered{};
  std::chrono::steady_clock::time_point changed=std::chrono::steady_clock::now();
  bool refinement_attempted{};
  // Displacement dicing (ReferenceScene::dicing): diced meshes finished off the render thread
  // and wait for a redraw of `last`; `dicing` while a redice is queued, running or untaken.
  std::atomic<bool> redraw_wanted{},dicing{};
  sk_sp<SkImage> fallback;
  core::ResourceBudget::Lease fallback_charge;
  std::shared_ptr<std::atomic<bool>> retired=std::make_shared<std::atomic<bool>>(false);
  Worker(std::shared_ptr<const core::GltfFrame> frame,unsigned w,unsigned h,std::shared_ptr<std::atomic<bool>> predecessor={},
         std::vector<solid::SolidMaterialArtwork> live={}):artwork(std::move(live)),width(w),height(h) {
    if(minimum_session_bytes(w,h)+std::size_t(w)*h*40>budget().usage().limit)
      throw core::ResourceLimit("glTF canvas target minimum exceeds renderer budget");
    bridge=std::make_shared<CanvasBridge>(VkExtent2D{w,h},[](VkDeviceSize bytes){return std::make_shared<core::ResourceBudget::Lease>(budget().reserve(bytes,"glTF canvas ring"));});
    prepare_fields(*frame);last=frame;pending_=std::move(frame);sequence=1;
    thread_=std::jthread([this,predecessor=std::move(predecessor)] {
      if(predecessor) {
        std::unique_lock lock(mutex_);
        while(!predecessor->load() && !stopping_)changed_.wait_for(lock,std::chrono::milliseconds(1));
        if(stopping_) {stopped=true;return;}
      }
      run();
    });
  }
  void request(std::shared_ptr<const core::GltfFrame> frame,std::vector<solid::SolidMaterialArtwork> live) {
    if(core::same_gltf_frame(*last,*frame) && live==artwork)return;
    const std::lock_guard lock(mutex_);prepare_fields(*frame);changed=std::chrono::steady_clock::now();refinement_attempted=false;last=frame;pending_=std::move(frame);++sequence;changed_.notify_one();
    artwork=std::move(live);
  }
  // Renders `last` again under a new request when diced meshes are waiting (UI thread, like
  // request(), which owns `sequence`).
  void redraw_if_diced() {
    if(!redraw_wanted.exchange(false))return;
    const std::lock_guard lock(mutex_);
    if(stopping_ || !last)return;
    pending_=last;++sequence;changed_.notify_one();
  }
  std::string notice() {const std::lock_guard lock(mutex_);return notice_;}
  void stop() {const std::lock_guard lock(mutex_);stopping_=true;pending_.reset();fields_.clear();field_cache_.clear();changed_.notify_one();}
  std::string error() {const std::lock_guard lock(mutex_);return error_;}
  void pump() {bridge->consume(sequence);if(bridge->accepted_request()) {fallback.reset();fallback_charge={};}}
  sk_sp<SkImage> image() const {if(auto result=bridge->image())return result;return fallback;}
  void retain_preview(const Worker& old) {
    if(auto image=old.image()) {
      fallback_charge=budget().reserve(std::size_t(image->width())*image->height()*16,"glTF refinement retained preview");
      fallback=std::move(image);
    }
  }
  ~Worker() {
    stop();
    while (!stopped.load()) {
      pump();
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (thread_.joinable()) thread_.join();
    if (bridge->imports_destroyed()) bridge->retire();
    retired->store(true);
  }
 private:
  std::mutex mutex_;
  std::condition_variable changed_;
  std::shared_ptr<const core::GltfFrame> pending_;
  MaterialFieldBakeCache field_cache_;
  std::vector<std::shared_ptr<const solid::CanvasTexture>> fields_;
  void prepare_fields(const core::GltfFrame& frame) {
    std::vector<std::shared_ptr<const solid::CanvasTexture>> next;
    for(const auto& node:frame.surface_materials)for(const auto& assignment:node)
      for(const auto& map:{assignment.field_map,assignment.field_map?assignment.field_map->scale:nullptr})
        if(auto texture=field_cache_.get(map))
          if(std::ranges::find(next,texture)==next.end())next.push_back(std::move(texture));
    fields_=std::move(next);
  }
  bool stopping_{};
  std::string error_,notice_;
  std::jthread thread_;
  void run() {
    try {
      std::shared_ptr<const core::GltfFrame> initial;
      {const std::lock_guard lock(mutex_);initial=last;}
      RenderSession session(*initial,width,height,bridge,budget());
      session.geometry_ready([this] {redraw_wanted=true;});
      bool in_flight=false;uint64_t completed{};
      for(;;) {
        if(in_flight && session.completed()!=completed)in_flight=false;
        std::shared_ptr<const core::GltfFrame> frame;uint64_t epoch{};
        std::vector<std::shared_ptr<const solid::CanvasTexture>> fields;
        std::vector<solid::SolidMaterialArtwork> live;
        {
          std::unique_lock lock(mutex_);session.request(sequence);
          if(stopping_ && !in_flight && !session.pending())break;
          if(!stopping_ && pending_ && !in_flight && session.can_render()) {frame=std::move(pending_);fields=fields_;live=artwork;epoch=sequence;}
          if (!frame) {
            if (!stopping_ && !pending_ && !in_flight && !session.pending()) {
              changed_.wait(lock, [this] { return stopping_ || pending_; });
            } else {
              // GPU completion and can_render() transitions do not notify this worker.
              changed_.wait_for(lock, std::chrono::milliseconds(1));
            }
            continue;
          }
        }
        completed=session.completed();
        if(session.render(*frame,epoch,false,fields,live)) {in_flight=true;++rendered;}
        else {const std::lock_guard lock(mutex_);if(!pending_ && !stopping_)pending_=std::move(frame);}
        dicing=session.dicing_pending();
        {const std::lock_guard lock(mutex_);notice_=session.dicing_notice();}
      }
    } catch(const std::exception& error) {const std::lock_guard lock(mutex_);error_=error.what();}
    stopped=true;
  }
};
struct Service final {
  std::map<std::string,std::unique_ptr<Worker>> active;
  std::vector<std::unique_ptr<Worker>> retired;
  std::map<std::string,std::string> errors,reported_errors;
  // Private previews (hold_canvas_frame): not document images, so poll() leaves them alone.
  std::set<std::string> held;
  std::map<std::string,std::vector<solid::SolidMaterialArtwork>> artwork; // set_canvas_frame_artwork
  std::vector<solid::SolidMaterialArtwork> artwork_of(const std::string& key) const {
    const auto found=artwork.find(key);
    return found==artwork.end() ? std::vector<solid::SolidMaterialArtwork>{} : found->second;
  }
  void retire(std::map<std::string,std::unique_ptr<Worker>>::iterator it) {forget_ready(it->first);it->second->stop();retired.push_back(std::move(it->second));active.erase(it);}
  void pump_retired() {
    for(auto& worker:retired)worker->pump();
    std::erase_if(retired,[](const auto& worker){return worker->stopped.load();});
  }
  void shutdown() {
    while(!active.empty())retire(active.begin());
    while(!retired.empty()) {pump_retired();if(!retired.empty())std::this_thread::sleep_for(std::chrono::milliseconds(1));}
  }
  ~Service() {shutdown();}
  sk_sp<SkImage> image(std::shared_ptr<const core::GltfFrame> frame) {
    pump_retired();const auto key=frame->owner.text();
    const double scale=std::min(1.,2048./std::max(frame->width,frame->height));
    const unsigned width=std::max(1U,unsigned(std::lround(frame->width*scale))),height=std::max(1U,unsigned(std::lround(frame->height*scale)));
    auto it=active.find(key);
    const bool changed=it!=active.end() && !core::same_gltf_frame(*it->second->last,*frame);
    if(changed) {errors.erase(key);reported_errors.erase(key);}
    if(it!=active.end() && (it->second->last->source!=frame->source || (changed && (it->second->width!=width || it->second->height!=height || it->second->stopped)))) {retire(it);it=active.end();errors.erase(key);}
    if(it==active.end()) {
      if(active.size()+retired.size()>=4) {errors[key]="glTF preview cache is full; close unused references or wait for retirement";return {};}
      try {it=active.emplace(key,std::make_unique<Worker>(frame,width,height,nullptr,artwork_of(key))).first;errors.erase(key);reported_errors.erase(key);}
      catch(const std::exception& error) {errors[key]=error.what();return {};}
    }
    it->second->request(std::move(frame),artwork_of(key));it->second->redraw_if_diced();it->second->pump();
    it->second->sampled=it->second->bridge->accepted_request();
    if(it->second->sampled==it->second->sequence && it->second->width==it->second->last->width && it->second->height==it->second->last->height)remember_ready(it->second->last);
    return it->second->image();
  }
  void refine(const std::string& key) {
    auto it=active.find(key);auto& old=*it->second;
    if(old.stopped || old.refinement_attempted || (old.width==old.last->width && old.height==old.last->height) ||
       old.bridge->accepted_request()!=old.sequence ||
       std::chrono::steady_clock::now()-old.changed<std::chrono::milliseconds(500) ||
       active.size()+retired.size()>=4)return;
    old.refinement_attempted=true;
    try {
      auto next=std::make_unique<Worker>(old.last,old.last->width,old.last->height,old.retired,old.artwork);
      next->refinement_attempted=true;
      try {next->retain_preview(old);}catch(...) {next->stop();retired.push_back(std::move(next));throw;}
      retire(it);active.emplace(key,std::move(next));
    } catch(const std::exception& error) {errors[key]=std::string("glTF idle refinement unavailable: ")+error.what();}
  }
};
Service& service() {static Service value;return value;}
std::vector<core::GltfFrameUpdate> poll(std::span<const core::Uuid> owners) {
  auto& s=service();std::vector<core::GltfFrameUpdate> updates;
  for(auto it=s.active.begin();it!=s.active.end();) {
    if(s.held.contains(it->first)) {
      it->second->redraw_if_diced();
      it->second->pump();
      ++it;
      continue;
    }
    if(std::ranges::none_of(owners,[&](const auto& owner){return owner.text()==it->first;})) {auto old=it++;s.retire(old);continue;}
    auto& worker=*it->second;worker.redraw_if_diced();worker.pump();const auto accepted=worker.bridge->accepted_request();const auto error=worker.error();
    // A reduced preview remains provisional until idle refinement completes.
    if((accepted==worker.sequence && worker.width==worker.last->width && worker.height==worker.last->height) || !error.empty() || s.errors.contains(it->first))remember_ready(worker.last);
    if(accepted!=worker.delivered) {worker.delivered=accepted;updates.push_back({worker.last->owner,{}});}
    if(!error.empty())s.errors[it->first]=error;
    const auto key=it->first;++it;s.refine(key);
  }
  // Admission failures have no Worker: publish them through the same UI channel.
  // Retire diagnostics with their document owners, just like renderer resources.
  for(auto it=s.errors.begin();it!=s.errors.end();) {
    const auto owner=std::ranges::find_if(owners,[&](const auto& id){return id.text()==it->first;});
    if(owner==owners.end() && s.held.contains(it->first)) {++it;continue;}
    if(owner==owners.end()) {s.reported_errors.erase(it->first);it=s.errors.erase(it);continue;}
    if(s.reported_errors[it->first]!=it->second) {
      if(const auto active=s.active.find(it->first);active!=s.active.end())remember_ready(active->second->last);
      s.reported_errors[it->first]=it->second;updates.push_back({*owner,it->second});
    }
    ++it;
  }
  s.pump_retired();core::set_gltf_frames_pending(!s.active.empty() || !s.retired.empty());return updates;
}
std::shared_ptr<const core::ImagePixels> offline(const core::GltfFrame& frame) {
  RenderSession session(frame,frame.width,frame.height,{},budget());session.request(1);
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
  while(!session.render(frame,1,true)) {
    if(std::chrono::steady_clock::now()>deadline)throw std::runtime_error("glTF output frame timed out");
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return session.read_pixels();
}
const bool installed=[] {core::set_gltf_offline_renderer(offline);core::set_gltf_frame_poller(poll);core::set_gltf_frame_ready(ready);return true;}();
}
core::ResourceBudget::Usage canvas_budget_usage() {return budget().usage();}
CanvasFrameStatus canvas_frame_status(const core::Uuid& owner) {
  const auto& active=service().active;const auto it=active.find(owner.text());
  if(it==active.end())return {};
  return {it->second->sequence,it->second->bridge->accepted_request(),it->second->rendered.load(),it->second->sampled,
          it->second->dicing.load()};
}
std::string canvas_frame_notice(const core::Uuid& owner) {
  const auto& active=service().active;const auto it=active.find(owner.text());
  return it==active.end()?std::string{}:it->second->notice();
}
void shutdown_canvas() {service().shutdown();core::set_gltf_frames_pending(false);}
void hold_canvas_frame(const core::Uuid& owner) {service().held.insert(owner.text());}
void release_canvas_frame(const core::Uuid& owner) {
  auto& s=service();
  const auto key=owner.text();
  s.held.erase(key);
  s.artwork.erase(key);
  s.errors.erase(key);
  s.reported_errors.erase(key);
  if(const auto it=s.active.find(key);it!=s.active.end())s.retire(it);
  s.pump_retired();
}
std::string canvas_frame_error(const core::Uuid& owner) {
  auto& s=service();
  const auto key=owner.text();
  if(const auto it=s.active.find(key);it!=s.active.end())
    if(auto error=it->second->error();!error.empty())return error;
  const auto it=s.errors.find(key);
  return it==s.errors.end()?std::string{}:it->second;
}
void set_canvas_frame_artwork(const core::Uuid& owner,std::vector<solid::SolidMaterialArtwork> artwork) {
  auto& s=service();
  if(artwork.empty())s.artwork.erase(owner.text());
  else s.artwork[owner.text()]=std::move(artwork);
}
sk_sp<SkImage> canvas_image(SkCanvas& canvas,std::shared_ptr<const core::GltfFrame> frame,bool interactive) {
  (void)installed;
  if(interactive) {
    std::string error;const auto shared=linux_platform::shared_canvas_context(error);
    if(!shared || canvas.recordingContext()!=shared->context.get())return {};
    return service().image(std::move(frame));
  }
  const auto pixels=offline(*frame);const auto info=SkImageInfo::Make(int(pixels->width),int(pixels->height),kRGBA_F16_SkColorType,kPremul_SkAlphaType);
  auto data=SkData::MakeWithCopy(pixels->half_rgba.data(),pixels->half_rgba.size()*sizeof(core::HalfPixel));
  auto image=SkImages::RasterFromData(info,std::move(data),info.minRowBytes());
  if(auto* direct=GrAsDirectContext(canvas.recordingContext()))return SkImages::TextureFromImage(direct,image,skgpu::Mipmapped::kNo,skgpu::Budgeted::kNo);
  return image;
}
}
