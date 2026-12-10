#include "vecto/platform/environment.hpp"
#include "layer_preview.hpp"
#include "layer_session.hpp"
#include "canvas_bridge.hpp"
#include "solid/render/solid_frame_input.hpp"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>
namespace vecto::renderer::gltf {
struct LayerPreview::State final {
  core::ResourceBudget budget;
  std::function<void()> notify;
  const bool latency_trace{vecto::platform::environment_set("VECTO_FILAMENT_LATENCY_TRACE")};
  void trace(const char* stage,std::uint64_t epoch) const {
    if(latency_trace)std::fprintf(stderr,"Filament latency stage=%s preview=%p request=%llu at_us=%lld\n",stage,static_cast<const void*>(this),
      static_cast<unsigned long long>(epoch),static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()));
  }
  // Only the UI allocates/retires exporters. The worker imports the selected target.
  std::shared_ptr<CanvasBridge> target,shown_bridge;
  std::vector<std::shared_ptr<CanvasBridge>> bridges;
  unsigned width{},height{};
  std::mutex mutex;std::condition_variable wake;
  std::shared_ptr<const solid::SolidFrameInput> pending,resize_frame;
  std::uint64_t resize_epoch{};
  std::uint64_t requested{},shown{};bool stopping{},busy{},rebinding{};std::atomic<bool> done{};
  std::shared_ptr<const solid::SolidFrameInput> last; // the last view frame rendered
  std::string error,notice;std::jthread thread;
  sk_sp<SkImage> image;
  // Catcher shadow sources of rendered frames by request epoch, until a newer frame is
  // shown; pump() adopts the entry of the shown epoch with its image.
  std::vector<std::pair<std::uint64_t,std::shared_ptr<const solid::CatcherShadowSet>>> shadow_frames;
  std::shared_ptr<const solid::CatcherShadowSet> shown_shadows;
  void stash_shadows(std::uint64_t epoch,const std::shared_ptr<const solid::CatcherShadowSet>& shadows) {
    const std::lock_guard lock(mutex);
    std::erase_if(shadow_frames,[&](const auto& frame){return frame.first==epoch;});
    // Frames that never show are dropped once a newer one is shown; bound them meanwhile.
    if(shadow_frames.size()>=16)shadow_frames.erase(shadow_frames.begin());
    shadow_frames.emplace_back(epoch,shadows);
  }
  std::shared_ptr<CanvasBridge> make_bridge(unsigned w,unsigned h) {
    auto bridge=std::make_shared<CanvasBridge>(VkExtent2D{w,h},[b=budget](VkDeviceSize bytes){return std::make_shared<core::ResourceBudget::Lease>(b.reserve(bytes,"native layer bridge"));});
    bridges.push_back(bridge);return bridge;
  }
  State(unsigned w,unsigned h,const core::ResourceBudget& b,std::function<void()> ready):budget(b),notify(std::move(ready)),width(w),height(h) {
    target=make_bridge(w,h);
    thread=std::jthread([this,w,h,bridge=target]() mutable {
      try {
        LayerSession session(w,h,bridge,budget);bool in_flight=false;std::uint64_t completed{};
        // Displacement (SG-007): diced meshes finished off this thread; draw the last view
        // frame again under a new request unless a newer frame already waits.
        session.geometry_ready([this] {
          const std::lock_guard lock(mutex);
          if(stopping || pending || !last)return;
          pending=last;++requested;wake.notify_one();
        });
        for(;;){
          std::shared_ptr<const solid::SolidFrameInput> frame;std::uint64_t epoch{};
          std::shared_ptr<CanvasBridge> replacement;unsigned next_width{},next_height{};
          {std::unique_lock lock(mutex);session.request(requested);
            if(in_flight && session.completed()!=completed){in_flight=false;busy=false;rebinding=false;if(notify)notify();}
            if(stopping && !in_flight && !session.pending())break;
            if(!stopping && !in_flight && !session.pending() && target!=bridge){
              replacement=target;next_width=width;next_height=height;busy=true;frame=std::move(resize_frame);epoch=resize_epoch;
            }else if(!stopping && resize_frame && !in_flight && target==bridge && session.can_render()){
              frame=std::move(resize_frame);epoch=resize_epoch;busy=true;
            }else if(!stopping && pending && !in_flight && target==bridge &&
                     pending->width==width && pending->height==height && session.can_render()){
              frame=std::move(pending);epoch=requested;busy=true;
              // A view frame is drawn again when its diced meshes are ready (SG-007).
              last=frame->primary_region || frame->raster_batch || frame->region_depth?nullptr:frame;
            }
            if (!frame && !replacement) {
              if (!stopping && !pending && !resize_frame && !in_flight && !session.pending() &&
                  target == bridge && !rebinding) {
                wake.wait(lock, [&] { return stopping || pending || resize_frame || target != bridge; });
              } else {
                // Poll only while work or a target handoff awaits an unnotified transition.
                wake.wait_for(lock, std::chrono::milliseconds(1));
              }
              continue;
            }
          }
          if(replacement){session.resize(next_width,next_height,replacement);bridge=std::move(replacement);}
          trace("dispatch",epoch);completed=session.completed();
          const auto shadows=[this,epoch](const auto& sources){stash_shadows(epoch,sources);};
          const bool rendered=session.render(*frame,epoch,shadows);
          {
            const std::lock_guard lock(mutex);
            notice=session.dicing_notice();
          }
          if(rendered)in_flight=true;
          else {const std::lock_guard lock(mutex);busy=false;if(rebinding && !stopping)resize_frame=std::move(frame);else if(!pending && !stopping)pending=std::move(frame);}
        }
      } catch(const std::exception& e){const std::lock_guard lock(mutex);error=e.what();}
      done=true;
    });
  }
  void consume() {for(const auto& bridge:bridges)if(!bridge->imports_destroyed())bridge->consume(requested);}
  void retire() {
    std::erase_if(bridges,[&](const auto& bridge){
      if(!bridge->imports_destroyed() || (!done && (bridge==target || bridge==shown_bridge)))return false;
      bridge->retire();return true;
    });
  }
};
LayerPreview::LayerPreview(unsigned w,unsigned h,const core::ResourceBudget& b,std::function<void()> ready):state_(std::make_unique<State>(w,h,b,std::move(ready))){}
LayerPreview::~LayerPreview(){stop();while(!state_->done){state_->consume();std::this_thread::sleep_for(std::chrono::milliseconds(1));}state_->thread.join();for(const auto& bridge:state_->bridges)if(!bridge->imports_destroyed())bridge->destroy_imports();state_->retire();}
void LayerPreview::submit(std::shared_ptr<const solid::SolidFrameInput> frame){auto& s=*state_;const std::lock_guard lock(s.mutex);s.pending=std::move(frame);++s.requested;s.trace("request",s.requested);s.wake.notify_one();}
void LayerPreview::stop(){auto& s=*state_;const std::lock_guard lock(s.mutex);s.stopping=true;s.pending.reset();s.wake.notify_one();}
bool LayerPreview::stopped()const{return state_->done;}
std::string LayerPreview::error()const{const std::lock_guard lock(state_->mutex);return state_->error;}
std::string LayerPreview::notice()const{const std::lock_guard lock(state_->mutex);return state_->notice;}
bool LayerPreview::ready()const{return state_->shown && state_->shown==state_->requested;}
sk_sp<SkImage> LayerPreview::image()const{return state_->image;}
std::shared_ptr<const solid::CatcherShadowSet> LayerPreview::catcher_shadows()const{return state_->shown_shadows;}
bool LayerPreview::pump(){
  auto& s=*state_;s.consume();bool changed{};
  const auto accepted=s.target->accepted_request();
  if(accepted && accepted!=s.shown){
    s.trace("pump",accepted);s.image=s.target->image();s.shown_bridge=s.target;s.shown=accepted;changed=true;
    const std::lock_guard lock(s.mutex);
    const auto found=std::ranges::find(s.shadow_frames,accepted,&std::pair<std::uint64_t,std::shared_ptr<const solid::CatcherShadowSet>>::first);
    s.shown_shadows=found!=s.shadow_frames.end()?found->second:nullptr;
    std::erase_if(s.shadow_frames,[&](const auto& frame){return frame.first<accepted;});
  }
  s.retire();
  {const std::lock_guard lock(s.mutex);
    // Coalesce changing crops until the previous producer completes. At most one
    // replacement target and one retained ready image can accompany the live target.
    if(!s.stopping && !s.done && !s.busy && !s.rebinding && s.pending &&
       (s.pending->width!=s.width || s.pending->height!=s.height)){
      s.target=s.make_bridge(s.pending->width,s.pending->height);
      s.width=s.pending->width;s.height=s.pending->height;s.resize_frame=std::move(s.pending);s.resize_epoch=s.requested;s.busy=true;s.rebinding=true;s.wake.notify_one();
    }
  }
  return changed;
}
}
