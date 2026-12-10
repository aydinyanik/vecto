#include "gpu_resources.hpp"
#include "production_bounds.hpp"
#include "composition_timing.hpp"
#include "vecto_paint.hpp"
#include "renderer/gltf/canvas_service.hpp"
#include "renderer/linux/linux_composition_presenter.hpp"
#include "renderer/linux/linux_vulkan_context.hpp"
#include "renderer/linux/vulkan_transfer_reuse.hpp"
#include "vecto/core/gltf_frame.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTraceMemoryDump.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <QGuiApplication>
#include <QWindow>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <array>
#include <deque>
#include <map>
#include <csignal>
#include <execinfo.h>
#include <unistd.h>
namespace vecto::gltf_probe {
namespace {
class MemoryTypes final : public SkTraceMemoryDump {
 public:
  struct Entry {std::uint64_t bytes{},purgeable{};std::string type,label;};
  std::map<std::string,Entry> entries;
  void dumpNumericValue(const char* name,const char* value,const char*,std::uint64_t amount) override {
    require(entries.size()<8192,"Memory diagnostic bound exceeded");
    if(std::string_view(value)=="size")entries[name].bytes=amount;
    if(std::string_view(value)=="purgeable_size")entries[name].purgeable=amount;
  }
  void dumpStringValue(const char* name,const char* value,const char* text) override {
    if(std::string_view(value)=="type")entries[name].type=text;
    if(std::string_view(value)=="label")entries[name].label=text;
  }
  void setMemoryBacking(const char*,const char*,const char*) override {}
  void setDiscardableMemoryBacking(const char*,const SkDiscardableMemory&) override {}
  LevelOfDetail getRequestedDetails() const override {return kObjectsBreakdowns_LevelOfDetail;}
  bool shouldDumpWrappedObjects() const override {return false;}
  void print(unsigned run) const {
    std::map<std::string,Entry> types;
    for(const auto& [name,entry]:entries) {auto& total=types[entry.type+":"+entry.label];total.bytes+=entry.bytes;total.purgeable+=entry.purgeable;}
    for(const auto& [name,total]:types)std::printf("Production resource class: run=%u type=%s bytes=%llu purgeable=%llu\n",run,name.c_str(),static_cast<unsigned long long>(total.bytes),static_cast<unsigned long long>(total.purgeable));
  }
};
}
int production_proof(int argc,char** argv) {
  if(std::getenv("VECTO_GLTF_BACKTRACE"))std::signal(SIGSEGV,[](int) {void* stack[32];const int count=backtrace(stack,32);backtrace_symbols_fd(stack,count,STDERR_FILENO);std::_Exit(139);});
  using Clock=std::chrono::steady_clock;
  std::setvbuf(stdout,nullptr,_IOLBF,0);QGuiApplication app(argc,argv);
  const auto* path=std::getenv("VECTO_GLTF_PROBE_SOURCE");require(path,"Production proof requires a glTF source");
  require(core::gltf_rendering_available(),"Production glTF provider was not linked");
  QWindow window;window.setTitle("Vecto — production glTF canvas qualification");window.resize(1920,1080);window.show();
  std::string error;auto context=renderer::linux_platform::shared_canvas_context(error);require(bool(context),error.c_str());
  const auto composition_surface=[&] {return SkSurfaces::RenderTarget(context->context.get(),skgpu::Budgeted::kYes,SkImageInfo::Make(1920,1080,kRGBA_F16_SkColorType,kPremul_SkAlphaType));};
  auto surface=composition_surface(),next_surface=composition_surface();
  require(surface && next_surface,"Production proof surface unavailable");
  // The presenter retains the last submitted snapshot. Draw into the other
  // surface so its retained image does not force a new copy-on-write target.
  // Ganesh orders reuse on the shared queue without CPU/GPU synchronization.
  const auto next_composition=[&] {std::swap(surface,next_surface);};
  const core::ResourceBudget source_budget{512ULL<<20};auto source=core::load_gltf_source(path,source_budget);
  auto frame=std::make_shared<core::GltfFrame>();frame->owner=core::make_uuid_v7();frame->source=source;frame->width=1920;frame->height=1080;
  frame->settings.scene=std::int64_t(source->default_scene);frame->settings.clip=source->clips.empty()?-1:0;
  for(std::size_t i=0;i<source->nodes.size();++i)if(source->nodes[i].camera) {frame->settings.imported_camera=std::int64_t(i);break;}
  std::vector<core::Uuid> owners{frame->owner};
  std::unique_ptr<CompositionTiming> timing;
  const auto pump=[&] {
    app.processEvents();context->context->checkAsyncWorkCompletion();if(timing)timing->poll();
    auto updates=core::poll_gltf_frames(owners);for(const auto& update:updates)require(update.error.empty(),update.error.c_str());return updates;
  };
  const auto until=[&](auto condition) {const auto end=Clock::now()+std::chrono::seconds(40);while(!condition() && Clock::now()<end) {pump();std::this_thread::sleep_for(std::chrono::milliseconds(1));}require(condition(),"Production frame deadline expired");};
  until([&]{return window.isExposed();});
  renderer::linux_platform::LinuxCompositionPresenter presenter;presenter.enable_presentation_feedback();require(presenter.initialize({.x11_window=window.winId()},{1920,1080},1),presenter.last_error().c_str());
  sk_sp<SkImage> image;
  until([&]{image=renderer::gltf::canvas_image(*surface->getCanvas(),frame,true);return bool(image);});
  // Explicit qualification capture: no readback occurs in the interactive loop below.
  const auto offline=frame->cpu_pixels();std::vector<core::HalfPixel> live(std::size_t(1920)*1080);
  require(image->readPixels(context->context.get(),SkImageInfo::Make(1920,1080,kRGBA_F16_SkColorType,kPremul_SkAlphaType),live.data(),1920*sizeof(core::HalfPixel),0,0),"Capture production GPU frame");
  require(offline && offline->half_rgba.size()==live.size(),"Exact offline glTF frame unavailable");
  double difference{};std::size_t visible{};
  for(std::size_t i=0;i<live.size();++i)for(unsigned c=0;c<4;++c) {
    difference=std::max(difference,std::abs(double(core::half_to_float(live[i][c]))-core::half_to_float(offline->half_rgba[i][c])));
    if(c==3 && core::half_to_float(live[i][c])>.5f)++visible;
  }
  require(visible>1000 && visible<live.size(),"Production reference or transparent background missing");
  double flipped_difference{},mean_difference{};
  for(unsigned y=0;y<1080;++y)for(unsigned x=0;x<1920;++x)for(unsigned c=0;c<4;++c) {
    const auto i=std::size_t(y)*1920+x,j=std::size_t(1079-y)*1920+x;
    flipped_difference=std::max(flipped_difference,std::abs(double(core::half_to_float(live[i][c]))-core::half_to_float(offline->half_rgba[j][c])));
    mean_difference+=std::abs(double(core::half_to_float(live[i][c]))-core::half_to_float(offline->half_rgba[i][c]));
  }
  std::printf("Production parity diagnostic: max=%.6f flipped_max=%.6f mean=%.6f\n",difference,flipped_difference,mean_difference/(live.size()*4));
  require(difference<.02,"Production GPU and final-output pixels disagree");
  std::printf("Production output equivalence: max_linear_difference=%.6f visible_pixels=%zu\n",difference,visible);
  auto second=std::make_shared<core::GltfFrame>(*frame);second->owner=core::make_uuid_v7();owners.push_back(second->owner);
  for(auto& light:second->settings.lights)light.enabled=true;
  sk_sp<SkImage> second_image;until([&]{second_image=renderer::gltf::canvas_image(*surface->getCanvas(),second,true);return bool(second_image);});
  auto paint=std::make_unique<VectoPaint>(true);timing=std::make_unique<CompositionTiming>(context);
  const auto percentile=[](std::vector<double> values) {require(!values.empty(),"Missing performance samples");std::sort(values.begin(),values.end());return values[(values.size()*95-1)/100];};
  // Warm fixed resources, then compare identical paint/present paths. No reference
  // request changes occur here; rendering counters prove cached paint stays cached.
  std::array<double,2> baseline{};
  const auto before_a=renderer::gltf::canvas_frame_status(frame->owner),before_b=renderer::gltf::canvas_frame_status(second->owner);
  for(unsigned cached=0;cached<2;++cached) {
    auto samples=std::make_shared<std::vector<double>>();
    for(unsigned i=0;i<150;++i) {
      until([&]{return !presenter.presentation_pending();});
      const auto begin=Clock::now();next_composition();auto* canvas=surface->getCanvas();canvas->clear(SK_ColorTRANSPARENT);
      if(cached) {image=renderer::gltf::canvas_image(*canvas,frame,true);canvas->drawImageRect(image,SkRect::MakeXYWH(0,0,960,1080),SkSamplingOptions());}
      paint->edit();paint->draw(*canvas,context->context.get(),1920);
      const auto measured=timing->begin(begin,[samples,i](double total,double) {if(i>=30)samples->push_back(total);});
      context->context->flush();require(context->context->submit(GrSyncCpu::kNo),"Submit cached paint baseline");
      require(presenter.submit_composed_image(surface->makeImageSnapshot()),presenter.last_error().c_str());timing->end(measured);
      while(presenter.presentation_pending()) {pump();require(presenter.retry_pending_presentation(),presenter.last_error().c_str());std::this_thread::sleep_for(std::chrono::milliseconds(1));}
      until([&]{const auto status=presenter.poll_presentation_feedback();return status.submitted && status.completed==status.submitted;});
    }
    until([&]{return samples->size()==120;});baseline[cached]=percentile(*samples);
  }
  const auto after_a=renderer::gltf::canvas_frame_status(frame->owner),after_b=renderer::gltf::canvas_frame_status(second->owner);
  require(before_a.rendered==after_a.rendered && before_b.rendered==after_b.rendered,"Paint-only edits rerendered glTF");
  std::printf("Production cached paint: samples=120 no_reference_gpu_finished_p95_ms=%.3f cached_reference_gpu_finished_p95_ms=%.3f overhead_ms=%.3f gltf_renders=0\n",baseline[0],baseline[1],baseline[1]-baseline[0]);
  const unsigned repeats=std::getenv("VECTO_GLTF_PRODUCTION_STRESS")?10:1;
  const unsigned duration=std::getenv("VECTO_GLTF_PRODUCTION_STRESS")?60:3;
  std::size_t first_device{},first_skia{},first_ledger{};
  unsigned repeat{},warmup{},stable_warmups{},scripted{};bool warmed=false;
  std::array<std::uint64_t,2> last_request{after_a.requested,after_b.requested};
  const auto surface_generation=presenter.metrics().generation;
  while(repeat<repeats) {
    const unsigned interval=warmed?16:(warmup%2?16:1);
    const unsigned segment_seconds=warmed?duration:(warmup%2?20:3);
    struct Request {Clock::time_point begin;unsigned input;bool gpu{},visible{};};
    using Key=std::pair<unsigned,std::uint64_t>;
    struct Samples {std::vector<double> completion,gpu,causal,visible;std::map<Key,Request> requests;std::vector<std::array<double,2>> paired;};
    auto samples=std::make_shared<Samples>();
    struct Present {std::uint64_t id;std::array<Key,2> keys;};
    std::deque<Present> presents;
    const auto observe=[&] {
      const auto status=presenter.poll_presentation_feedback();
      require(status.result==VK_SUCCESS || status.result==VK_NOT_READY || status.result==VK_TIMEOUT,"Presentation feedback unavailable");
      while(!presents.empty() && presents.front().id<=status.completed) {
        for(const auto& key:presents.front().keys)if(auto it=samples->requests.find(key);it!=samples->requests.end() && !it->second.visible) {
          it->second.visible=true;samples->visible.push_back(std::chrono::duration<double,std::milli>(Clock::now()-it->second.begin).count());
        }
        presents.pop_front();
      }
    };
    std::vector<double> cpu;const auto start=Clock::now();auto next=start;unsigned frames{},published{},stale{},inputs{};
    auto a=std::make_shared<core::GltfFrame>(*frame),b=std::make_shared<core::GltfFrame>(*second);
    bool dirty=false;
    const auto tick=[&](bool generate) {
      const auto updates=pump();published+=unsigned(updates.size());dirty|=!updates.empty();observe();
      if(presenter.presentation_pending())require(presenter.retry_pending_presentation(),presenter.last_error().c_str());
      const auto now=Clock::now();
      if(generate && now>=next) {
        a=std::make_shared<core::GltfFrame>(*frame);b=std::make_shared<core::GltfFrame>(*second);
        a->seconds=std::fmod(double(scripted+1)/30,10.);b->seconds=std::fmod(double(((scripted+1)*37)%600)/60.,10.);
        b->settings.lights[0].yaw=-125+30*std::sin(double(scripted+1)/30);b->settings.shadow_softness=.5+std::abs(std::sin(double(scripted+1)/60));
        auto* canvas=surface->getCanvas();
        image=renderer::gltf::canvas_image(*canvas,a,true);second_image=renderer::gltf::canvas_image(*canvas,b,true);
        const std::array state{renderer::gltf::canvas_frame_status(a->owner),renderer::gltf::canvas_frame_status(b->owner)};
        samples->paired.push_back({-1.,-1.});
        for(unsigned i=0;i<2;++i) {require(state[i].requested==last_request[i]+1,"Fixed-size glTF worker generation changed");last_request[i]=state[i].requested;require(samples->requests.size()<8192,"Request correlation bound exceeded");samples->requests.try_emplace(Key{i,state[i].requested},Request{now,inputs});}
        if(inputs%12==0)paint->edit();
        ++inputs;++scripted;dirty=true;next=now+std::chrono::milliseconds(interval);
      }
      // Match the presenter's interactive admission before recording external
      // composition: keep generating inputs while the previous GPU work retires.
      if(dirty && !presenter.presentation_pending() && samples->completion.size()==cpu.size()) {
        const auto begin=Clock::now();
        // The timing fence may finish after pump's earlier Ganesh poll. Release
        // its completed buffer references before recording the next composition.
        context->context->checkAsyncWorkCompletion();
        next_composition();auto* canvas=surface->getCanvas();canvas->clear(SK_ColorTRANSPARENT);
        image=renderer::gltf::canvas_image(*canvas,a,true);second_image=renderer::gltf::canvas_image(*canvas,b,true);
        const std::array state{renderer::gltf::canvas_frame_status(a->owner),renderer::gltf::canvas_frame_status(b->owner)};
        const std::array<Key,2> keys{{{0,state[0].accepted},{1,state[1].accepted}}};
        for(const auto& value:state)if(value.accepted!=value.requested)++stale;
        if(image)canvas->drawImageRect(image,SkRect::MakeXYWH(0,0,960,1080),SkSamplingOptions());
        if(second_image)canvas->drawImageRect(second_image,SkRect::MakeXYWH(960,0,960,1080),SkSamplingOptions());
        paint->draw(*canvas,context->context.get(),1920);
        const auto timed=timing->begin(begin,[samples,keys,begin](double total,double gpu) {
          require(samples->completion.size()<16384,"Production timing sample bound exceeded");samples->completion.push_back(total);samples->gpu.push_back(gpu);
          for(const auto& key:keys)if(auto it=samples->requests.find(key);it!=samples->requests.end() && !it->second.gpu) {
            it->second.gpu=true;const auto elapsed=std::chrono::duration<double,std::milli>(begin-it->second.begin).count()+total;
            samples->causal.push_back(elapsed);samples->paired.at(it->second.input).at(key.first)=elapsed;
          }
        });
        context->context->flush();require(context->context->submit(GrSyncCpu::kNo),"Submit measured production composition");
        const auto status=presenter.poll_presentation_feedback();
        require(presenter.submit_composed_image(surface->makeImageSnapshot()),presenter.last_error().c_str());timing->end(timed);
        require(presents.size()<64,"Presentation correlation bound exceeded");presents.push_back({status.submitted+1,keys});
        cpu.push_back(std::chrono::duration<double,std::milli>(Clock::now()-begin).count());++frames;dirty=false;
      }
    };
    while(Clock::now()-start<std::chrono::seconds(segment_seconds)) {tick(true);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    // Stop generating, then drain the latest requests and every submitted present.
    const auto drained=[&] {const auto x=renderer::gltf::canvas_frame_status(a->owner),y=renderer::gltf::canvas_frame_status(b->owner);return x.accepted==x.requested && y.accepted==y.requested && !dirty && !presenter.presentation_pending() && presents.empty() && samples->completion.size()==cpu.size();};
    const auto deadline=Clock::now()+std::chrono::seconds(10);
    do {tick(false);std::this_thread::sleep_for(std::chrono::milliseconds(1));}while(!drained() && Clock::now()<deadline);
    require(drained(),"Request/presentation tail did not drain");require(published>0,"Production reference frames stopped publishing");
    require(!samples->gpu.empty() && *std::max_element(samples->gpu.begin(),samples->gpu.end())>0,"Composition GPU timestamps unavailable");
    const auto resources=presenter.resources();const auto ledger_used=renderer::gltf::canvas_budget_usage().used;
    MemoryTypes memory;context->context->dumpMemoryStatistics(&memory);memory.print(warmed?repeat+1:0);
    require(presenter.metrics().generation==surface_generation,"Fixed-size native surfaces were recreated");
    if(!warmed) {
      // Exercise both burst coalescing and normal accepted-frame turnover. Never
      // purge caches or reset the admission ledger to manufacture a plateau.
      ++warmup;
      stable_warmups=(warmup>1 && resources.local_video_bytes==first_device && resources.skia_cache_bytes==first_skia && ledger_used==first_ledger)?stable_warmups+1:1;
      first_device=resources.local_video_bytes;first_skia=resources.skia_cache_bytes;first_ledger=ledger_used;
      std::printf("Production warmup: segment=%u seconds=%u input_interval_ms=%u stable_segments=%u device_bytes=%llu skia_bytes=%zu ledger_bytes=%zu\n",warmup,segment_seconds,interval,stable_warmups,static_cast<unsigned long long>(first_device),first_skia,first_ledger);
      warmed=warmup>=4 && stable_warmups>=3;
      require(warmed || warmup<6,"Asynchronous cache warmup did not stabilize within six segments (69 seconds plus bounded drains)");
      continue;
    }
    std::printf("Production composition timing: run=%u samples=%zu frame_to_gpu_finished_p95_ms=%.3f composition_queue_p95_ms=%.3f\n",repeat+1,samples->completion.size(),percentile(samples->completion),percentile(samples->gpu));
    std::printf("Production correlation: run=%u generated_requests=%zu gpu_completed_requests=%zu presented_requests=%zu coalesced_before_composition=%zu not_presented=%zu stale_reference_draws=%u reference_draws=%u request_to_gpu_finished_p95_ms=%.3f request_to_observed_fifo_present_p95_ms=%.3f unresolved_tail=0\n",repeat+1,samples->requests.size(),samples->causal.size(),samples->visible.size(),samples->requests.size()-samples->causal.size(),samples->requests.size()-samples->visible.size(),stale,frames*2,percentile(samples->causal),percentile(samples->visible));
    std::vector<double> paired;for(const auto& pair:samples->paired)if(pair[0]>=0 && pair[1]>=0)paired.push_back(std::max(pair[0],pair[1]));
    require(samples->requests.size()==inputs*2,"Generated request accounting mismatch");
    std::printf("Production paired input: run=%u generated=%u both_references_completed=%zu coalesced_pair=%zu request_to_both_gpu_finished_p95_ms=%.3f\n",repeat+1,inputs,paired.size(),inputs-paired.size(),percentile(paired));
    std::printf("Production repetition: run=%u references=2 lights=1+3 frames=%u publications=%u cpu_p95_ms=%.3f cpu_max_ms=%.3f device_bytes=%llu skia_bytes=%zu\n",repeat+1,frames,published,percentile(cpu),*std::max_element(cpu.begin(),cpu.end()),static_cast<unsigned long long>(resources.local_video_bytes),resources.skia_cache_bytes);

    require(resources.local_video_bytes==first_device && resources.skia_cache_bytes==first_skia && ledger_used==first_ledger,"Fixed-size resources grew after warmup");
    require(percentile(paired)<=16.7,"Correlated total interactive GPU completion p95 exceeds 16.7 ms");
    ++repeat;
  }
  timing.reset();renderer::gltf::shutdown_canvas();image.reset();second_image.reset();
  if(!std::getenv("VECTO_GLTF_PRODUCTION_STRESS"))production_bounds(*surface->getCanvas(),*context->context,frame);
  surface.reset();next_surface.reset();paint.reset();
  const auto metrics=presenter.shutdown();require(metrics.interactive_readbacks==0,"Production interactive path read pixels");
  context->context->flushAndSubmit(GrSyncCpu::kYes);context->context->checkAsyncWorkCompletion();context.reset();
  auto& transfers=renderer::linux_platform::TransferMemoryPool::shared();transfers.release_kept();
  require(!transfers.usage().used && !transfers.usage().kept,"Production diagnostic transfer buffers survived teardown");
  const auto ledger=renderer::gltf::canvas_budget_usage();require(ledger.used==0,"Production glTF allocation survived retirement");
  std::printf("Production ledger: limit=%zu peak=%zu retired=%zu\n",ledger.limit,ledger.peak,ledger.used);
  std::puts("Success: production glTF canvas, two references, authored light edits and final output.");return 0;
}
}
