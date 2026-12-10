#include "vecto/platform/environment.hpp"
#include "render_session.hpp"
#include "artwork_import.hpp"
#include "artwork_conversion.hpp"
#include "solid/render/scene.hpp"
#ifdef VECTO_GLTF_ENVIRONMENT
#include "layer_environment.hpp"
#include "solid/render/environment_presets.hpp"
#include "solid/render/runtime_files.hpp"
#endif
#include <filament/Engine.h>
#include <filament/Scene.h>
#include <filament/View.h>
#include <filament/Viewport.h>
#include <filament/Renderer.h>
#include <filament/Camera.h>
#include <filament/SwapChain.h>
#include <backend/PixelBufferDescriptor.h>
#include <utils/EntityManager.h>
#include <math/mat4.h>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>
namespace vecto::renderer::gltf {
namespace {
std::size_t driver_reservation(unsigned width,unsigned height) {
  require(width && height && width<=8192 && height<=8192,"glTF target extent exceeds 8192-pixel limit");
  // Spatial 4x F16/depth attachments scale with target size; retain the existing
  // fixed engine envelope for driver caches, shadows and transient resources.
  return (768ULL<<20)+std::size_t(width)*height*48;
}
filament::math::mat4 matrix(const core::GltfMatrix& value) {
  filament::math::mat4 out;for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c)out[c][r]=value[r*4+c];return out;
}
}
std::filesystem::path material_package_folder() {
#if defined(_WIN32)
  std::vector<wchar_t> buffer(MAX_PATH);
  for (;;) {
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), DWORD(buffer.size()));
    require(length != 0, "glTF material packages: executable path unavailable");
    if (length < buffer.size()) {
      return std::filesystem::path(std::wstring(buffer.data(), length)).parent_path() / "gltf-materials";
    }
    buffer.resize(buffer.size() * 2);
  }
#else
  return std::filesystem::read_symlink("/proc/self/exe").parent_path() / "gltf-materials";
