#include "skia_traced_layer.hpp"
#include <stdexcept>
#include "linux/linux_vulkan_context.hpp"
#include "linux/solid_vulkan_interop.hpp"
#include "vecto/core/evaluator.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTileMode.h"
#include "include/core/SkM44.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/GpuTypes.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <unordered_set>

namespace vecto::renderer {
TracedLayer::TracedLayer() = default;
void TracedLayer::set_memory_admission(std::function<std::shared_ptr<void>(std::size_t)> admission) {
  memory_admission_=std::move(admission);
}
TracedLayer::~TracedLayer() {
  // The worker has stopped: written slots are consumed, then every ring retires.
  for (auto& ring:rings_) {
    std::vector<unsigned> written;
    for (unsigned n=0;n<ring.states.size();++n) if (ring.states[n]==SlotState::written) written.push_back(n);
    if (ring.ring) ring.ring->retire(written);
  }
}
TracedLayer::Ring* TracedLayer::find(std::uint64_t id) noexcept {
  const auto found=std::ranges::find(rings_,id,&Ring::id);
  return found==rings_.end() ? nullptr : &*found;
}
void TracedLayer::set_ring(std::shared_ptr<linux_platform::SolidPresentRing> ring, std::uint64_t id) {
  if (!rings_.empty() && rings_.back().id==id) return;
  if (ring) rings_.push_back({std::move(ring),id,{}});
  collect();
}
std::uint64_t TracedLayer::ring_id() const noexcept { return rings_.empty() ? 0 : rings_.back().id; }
const std::shared_ptr<linux_platform::SolidPresentRing>& TracedLayer::ring() const noexcept {
  static const std::shared_ptr<linux_platform::SolidPresentRing> none;
  return rings_.empty() ? none : rings_.back().ring;
}
std::vector<unsigned> TracedLayer::take_offers() {
  std::vector<unsigned> offers;
  if (rings_.empty()) return offers;
  auto& ring=rings_.back();
  for (unsigned n=0;n<ring.states.size();++n)
    if (ring.states[n]==SlotState::released) { ring.states[n]=SlotState::offered; offers.push_back(n); }
  return offers;
}
void TracedLayer::set_released_callback(std::function<void()> released) { released_=std::move(released); }
void TracedLayer::revoked(std::uint64_t id, unsigned slot) {
  auto* ring=find(id);
  if (!ring || slot>=ring->states.size() || ring->states[slot]!=SlotState::offered) return;
  ring->states[slot]=SlotState::released;
  if (&*ring==&rings_.back()) released_pending_=true;
  collect();
}
void TracedLayer::release(Ring& ring, unsigned slot) {
  if (!ring.ring->release(slot)) { ring.states[slot]=SlotState::lost; return; }
  ring.states[slot]=SlotState::released;
  if (&ring==&rings_.back()) released_pending_=true;
}
// Vulkan waits for CUDA's signal and hands the slot straight back.
void TracedLayer::consume(Ring& ring, unsigned slot) {
  if (!ring.ring->wait_ready(slot)) { ring.states[slot]=SlotState::lost; return; }
  release(ring,slot);
}
void TracedLayer::written(std::uint64_t id, unsigned slot, unsigned width, unsigned height, core::Rect world,
                          std::uint64_t generation, bool show) {
  auto* ring=find(id);
  if (!ring || slot>=ring->states.size()) return;
  ring->states[slot]=SlotState::written;
  if (!show) consume(*ring,slot);
  else {
    if (pending_) if (auto* older=find(pending_->ring)) consume(*older,pending_->slot);
    pending_=SlotFrame{id,slot,{width,height,world,generation}};
  }
  collect();
}
void TracedLayer::lost(std::uint64_t id, unsigned slot) {
  if (auto* ring=find(id); ring && slot<ring->states.size()) ring->states[slot]=SlotState::lost;
  collect();
}
// Retired rings go once nothing shows them and the worker returned every slot.
void TracedLayer::collect() noexcept {
  for (std::size_t n=0;n+1<rings_.size();) {
    auto& ring=rings_[n];
    const bool busy=std::ranges::any_of(ring.states,[](SlotState state) {
      return state==SlotState::offered || state==SlotState::shown || state==SlotState::written;
    });
    if (busy) { ++n; continue; }
    ring.ring->retire({});
    rings_.erase(rings_.begin()+std::ptrdiff_t(n));
  }
  if (released_pending_ && released_) { released_pending_=false; released_(); }
}
bool TracedLayer::upload(const std::uint16_t* pixels, unsigned width, unsigned height, core::Rect world,
                         std::uint64_t generation) {
  if (!pixels || !width || !height || width>unsigned(std::numeric_limits<int>::max()) ||
      height>unsigned(std::numeric_limits<int>::max()) || !(world.width>0) || !(world.height>0)) return false;
  std::string error;
  const auto shared=linux_platform::shared_canvas_context(error);
  if (!shared) return false;
  auto& context=*shared->context;
  const SkPixmap source(SkImageInfo::Make(int(width),int(height),kRGBA_F16_SkColorType,kPremul_SkAlphaType),
                        pixels,std::size_t(width)*4*sizeof(std::uint16_t));
  // Every retained regional snapshot owns its admission. A fresh surface avoids
  // uncharged copy-on-write storage when older region images are still pinned.
  std::shared_ptr<void> allocation;
  try {if (memory_admission_) allocation=memory_admission_(std::size_t(width)*height*8);}
  catch (const std::exception&) {return false;}
  host_staging_=SkSurfaces::RenderTarget(&context,skgpu::Budgeted::kYes,source.info());
  if (!host_staging_) return false;
  if (!host_staging_->getCanvas()->writePixels(source.info(),source.addr(),source.rowBytes(),0,0)) return false;
  auto image=host_staging_->makeImageSnapshot();
  if (!image) return false;
  if (pending_) { if (auto* ring=find(pending_->ring)) consume(*ring,pending_->slot); pending_.reset(); }
  if (shown_) { replaced_.push_back(*shown_); shown_.reset(); }
  host_=std::move(image);
  host_surface_=std::move(host_staging_);host_allocation_=std::move(allocation);
  host_shown_=true; hidden_=false;
  frame_={width,height,world,generation};
  return true;
}
void TracedLayer::hide() noexcept {
  bodies_.clear();++presentation_revision_;
  hidden_=true;
  if (pending_) { if (auto* ring=find(pending_->ring)) consume(*ring,pending_->slot); pending_.reset(); }
  if (shown_) { if (auto* ring=find(shown_->ring)) release(*ring,shown_->slot); shown_.reset(); }
  host_.reset(); host_surface_.reset(); host_staging_.reset();host_allocation_.reset(); host_shown_=false;
  finish();
}
sk_sp<SkImage> TracedLayer::prepared_image() const {
  if (hidden_) return {};
  if (host_shown_) return host_;
  if (shown_) {
    const auto found=std::ranges::find(rings_,shown_->ring,&Ring::id);
    if (found!=rings_.end()) return found->ring->image(shown_->slot);
  }
  return {};
}
void TracedLayer::adopt_body(PreparedLayer3DBody body) {
  if (body.state!=Layer3DBodyState::ready || !body.image || body.world.empty())
    throw std::runtime_error("Cannot adopt an incomplete 3D Layer body");
  auto next=bodies_;
  const auto found=std::ranges::find_if(next,[&](const auto& value) {return value.key==body.key && value.session==body.session;});
  if (found==next.end()) next.push_back(std::move(body));
  else {
    if (found->retirement>body.retirement ||
        (found->retirement==body.retirement && found->generation>body.generation)) return;
    *found=std::move(body);
  }
  adopt_bodies(std::move(next));
}
void TracedLayer::adopt_bodies(std::vector<PreparedLayer3DBody> bodies) {
  std::unordered_set<std::uint32_t> images;
  std::size_t retained_bytes{};
  for (const auto& body:bodies) if (body.image && images.insert(body.image->uniqueID()).second) {
    const auto bytes=std::size_t(body.image->width())*body.image->height()*8;
    if (bytes>(512ULL<<20)-retained_bytes) throw std::runtime_error("3D Layer retained bodies exceed their shared budget");
    retained_bytes+=bytes;
  }
  for (std::size_t i=0;i<bodies.size();++i) {
    const auto& body=bodies[i];
    if (body.state!=Layer3DBodyState::ready || !body.image || body.world.empty())
      throw std::runtime_error("Cannot adopt an incomplete 3D Layer body collection");
    if (const auto* previous=Layer3DDrawProvider{bodies_,0}.find(solid::LayerRenderKey{body.session,body.key});
        previous && (body.retirement<previous->retirement ||
        (body.retirement==previous->retirement && body.generation<previous->generation)))
      throw std::runtime_error("Cannot adopt an obsolete 3D Layer body collection");
    for (std::size_t j=0;j<i;++j)
      if (bodies[j].key==body.key && bodies[j].session==body.session)
        throw std::runtime_error("Duplicate 3D Layer body occurrence");
    for (const auto& dependency:body.dependencies.children) {
      const auto* child=Layer3DDrawProvider{bodies,0}.find(dependency.scene.layer);
      if (!child || child->generation!=dependency.scene.generation || child->retirement!=dependency.scene.retirement ||
          child->film_epoch!=dependency.film_epoch || child->dependencies.program!=dependency.composition ||
          child->presentation_revision!=dependency.presentation)
        throw std::runtime_error("3D Layer body has obsolete child dependencies");
    }
  }
  bodies_=std::move(bodies);++presentation_revision_;
}
void TracedLayer::retire_body(const solid::LayerRenderKey& key, std::uint64_t retirement) {
  std::vector<solid::LayerRenderKey> removed_keys;
  for (std::size_t previous=~std::size_t{};previous!=removed_keys.size();) {
    previous=removed_keys.size();
    for (const auto& body:bodies_) {
      const solid::LayerRenderKey candidate{body.session,body.key};
      if (std::ranges::find(removed_keys,candidate)!=removed_keys.end()) continue;
      const bool obsolete=(candidate==key && body.retirement<=retirement) ||
          std::ranges::any_of(body.dependencies.children,[&](const auto& child) {
            return (child.scene.layer==key && child.scene.retirement<=retirement) ||
                std::ranges::find(removed_keys,child.scene.layer)!=removed_keys.end();
          });
      if (obsolete) removed_keys.push_back(candidate);
    }
  }
  const auto removed=std::erase_if(bodies_,[&](const auto& body) {
    return std::ranges::find(removed_keys,solid::LayerRenderKey{body.session,body.key})!=removed_keys.end();
  });
  if (removed) ++presentation_revision_;
}
Layer3DDrawProvider TracedLayer::provider() const noexcept {
  return {bodies_,presentation_revision_,repeatable_,reports_settlement_,settled_scene_};
}
bool TracedLayer::visible() const noexcept {
  return !hidden_ && ((host_shown_ && host_) || shown_);
}
std::uint64_t TracedLayer::generation() const noexcept {
  if (hidden_) return 0;
  return visible() ? frame_.generation : 0;
}
bool TracedLayer::prepare(GrDirectContext& context) {
  if (!pending_) return true;
  auto* next=find(pending_->ring);
  if (!next) { pending_.reset(); return false; }
  const auto& frame=pending_->frame;
  const auto& image=next->ring->image(pending_->slot);
  if (context.abandoned() || !image || !frame.width || !frame.height ||
      frame.width>unsigned(image->width()) || frame.height>unsigned(image->height()) ||
      !(frame.world.width>0) || !(frame.world.height>0)) {
    consume(*next,pending_->slot); pending_.reset(); collect(); return false;
  }
  std::shared_ptr<void> allocation;
  try {if (memory_admission_) allocation=memory_admission_(std::size_t(frame.width)*frame.height*8);}
  catch (const std::exception&) {consume(*next,pending_->slot);pending_.reset();collect();return false;}
  if (!next->ring->wait_ready(pending_->slot)) {
    next->states[pending_->slot]=SlotState::lost; pending_.reset(); collect(); return false;
  }
  // Copy while the external image is acquired. Retained layer bodies may live
  // indefinitely; they must never retain one of the service's staging slots.
  auto retained=SkSurfaces::RenderTarget(&context,skgpu::Budgeted::kYes,
      SkImageInfo::Make(int(frame.width),int(frame.height),kRGBA_F16_SkColorType,kPremul_SkAlphaType));
  if (!retained) {release(*next,pending_->slot);pending_.reset();collect();return false;}
  SkPaint copy;copy.setBlendMode(SkBlendMode::kSrc);
  copy.setShader(image->makeRawShader(SkSamplingOptions(SkFilterMode::kNearest)));
  retained->getCanvas()->drawRect(SkRect::MakeIWH(frame.width,frame.height),copy);
  auto snapshot=retained->makeImageSnapshot();
  if (!snapshot) {release(*next,pending_->slot);pending_.reset();collect();return false;}
  // release flushes the copy before signalling the CUDA reuse semaphore.
  const auto accepted=frame;
  const auto slot=pending_->slot;
  release(*next,slot);pending_.reset();
  if (next->states[slot]==SlotState::lost) {collect();return false;}
  if (shown_) {replaced_.push_back(*shown_);shown_.reset();}
  host_=std::move(snapshot);host_surface_=std::move(retained);host_allocation_=std::move(allocation);
  frame_=accepted;host_shown_=true;hidden_=false;collect();
  return true;
}
void TracedLayer::finish() {
  for (const auto& frame:replaced_)
    if (auto* ring=find(frame.ring); ring && ring->states[frame.slot]==SlotState::shown) release(*ring,frame.slot);
  replaced_.clear();
  collect();
}
sk_sp<SkShader> TracedLayer::composite(sk_sp<SkShader> scene, const core::CanvasProjection& projection) const {
  const sk_sp<SkImage>* image=nullptr;
  if (hidden_) return scene;
  if (host_shown_ && host_) image=&host_;
  else if (shown_) {
    const auto found=std::ranges::find(rings_,shown_->ring,&Ring::id);
    if (found!=rings_.end()) image=&found->ring->image(shown_->slot);
  }
  if (!image || !*image || !frame_.width || !frame_.height || !(frame_.world.width>0) || !(frame_.world.height>0))
    return scene;
  static const auto effect=SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader scene;
    uniform shader traced;
    uniform float4 rect;  // device pixels: left, top, width, height
    uniform float2 size;  // valid traced pixels
    half4 main(float2 p) {
      half4 below = scene.eval(p);
      float2 t = (p - rect.xy) / rect.zw;
      if (t.x < 0.0 || t.y < 0.0 || t.x >= 1.0 || t.y >= 1.0) return below;
      half4 above = traced.eval(clamp(t * size, float2(0.5), size - float2(0.5)));
      return above + below * (1.0 - above.a);
    }
  )")).effect;
  if (!effect) return scene;
  const auto a=projection.world_to_physical({frame_.world.x,frame_.world.y});
  const auto b=projection.world_to_physical({frame_.world.x+frame_.world.width,frame_.world.y+frame_.world.height});
  SkRuntimeShaderBuilder builder(effect);
  builder.child("scene")=scene;
  builder.child("traced")=(*image)->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,
                                                  SkSamplingOptions(SkFilterMode::kLinear));
  builder.uniform("rect")=SkV4{float(std::min(a.x,b.x)),float(std::min(a.y,b.y)),
                               float(std::abs(b.x-a.x)),float(std::abs(b.y-a.y))};
  builder.uniform("size")=SkV2{float(frame_.width),float(frame_.height)};
  auto shader=builder.makeShader();
  return shader ? shader : scene;
}
}
