#include "vecto/platform/environment.hpp"
#include "artwork_conversion.hpp"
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
#include <algorithm>
#include <memory>
#include <vector>
#include <cstdint>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <stdexcept>
namespace vecto::renderer::gltf {
namespace {
using namespace filament;
struct Pass final {
  Engine& engine;
  Texture* source{};Texture* output{};RenderTarget* target{};
  Renderer* renderer{};View* view{};Scene* scene{};Material* material{};MaterialInstance* instance{};
  utils::Entity camera,entity;std::unique_ptr<Geometry> quad;
  explicit Pass(Engine& e,Texture* input):engine(e),source(input){}
  ~Pass() {
    if(view)engine.destroy(view);
    if(target)engine.destroy(target);
    if(entity){engine.destroy(entity);utils::EntityManager::get().destroy(entity);}
    quad.reset();
    if(camera){engine.destroyCameraComponent(camera);utils::EntityManager::get().destroy(camera);}
    if(scene)engine.destroy(scene);
    if(instance)engine.destroy(instance);
    if(material)engine.destroy(material);
    if(renderer)engine.destroy(renderer);
    if(source)engine.destroy(source);
    if(output)engine.destroy(output);
  }
};
void require(bool ok){if(!ok)throw std::runtime_error("Filament artwork conversion allocation/package failed");}
}
filament::Texture* convert_artwork(filament::Engine& engine,filament::Texture* source,unsigned mode,const std::filesystem::path& packages) {
  Pass s(engine,source);const auto started=std::chrono::steady_clock::now();
  const auto width=static_cast<std::uint32_t>(source->getWidth()),height=static_cast<std::uint32_t>(source->getHeight());
  std::ifstream input(packages/"artwork_conversion.filamat",std::ios::binary);
  require(bool(input));std::vector<char> bytes((std::istreambuf_iterator<char>(input)),{});
  s.material=Material::Builder().package(bytes.data(),bytes.size()).build(engine);require(s.material);
  s.instance=s.material->createInstance();require(s.instance);
  s.instance->setParameter("source",source,TextureSampler(TextureSampler::MinFilter::NEAREST,TextureSampler::MagFilter::NEAREST,TextureSampler::WrapMode::CLAMP_TO_EDGE));
  s.instance->setParameter("mode",int(mode));
  s.output=Texture::Builder().width(width).height(height).levels(0xff).sampler(Texture::Sampler::SAMPLER_2D)
      .format(Texture::InternalFormat::RGBA16F).usage(Texture::Usage::COLOR_ATTACHMENT|Texture::Usage::SAMPLEABLE|Texture::Usage::GEN_MIPMAPPABLE).build(engine);require(s.output);
  s.target=RenderTarget::Builder().texture(RenderTarget::AttachmentPoint::COLOR,s.output).build(engine);require(s.target);
  s.renderer=engine.createRenderer();s.view=engine.createView();s.scene=engine.createScene();require(s.renderer && s.view && s.scene);
  s.camera=utils::EntityManager::get().create();auto* camera=engine.createCamera(s.camera);require(camera);
  s.view->setCamera(camera);s.view->setScene(s.scene);s.view->setRenderTarget(s.target);s.view->setViewport({0,0,width,height});
  s.view->setPostProcessingEnabled(false);s.view->setBlendMode(View::BlendMode::OPAQUE);
  s.view->setAntiAliasing(AntiAliasing::NONE);s.view->setDithering(Dithering::NONE);
  core::GltfPrimitive primitive;primitive.vertices.resize(4);primitive.indices={0,1,2,0,2,3};
  primitive.vertices[0].position={-1,-1,0};primitive.vertices[1].position={1,-1,0};
  primitive.vertices[2].position={1,1,0};primitive.vertices[3].position={-1,1,0};
  for(auto& vertex:primitive.vertices)vertex.normal={0,0,1};
  s.quad=std::make_unique<Geometry>(engine,primitive,2);s.entity=utils::EntityManager::get().create();
  RenderableManager::Builder(1).boundingBox({{0,0,0},{1,1,.01f}}).culling(false).castShadows(false).receiveShadows(false)
      .geometry(0,RenderableManager::PrimitiveType::TRIANGLES,s.quad->vertices(),s.quad->triangles(),0,s.quad->triangle_indices()).material(0,s.instance).build(engine,s.entity);
  s.scene->addEntity(s.entity);
  s.renderer->renderStandaloneView(s.view);
  s.output->generateMipmaps(engine);
  // Opt-in measurement waits for completion; production only queues GPU commands.
  if(vecto::platform::environment_set("VECTO_ARTWORK_CONVERSION_TRACE")) {
    engine.flushAndWait();std::size_t texels{};
    for(std::size_t w=width,h=height;;w=std::max(std::size_t(1),w/2),h=std::max(std::size_t(1),h/2)){texels+=w*h;if(w==1 && h==1)break;}
    std::fprintf(stderr,"Artwork conversion renderer=filament width=%u height=%u mode=%u mips=%u bytes=%zu completion_ms=%.3f\n",
        unsigned(width),unsigned(height),mode,unsigned(s.output->getLevels()),texels*8,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count());
  }
  auto* output=s.output;s.output=nullptr;return output;
}
}