#endif
}
std::size_t minimum_session_bytes(unsigned width,unsigned height) {
  return driver_reservation(width,height)+(64ULL<<20)+std::size_t(width)*height*28;
}
RenderSession::RenderSession(const core::GltfFrame& frame,unsigned width,unsigned height,std::shared_ptr<CanvasBridge> bridge,const core::ResourceBudget& budget)
 :width_(width),height_(height),driver_(budget.reserve(driver_reservation(width,height),"glTF engine and multisample target envelope")),
  platform_({width,height},std::move(bridge),[budget](VkDeviceSize bytes){return std::make_shared<core::ResourceBudget::Lease>(budget.reserve(bytes,"glTF render target"));}) {
  if(minimum_session_bytes(width,height)>budget.usage().limit)throw core::ResourceLimit("glTF target minimum exceeds renderer budget");
  timing_=vecto::platform::environment_set("VECTO_GLTF_TIMING");
  budget_=&budget;
  try {
    engine_=filament::Engine::Builder().backend(filament::Engine::Backend::VULKAN).platform(&platform_).build();require(engine_,"Filament Vulkan engine unavailable");
    renderer_=engine_->createRenderer();scene_=engine_->createScene();view_=engine_->createView();
    const auto entity=utils::EntityManager::get().create();camera_id_=entity.getId();camera_=engine_->createCamera(entity);camera_->setExposure(16,1.f/125,100);
    view_->setScene(scene_);view_->setCamera(camera_);view_->setViewport({0,0,width,height});
    view_->setPostProcessingEnabled(false);view_->setBlendMode(filament::View::BlendMode::TRANSLUCENT);
    filament::MultiSampleAntiAliasingOptions antialias;antialias.enabled=true;antialias.sampleCount=4;
    view_->setMultiSampleAntiAliasingOptions(antialias);
    view_->setAntiAliasing(filament::AntiAliasing::NONE);view_->setDithering(filament::Dithering::NONE);view_->setShadowType(filament::View::ShadowType::PCSS);
    filament::Renderer::ClearOptions clear;clear.clear=true;clear.discard=true;clear.clearColor={0,0,0,0};renderer_->setClearOptions(clear);
    packages_=material_package_folder();
    reference_=std::make_unique<ReferenceScene>(*engine_,*scene_,frame.source,budget,packages_);assets_=reference_->retirement_hold();
    // Budget/device refusal must unwind on this worker, never escape the driver thread.
    platform_.prepare();
    swapchain_=engine_->createSwapChain(this,filament::SwapChain::CONFIG_TRANSPARENT);engine_->flushAndWait();
  } catch(...) {cleanup();throw;}
}
RenderSession::~RenderSession() {cleanup();}
void RenderSession::cleanup() {
  if(!engine_)return;
  engine_->flushAndWait();collect_timing();
  if(timing_)std::printf("Production renderer timing: size=%ux%u gpu_samples=%llu gpu_p95_upper_ms=%.3f gpu_max_ms=%.3f evaluation_samples=%llu evaluation_p95_upper_ms=%.3f evaluation_max_ms=%.3f\n",width_,height_,static_cast<unsigned long long>(gpu_.count),gpu_.p95(),gpu_.maximum,static_cast<unsigned long long>(evaluation_.count),evaluation_.p95(),evaluation_.maximum);
  // The environment's indirect light belongs to the scene destroyed below.
  environment_.reset();
  reference_.reset();
  if(swapchain_)engine_->destroy(swapchain_);
  else platform_.release_prepared();
  if(view_)engine_->destroy(view_);
  if(scene_)engine_->destroy(scene_);
  if(camera_id_) {const auto entity=utils::Entity::import(camera_id_);engine_->destroyCameraComponent(entity);utils::EntityManager::get().destroy(entity);}
  if(renderer_)engine_->destroy(renderer_);
  filament::Engine::destroy(&engine_);assets_.reset();
}
bool RenderSession::render(const core::GltfFrame& frame,uint64_t epoch,bool capture,
    const std::vector<std::shared_ptr<const solid::CanvasTexture>>& fields,
    const std::vector<solid::SolidMaterialArtwork>& artwork) {
  collect_timing();const auto start=std::chrono::steady_clock::now();
  reference_->configure(frame.settings);
  update_environment(frame);
  reference_->visibility(frame.node_visibility);
  reference_->field_provider([this,fields](const auto& map)->filament::Texture* {
    for(const auto& texture:fields)if(texture->field_source==map && texture->external)
      return import_raw_field(platform_,*engine_,texture->external);
    return nullptr;
  });
  update_live_artwork(artwork);
  reference_->surface_materials(frame.surface_materials);
  if(frame.native_camera) {camera_->setModelMatrix(matrix(frame.camera_world));camera_->setCustomProjection(matrix(frame.projection),frame.near_plane,frame.far_plane);}
  // Displacement (SG-007): dice for this film; an explicit capture cannot wait for a settle.
  reference_->dicing(float(frame.dicing_rate),width_,height_,capture);
  reference_->seek(frame.seconds,*camera_,double(width_)/height_,frame.native_camera);
  view_->setShadowingEnabled(frame.settings.shadows);platform_.submitted(epoch);
  if(timing_)evaluation_.add(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
  if(!renderer_->beginFrame(swapchain_)) {engine_->flush();return false;}
  renderer_->render(view_);
  if(capture) {
    captured_=std::make_shared<core::ImagePixels>();captured_->width=width_;captured_->height=height_;captured_->half_rgba.resize(std::size_t(width_)*height_);
    filament::backend::PixelBufferDescriptor buffer(captured_->half_rgba.data(),captured_->half_rgba.size()*sizeof(core::HalfPixel),filament::backend::PixelDataFormat::RGBA,filament::backend::PixelDataType::HALF);
    renderer_->readPixels(0,0,width_,height_,std::move(buffer));
  }
  renderer_->endFrame();engine_->flush();return true;
}
void RenderSession::update_live_artwork(const std::vector<solid::SolidMaterialArtwork>& artwork) {
  std::vector<std::pair<std::shared_ptr<const solid::CanvasTexture>,std::uint64_t>> holds;
  std::vector<Materials::LiveArtwork> live;
  for(const auto& item:artwork) {
    if(!item.texture || !item.texture->external)continue;
    // A held texture keeps its identity; a new one (never a reused address) gets the next.
    const auto held=std::ranges::find(live_holds_,item.texture,&decltype(holds)::value_type::first);
    const auto identity=held!=live_holds_.end() ? held->second : ++next_live_identity_;
    if(std::ranges::find(holds,item.texture,&decltype(holds)::value_type::first)==holds.end())
      holds.emplace_back(item.texture,identity);
    live.push_back({item.owner.text(),std::to_string(identity),item.texture->width,item.texture->height,
        [this,texture=item.texture](bool color) {
          auto* imported=import_artwork_texture(platform_,*engine_,texture->external,texture->width,texture->height);
          // The capture is premultiplied linear Rec.709: a straight color or data slot.
          return convert_artwork(*engine_,imported,color?1u:2u,packages_);
        }});
  }
  live_holds_=std::move(holds);
  reference_->live_artwork(std::move(live));
}
void RenderSession::update_environment(const core::GltfFrame& frame) {
  if(frame.environment_preset==environment_preset_ && frame.environment_rotation==environment_rotation_)return;
#ifdef VECTO_GLTF_ENVIRONMENT
  if(!frame.environment_preset) {
    environment_.reset();
    environment_map_.reset();
    environment_charge_={};
  } else {
    if(!environment_) {
      environment_charge_=budget_->reserve(LayerEnvironment::budget_bytes,"glTF preview environment lighting");
      environment_=std::make_shared<LayerEnvironment>(*engine_,*scene_);
    }
    // A preset decodes once per session; rotating only turns the built light (LayerEnvironment).
    if(frame.environment_preset!=environment_preset_ || !environment_map_)
      environment_map_=solid::load_environment_preset(solid::solid_asset_directory(),*frame.environment_preset,
                                                      core::RenderingSpace::acescg);
    // The camera's fixed exposure (aperture 16, 1/125 s, ISO 100) scales scene light by
    // 1 / (1.2 * 16^2 * 125); the environment's radiance is relative, so lift it by the same.
    constexpr float exposure_gain=1.2f*16*16*125;
    solid::Scene lighting;
    lighting.rendering_space=core::RenderingSpace::acescg;
    lighting.environments.push_back({environment_map_,exposure_gain,float(frame.environment_rotation),false});
    environment_->update(lighting);
  }
#else
  if(frame.environment_preset)throw std::runtime_error("Environment lighting is unavailable in this build");
#endif
  environment_preset_=frame.environment_preset;
  environment_rotation_=frame.environment_rotation;
}
void RenderSession::collect_timing() {
  if(!timing_ || !renderer_)return;
  auto through=measured_frame_;
  for(const auto& frame:renderer_->getFrameInfoHistory(renderer_->getMaxFrameHistorySize()))
    if(frame.frameId>measured_frame_ && frame.gpuFrameDuration>=0) {gpu_.add(double(frame.gpuFrameDuration)/1000000);through=std::max(through,frame.frameId);}
  measured_frame_=through;
}
std::shared_ptr<const core::ImagePixels> RenderSession::read_pixels() {
  require(bool(captured_),"No final glTF frame was captured");engine_->flushAndWait();auto pixels=std::move(captured_);
  // The pinned Vulkan backend returns top-left rows. Production GPU/output
  // equivalence verifies this; an extra OpenGL-style flip inverts the result.
  return pixels;
}
}
