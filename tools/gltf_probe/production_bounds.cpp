#include "production_bounds.hpp"
#include "gpu_resources.hpp"
#include "renderer/gltf/canvas_service.hpp"
#include "renderer/gltf/frame_platform.hpp"
#include "renderer/skia_layer_3d_sources.hpp"
#include "vecto/core/gltf_frame.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include <filament/Engine.h>
#include <QCoreApplication>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
namespace vecto::gltf_probe {
namespace {
std::array<double,4> bounds(GrDirectContext& context,const sk_sp<SkImage>& image) {
  const auto w=image->width(),h=image->height();std::vector<core::HalfPixel> pixels(std::size_t(w)*h);
  require(image->readPixels(&context,SkImageInfo::Make(w,h,kRGBA_F16_SkColorType,kPremul_SkAlphaType),pixels.data(),w*sizeof(core::HalfPixel),0,0),"Capture quality framing");
  std::array<double,4> result{1,1,0,0};
  for(int y=0;y<h;++y)for(int x=0;x<w;++x)if(core::half_to_float(pixels[std::size_t(y)*w+x][3])>.5f) {
    result[0]=std::min(result[0],double(x)/w);result[1]=std::min(result[1],double(y)/h);
    result[2]=std::max(result[2],double(x+1)/w);result[3]=std::max(result[3],double(y+1)/h);
  }
  require(result[2]>result[0] && result[3]>result[1],"Quality capture has no artwork");return result;
}
}
void production_bounds(SkCanvas& canvas,GrDirectContext& context,std::shared_ptr<const core::GltfFrame> source) {
  using Clock=std::chrono::steady_clock;
  auto frame=std::make_shared<core::GltfFrame>(*source);frame->owner=core::make_uuid_v7();frame->width=3072;frame->height=1728;
  std::array owners{frame->owner};sk_sp<SkImage> image;
  const auto wait=[&](auto condition) {
    const auto deadline=Clock::now()+std::chrono::seconds(40);
    while(!condition()) {
      require(Clock::now()<deadline,"Idle refinement deadline expired");QCoreApplication::processEvents();context.checkAsyncWorkCompletion();
      for(const auto& update:core::poll_gltf_frames(owners))require(update.error.empty(),update.error.c_str());
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  };
  wait([&]{image=renderer::gltf::canvas_image(canvas,frame,true);return bool(image);});
  require(image->width()==2048 && image->height()==1152,"Interaction preview exceeded cap or changed aspect");
  core::ImagePixels readiness;readiness.external=frame;
  require(!core::gltf_frame_ready(readiness),"Reduced preview entered completed-frame cache");
  const auto preview_bounds=bounds(context,image);
  wait([&]{image=renderer::gltf::canvas_image(canvas,frame,true);return image && image->width()==3072;});
  require(core::gltf_frame_ready(readiness),"Idle full-resolution frame remained provisional");
  require(image->height()==1728,"Idle refinement changed aspect");const auto idle_bounds=bounds(context,image);
  for(unsigned axis=0;axis<4;++axis)require(std::abs(preview_bounds[axis]-idle_bounds[axis])<.003,"Quality change moved camera framing");
  const auto full=frame->cpu_pixels();require(full && full->width==3072 && full->height==1728,"Final output did not retain requested size");
  auto oversized=*frame;oversized.width=8193;bool refused=false;
  try {(void)oversized.cpu_pixels();}catch(const std::exception& error) {refused=std::string(error.what()).find("8192")!=std::string::npos;}
  require(refused,"Oversized target did not refuse predictably");
  auto costly=*frame;costly.width=costly.height=8192;refused=false;
  try {(void)costly.cpu_pixels();}catch(const core::ResourceLimit&) {refused=true;}
  require(refused,"Over-budget target did not refuse nonfatally");
  // Native GLTF-3D supersedes the original flat-reference layer exclusion.
  // Indexing must retain the evaluated mesh source, without baking a raster card.
  core::EvaluatedScene scene;scene.items.emplace_back();auto pixels=std::make_shared<core::ImagePixels>();pixels->external=frame;scene.items.back().image_pixels=pixels;
  auto layers=std::make_shared<core::Layer3DScene>();layers->layers.emplace_back();layers->layers.back().participants.emplace_back();
  auto& participant=layers->layers.back().participants.back();participant.id.kind=core::Layer3DParticipantKind::gltf_mesh;participant.id.intent_owner=frame->owner;participant.items={0};scene.layers_3d=layers;
  const auto indexed=renderer::index_layer_3d_sources(scene);
  require(indexed && indexed->scene.layers_3d==layers && indexed->scene.items.size()==1 &&
      indexed->scene.items.front().image_pixels->external==frame && indexed->raster_scene.items.empty() && !indexed->raster_scene.layers_3d,
      "Evaluated glTF 3D Layer source was lost or baked into raster artwork");
  image.reset();renderer::gltf::shutdown_canvas();context.flushAndSubmit(GrSyncCpu::kYes);context.checkAsyncWorkCompletion();require(renderer::gltf::canvas_budget_usage().used==0,"Refinement/refusal retained budget");
  frame=std::make_shared<core::GltfFrame>(*source);frame->owner=owners[0];frame->width=frame->height=8192;
  wait([&]{image=renderer::gltf::canvas_image(canvas,frame,true);return bool(image);});
  bool diagnostic=false;const auto refusal_deadline=Clock::now()+std::chrono::seconds(10);
  while(!diagnostic && Clock::now()<refusal_deadline) {
    QCoreApplication::processEvents();context.checkAsyncWorkCompletion();
    for(const auto& update:core::poll_gltf_frames(owners))if(update.error.find("idle refinement unavailable")!=std::string::npos)diagnostic=true;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  require(diagnostic && renderer::gltf::canvas_image(canvas,frame,true)->width()==2048,"Refused idle frame lost preview or diagnostic");
  readiness.external=frame;require(core::gltf_frame_ready(readiness),"Terminal refinement refusal remained permanently pending");
  // A relevant revision resets the one-attempt refusal and can converge again.
  frame=std::make_shared<core::GltfFrame>(*frame);frame->width=3072;frame->height=1728;
  wait([&]{image=renderer::gltf::canvas_image(canvas,frame,true);return image && image->width()==3072;});
  image.reset();renderer::gltf::shutdown_canvas();context.flushAndSubmit(GrSyncCpu::kYes);context.checkAsyncWorkCompletion();
  require(renderer::gltf::canvas_budget_usage().used==0,"Refusal recovery retained budget");
  // Actual target admission fails after one prepared image, before any driver submission.
  const core::ResourceBudget budget{32ULL<<20};core::ResourceBudget::Lease blocker;unsigned allocations{};
  renderer::gltf::FramePlatform platform({16,16},{},[&](VkDeviceSize bytes) {
    auto lease=std::make_shared<core::ResourceBudget::Lease>(budget.reserve(bytes,"partial target proof"));
    if(++allocations==1)blocker=budget.reserve(budget.usage().limit-budget.usage().used,"occupy remaining capacity");return lease;
  });
  auto* engine=filament::Engine::Builder().backend(filament::Engine::Backend::VULKAN).platform(&platform).build();require(engine,"Admission proof engine unavailable");
  refused=false;try {platform.prepare();}catch(const core::ResourceLimit&) {refused=true;}
  platform.release_prepared();filament::Engine::destroy(&engine);blocker.reset();
  require(refused && allocations==1 && budget.usage().used==0,"Partial target refusal failed to unwind");
  std::puts("Production bounds: preview=2048x1152 idle=3072x1728 framing_stable=1 over_budget_refused=1 oversize_refused=1 idle_refusal_diagnostic=1 revision_recovered=1 partial_target_unwound=1 evaluated_layer_refused=1 retired_bytes=0");
}
}
