#include "participant_capture.hpp"
#include "geometry.hpp"
#include <filament/Camera.h>
#include <filament/Engine.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/RenderableManager.h>
#include <filament/Renderer.h>
#include <filament/RenderTarget.h>
#include <filament/Scene.h>
#include <filament/Texture.h>
#include <filament/TextureSampler.h>
#include <filament/View.h>
#include <filament/Viewport.h>
#include <utils/EntityManager.h>
#include <fstream>
#include <limits>
#include <iterator>
#include <stdexcept>
#include <vector>
namespace vecto::renderer::gltf {
namespace {
using namespace filament;
void require_capture(bool ok,const char* reason){if(!ok)throw std::runtime_error(reason);}
}
struct ParticipantCapture::State final {
  Engine& engine;core::ResourceBudget budget;core::ResourceBudget::Lease lease;
  View* capture{};View* packed{};View* clear{};
  // Region depth (GS-007): the visible meshes with Receive Shadows off (layer 2) drawn again
  // into their own depth, which the pack compares with the nearest surface's.
  View* mask{};Texture* mask_depth{};RenderTarget* mask_target{};bool excluded{};Scene* pack_scene{};Scene* clear_scene{};Material* material{};Material* clear_material{};MaterialInstance* instance{};MaterialInstance* clear_instance{};
  Texture* color{};Texture* depth{};RenderTarget* target{};
  std::unique_ptr<Geometry> quad;utils::Entity entity,clear_entity;unsigned width{},height{};
  State(Engine& e,const core::ResourceBudget& b):engine(e),budget(b){}
  void clear_targets(){if(capture)capture->setRenderTarget(nullptr);if(clear)clear->setRenderTarget(nullptr);if(target)engine.destroy(target);target=nullptr;
    if(mask)mask->setRenderTarget(nullptr);if(mask_target)engine.destroy(mask_target);mask_target=nullptr;if(mask_depth)engine.destroy(mask_depth);mask_depth=nullptr;
    if(color)engine.destroy(color);color=nullptr;if(depth)engine.destroy(depth);depth=nullptr;}
  ~State(){clear_targets();if(entity){if(pack_scene)pack_scene->remove(entity);engine.destroy(entity);utils::EntityManager::get().destroy(entity);}
    if(clear_entity){if(clear_scene)clear_scene->remove(clear_entity);engine.destroy(clear_entity);utils::EntityManager::get().destroy(clear_entity);}
    quad.reset();if(mask)engine.destroy(mask);if(clear)engine.destroy(clear);if(clear_scene)engine.destroy(clear_scene);if(clear_instance)engine.destroy(clear_instance);if(clear_material)engine.destroy(clear_material);if(capture)engine.destroy(capture);if(packed)engine.destroy(packed);if(pack_scene)engine.destroy(pack_scene);
    if(instance)engine.destroy(instance);if(material)engine.destroy(material);}
};
ParticipantCapture::ParticipantCapture(filament::Engine& engine,filament::Scene& scene,filament::Camera& camera,
    const core::ResourceBudget& budget,const std::filesystem::path& packages):state_(std::make_unique<State>(engine,budget)) {
  auto& s=*state_;std::ifstream stream(packages/"primary_capture.filamat",std::ios::binary);
  require_capture(bool(stream),"Participant capture material package missing");
  std::vector<char> bytes((std::istreambuf_iterator<char>(stream)),{});
  s.material=Material::Builder().package(bytes.data(),bytes.size()).build(engine);require_capture(s.material,"Participant capture material failed");
  s.instance=s.material->createInstance();require_capture(s.instance,"Participant capture material instance failed");
  s.instance->setParameter("linearDepth",0.f);s.instance->setParameter("nearDepth",0.f);
  s.instance->setParameter("farDepth",0.f);s.instance->setParameter("orthographic",0.f);s.instance->setParameter("excluded",0.f);
  std::ifstream clear_stream(packages/"primary_clear.filamat",std::ios::binary);require_capture(bool(clear_stream),"Participant clear material package missing");
  std::vector<char> clear_bytes((std::istreambuf_iterator<char>(clear_stream)),{});
  s.clear_material=Material::Builder().package(clear_bytes.data(),clear_bytes.size()).build(engine);require_capture(s.clear_material,"Participant clear material failed");
  s.clear_instance=s.clear_material->createInstance();require_capture(s.clear_instance,"Participant clear instance failed");
  s.capture=engine.createView();s.packed=engine.createView();s.clear=engine.createView();s.mask=engine.createView();
  s.pack_scene=engine.createScene();s.clear_scene=engine.createScene();
  require_capture(s.capture && s.packed && s.clear && s.mask && s.pack_scene && s.clear_scene,"Participant capture views unavailable");
  // TRANSLUCENT views force a color-only final blit and lose the custom depth
  // attachment. The transparent swapchain already preserves RGBA alpha; these
  // internal views replace their targets directly, including signed/packed data.
  for(auto* view:{s.capture,s.packed,s.clear,s.mask}) {
    view->setCamera(&camera);view->setPostProcessingEnabled(false);view->setBlendMode(View::BlendMode::OPAQUE);
    view->setAntiAliasing(AntiAliasing::NONE);view->setDithering(Dithering::NONE);
  }
  s.capture->setDynamicLightingOptions(.0001f,std::numeric_limits<float>::max());
  s.capture->setScene(&scene);s.packed->setScene(s.pack_scene);s.clear->setScene(s.clear_scene);
  s.mask->setScene(&scene);s.mask->setVisibleLayers(0xff,0x2);s.mask->setShadowingEnabled(false);
  core::GltfPrimitive primitive;primitive.vertices.resize(4);primitive.indices={0,1,2,0,2,3};
  primitive.vertices[0].position={-1,-1,0};primitive.vertices[1].position={1,-1,0};
  primitive.vertices[2].position={1,1,0};primitive.vertices[3].position={-1,1,0};
  for(auto& vertex:primitive.vertices)vertex.normal={0,0,1};
  s.quad=std::make_unique<Geometry>(engine,primitive,2);s.entity=utils::EntityManager::get().create();
  RenderableManager::Builder(1).boundingBox({{0,0,0},{1,1,.01f}}).culling(false).castShadows(false).receiveShadows(false)
      .geometry(0,RenderableManager::PrimitiveType::TRIANGLES,s.quad->vertices(),s.quad->triangles(),0,s.quad->triangle_indices()).material(0,s.instance).build(engine,s.entity);
  s.pack_scene->addEntity(s.entity);
  s.clear_entity=utils::EntityManager::get().create();
  RenderableManager::Builder(1).boundingBox({{0,0,0},{1,1,.01f}}).culling(false).castShadows(false).receiveShadows(false)
      .geometry(0,RenderableManager::PrimitiveType::TRIANGLES,s.quad->vertices(),s.quad->triangles(),0,s.quad->triangle_indices()).material(0,s.clear_instance).build(engine,s.clear_entity);
  s.clear_scene->addEntity(s.clear_entity);
}
ParticipantCapture::~ParticipantCapture()=default;
void ParticipantCapture::prepare(unsigned width,unsigned height) {
  auto& s=*state_;require_capture(width && height && width<=4096 && height<=8192,"Participant capture exceeds atlas extent");
  if(s.width==width && s.height==height)return;
  s.engine.flushAndWait();s.clear_targets();s.engine.flushAndWait();
  const auto bytes=std::size_t(width)*height*16+(1u<<20);
  if(s.lease.bytes())s.lease.resize(bytes,"Participant color/depth capture");else s.lease=s.budget.reserve(bytes,"Participant color/depth capture");
  s.color=Texture::Builder().width(width).height(height).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
      .format(Texture::InternalFormat::RGBA16F).usage(Texture::Usage::COLOR_ATTACHMENT|Texture::Usage::SAMPLEABLE).build(s.engine);
  s.depth=Texture::Builder().width(width).height(height).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
      .format(Texture::InternalFormat::DEPTH32F).usage(Texture::Usage::DEPTH_ATTACHMENT|Texture::Usage::SAMPLEABLE).build(s.engine);
  s.mask_depth=Texture::Builder().width(width).height(height).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
      .format(Texture::InternalFormat::DEPTH32F).usage(Texture::Usage::DEPTH_ATTACHMENT|Texture::Usage::SAMPLEABLE).build(s.engine);
  require_capture(s.color && s.depth && s.mask_depth,"Participant color/depth allocation failed");
  s.target=RenderTarget::Builder().texture(RenderTarget::AttachmentPoint::COLOR,s.color).texture(RenderTarget::AttachmentPoint::DEPTH,s.depth).build(s.engine);
  // The mask pass draws before the clear, so it may share the colour it never keeps.
  s.mask_target=RenderTarget::Builder().texture(RenderTarget::AttachmentPoint::COLOR,s.color).texture(RenderTarget::AttachmentPoint::DEPTH,s.mask_depth).build(s.engine);
  require_capture(s.target && s.mask_target,"Participant render target failed");
  s.mask->setRenderTarget(s.mask_target);s.mask->setViewport({0,0,width,height});
  s.capture->setRenderTarget(s.target);s.capture->setViewport({0,0,width,height});s.clear->setRenderTarget(s.target);s.clear->setViewport({0,0,width,height});s.packed->setViewport({0,0,2*width,height});
  const TextureSampler sampler(TextureSampler::MinFilter::NEAREST,TextureSampler::MagFilter::NEAREST,TextureSampler::WrapMode::CLAMP_TO_EDGE);
  s.instance->setParameter("color",s.color,sampler);s.instance->setParameter("depth",s.depth,sampler);
  s.instance->setParameter("receiveMask",s.mask_depth,sampler);
  s.width=width;s.height=height;
}
void ParticipantCapture::render(filament::Renderer& renderer,unsigned row,unsigned rows) {
  auto& s=*state_;require_capture(row<rows && rows<=64 && std::size_t(rows)*s.height<=8192,"Participant atlas row exceeds capacity");
  // Vulkan viewports are bottom-up; the imported atlas is addressed top-down.
  s.packed->setViewport({0,int((rows-row-1)*s.height),2*s.width,s.height});
  renderer.render(s.clear);renderer.render(s.capture);renderer.render(s.packed);
}
void ParticipantCapture::linear_depth(bool enabled,float near,float far,bool orthographic,bool excluded) {
  auto& s=*state_;
  s.excluded=enabled && excluded;s.instance->setParameter("excluded",s.excluded?1.f:0.f);
  // Depth alone needs no shadow maps: they were most of the extra pass's GPU time.
  s.capture->setShadowingEnabled(!enabled);
  s.instance->setParameter("linearDepth",enabled?1.f:0.f);s.instance->setParameter("nearDepth",near);
  s.instance->setParameter("farDepth",far);s.instance->setParameter("orthographic",orthographic?1.f:0.f);
}
void ParticipantCapture::render_depth(filament::Renderer& renderer) {
  auto& s=*state_;
  s.packed->setViewport({int(s.width),0,s.width,s.height});
  if(s.excluded)renderer.render(s.mask);
  renderer.render(s.clear);renderer.render(s.capture);renderer.render(s.packed);
}
}
