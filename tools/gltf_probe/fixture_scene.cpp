#include "fixture_scene.hpp"
#include "fixture_pose.hpp"
#include "gpu_resources.hpp"
#include <filament/Engine.h>
#include <filament/Camera.h>
#include <cmath>
#include <algorithm>
#include <filament/Scene.h>
#include <filament/VertexBuffer.h>
#include <filament/IndexBuffer.h>
#include <filament/RenderableManager.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/LightManager.h>
#include <filament/Texture.h>
#include <filament/TextureSampler.h>
#include <math/mat3.h>
#include <utils/EntityManager.h>
#include <fstream>
#include <iterator>
#include <vector>

namespace vecto::gltf_probe {
namespace {
struct Vertex {
    filament::math::float3 position;
    filament::math::float2 uv;
    filament::math::quatf tangent;
    filament::math::ushort4 joints;
    filament::math::float4 weights;
};
Vertex convert(const FixtureVertex& v) {
    using namespace filament::math;
    const float3 normal{v.normal[0],v.normal[1],v.normal[2]};
    const float3 axis=std::abs(normal.y)<.9f ? float3{0,1,0} : float3{1,0,0};
    const auto tangent=normalize(cross(axis,normal));
    const auto bitangent=cross(normal,tangent);
    return {{v.position[0],v.position[1],v.position[2]},
        {v.position[0]*2.f,v.position[1]*2.f},
        mat3f::packTangentFrame(mat3f{tangent,bitangent,normal}),
        {v.joints[0],v.joints[1],v.joints[2],v.joints[3]},
        {v.weights[0],v.weights[1],v.weights[2],v.weights[3]}};
}
}
struct FixtureScene::State {
    filament::Engine& engine;
    filament::Scene& scene;
    FixturePose pose{"out/gltf-probe/scene/character.gltf"};
    std::vector<Vertex> vertices;
    std::vector<uint16_t> indices;
    filament::VertexBuffer* vb{};
    filament::IndexBuffer* ib{};
    filament::Material* material{};
    filament::MaterialInstance *character_material{}, *floor_material{};
    filament::Texture* texture{};
    std::array<uint8_t,16> texels{128,128,128,255, 255,64,32,0, 255,64,32,0, 128,128,128,255};
    std::array<filament::Material*,2> alpha_materials{};
    std::array<filament::MaterialInstance*,3> patches{};
    std::array<utils::Entity,3> cards{};
    utils::Entity character, floor, light;
    State(filament::Engine& e, filament::Scene& s) : engine(e),scene(s) {}
};
FixtureScene::FixtureScene(filament::Engine& engine, filament::Scene& scene)
    : state_(std::make_unique<State>(engine,scene)) {
    using namespace filament;
    auto& s=*state_;
    // Same source time must evaluate identically regardless of intervening seeks.
    const auto expected=s.pose.evaluate(.37);
    for (const double t:{2.,0.,1.75,.125,1.}) (void)s.pose.evaluate(t);
    require(expected==s.pose.evaluate(.37), "Fixture pose depends on seek history");
    require(s.pose.evaluate(0.)!=s.pose.evaluate(.5), "Fixture animation did not change pose");
    for (const auto& vertex:s.pose.vertices()) s.vertices.push_back(convert(vertex));
    s.indices=s.pose.indices();
    const uint32_t character_count=uint32_t(s.indices.size());
    const uint16_t base=uint16_t(s.vertices.size());
    for (const std::array<float,3> point : {std::array<float,3>{-3,-.01f,-3}, {3,-.01f,-3}, {3,-.01f,3}, {-3,-.01f,3}})
        s.vertices.push_back(convert({point,{0,1,0},{0,0,0,0},{1,0,0,0}}));
    for (const auto index:{0,2,1,0,3,2}) s.indices.push_back(uint16_t(base+index));
    for (unsigned patch=0;patch<3;++patch) {
        const auto first=uint16_t(s.vertices.size());
        const float x=-1.6f+float(patch)*1.05f;
        for (const auto uv : {math::float2{0,0}, {1,0}, {1,1}, {0,1}}) {
            auto vertex=convert({{x+uv.x*.85f,2.5f+uv.y*.65f,.6f},{0,0,1},{0,0,0,0},{1,0,0,0}});
            vertex.uv=uv;
            s.vertices.push_back(vertex);
        }
        for (const auto index:{0,1,2,0,2,3}) s.indices.push_back(uint16_t(first+index));
    }
    s.vb=VertexBuffer::Builder().vertexCount(uint32_t(s.vertices.size())).bufferCount(1)
        .attribute(VertexAttribute::POSITION,0,VertexBuffer::AttributeType::FLOAT3,offsetof(Vertex,position),sizeof(Vertex))
        .attribute(VertexAttribute::UV0,0,VertexBuffer::AttributeType::FLOAT2,offsetof(Vertex,uv),sizeof(Vertex))
        .attribute(VertexAttribute::TANGENTS,0,VertexBuffer::AttributeType::FLOAT4,offsetof(Vertex,tangent),sizeof(Vertex))
        .attribute(VertexAttribute::BONE_INDICES,0,VertexBuffer::AttributeType::USHORT4,offsetof(Vertex,joints),sizeof(Vertex))
        .attribute(VertexAttribute::BONE_WEIGHTS,0,VertexBuffer::AttributeType::FLOAT4,offsetof(Vertex,weights),sizeof(Vertex))
        .build(engine);
    s.ib=IndexBuffer::Builder().indexCount(uint32_t(s.indices.size())).bufferType(IndexBuffer::IndexType::USHORT).build(engine);
    require(s.vb && s.ib, "Fixture geometry creation failed");
    s.vb->setBufferAt(engine,0,VertexBuffer::BufferDescriptor(s.vertices.data(),s.vertices.size()*sizeof(Vertex)));
    s.ib->setBuffer(engine,IndexBuffer::BufferDescriptor(s.indices.data(),s.indices.size()*sizeof(uint16_t)));
    std::ifstream stream("out/gltf-probe/scene/fixture.filamat",std::ios::binary);
    std::vector<char> package((std::istreambuf_iterator<char>(stream)),{});
    require(!package.empty(), "Matching compiled fixture material missing");
    s.material=Material::Builder().package(package.data(),package.size()).build(engine);
    require(s.material!=nullptr, "Fixture material creation failed");
    s.texture=Texture::Builder().width(2).height(2).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
        .format(Texture::InternalFormat::SRGB8_A8).build(engine);
    require(s.texture!=nullptr,"Fixture sRGB texture failed");
    s.texture->setImage(engine,0,Texture::PixelBufferDescriptor(s.texels.data(),s.texels.size(),
        Texture::Format::RGBA,Texture::Type::UBYTE));
    const TextureSampler sampler(TextureSampler::MinFilter::NEAREST,TextureSampler::MagFilter::NEAREST,
        TextureSampler::WrapMode::REPEAT);
    s.character_material=s.material->createInstance(); s.floor_material=s.material->createInstance();
    s.character_material->setParameter("color",math::float4{.08f,.55f,.3f,1});
    s.floor_material->setParameter("color",math::float4{.32f,.35f,.4f,1});
    for (auto* instance:{s.character_material,s.floor_material}) {
        instance->setParameter("baseTexture",s.texture,sampler);
        instance->setParameter("emission",math::float3{0,0,0});
    }
    for (unsigned patch=0;patch<3;++patch) {
        auto* material=s.material;
        if (patch) {
            const char* path=patch==1 ? "out/gltf-probe/scene/fixture_masked.filamat" : "out/gltf-probe/scene/fixture_transparent.filamat";
            std::ifstream input(path,std::ios::binary);
            const std::vector<char> bytes((std::istreambuf_iterator<char>(input)),{});
            require(!bytes.empty(),"Alpha fixture material missing");
            material=Material::Builder().package(bytes.data(),bytes.size()).build(engine);
            require(material!=nullptr,"Alpha fixture material failed");
            s.alpha_materials[patch-1]=material;
        }
        auto* instance=material->createInstance(); s.patches[patch]=instance;
        instance->setParameter("baseTexture",s.texture,sampler);
        instance->setParameter("color",math::float4{0,0,0,patch==2 ? .37f : 1.f});
        instance->setParameter("emission",math::float3{9.83712f,.57194f,1.54423f}*float(patch+1));
        s.cards[patch]=utils::EntityManager::get().create();
        require(RenderableManager::Builder(1).boundingBox({{0,2.8f,.6f},{3,.4f,.1f}})
            .geometry(0,RenderableManager::PrimitiveType::TRIANGLES,s.vb,s.ib,character_count+6+patch*6,6)
            .material(0,instance).castShadows(false).receiveShadows(false)
            .build(engine,s.cards[patch])==RenderableManager::Builder::Success,"Material card failed");
        scene.addEntity(s.cards[patch]);
    }
    s.character=utils::EntityManager::get().create(); s.floor=utils::EntityManager::get().create();
    s.light=utils::EntityManager::get().create();
    require(RenderableManager::Builder(1).boundingBox({{0,1.3f,0},{1.5f,1.5f,.5f}})
        .geometry(0,RenderableManager::PrimitiveType::TRIANGLES,s.vb,s.ib,0,character_count)
        .material(0,s.character_material).skinning(6).castShadows(true).receiveShadows(true)
        .build(engine,s.character)==RenderableManager::Builder::Success, "Character renderable failed");
    require(RenderableManager::Builder(1).boundingBox({{0,0,0},{3,.02f,3}})
        .geometry(0,RenderableManager::PrimitiveType::TRIANGLES,s.vb,s.ib,character_count,6)
        .material(0,s.floor_material).castShadows(false).receiveShadows(true)
        .build(engine,s.floor)==RenderableManager::Builder::Success, "Floor renderable failed");
    require(LightManager::Builder(LightManager::Type::DIRECTIONAL).color({1,.9f,.75f})
        .intensity(80000).direction({-.6f,-1,-.4f}).castShadows(true)
        .build(engine,s.light)==LightManager::Builder::Success, "Fixture light failed");
    // Direct light only: no automatic environment, skybox or indirect-light source.
    scene.addEntity(s.character); scene.addEntity(s.floor); scene.addEntity(s.light);
    seek(0);
}
void FixtureScene::seek(double seconds) {
    auto& s=*state_;
    const auto pose=s.pose.evaluate(seconds);
    std::vector<filament::math::mat4f> bones;
    for (const auto& m:pose) bones.emplace_back(
        filament::math::float4{m[0],m[1],m[2],m[3]},filament::math::float4{m[4],m[5],m[6],m[7]},
        filament::math::float4{m[8],m[9],m[10],m[11]},filament::math::float4{m[12],m[13],m[14],m[15]});
    auto& manager=s.engine.getRenderableManager();
    manager.setBones(manager.getInstance(s.character),bones.data(),bones.size());
}
void FixtureScene::seek_camera(double seconds, filament::Camera& camera, double viewport_aspect) {
    const auto sample=state_->pose.evaluate_camera(seconds);
    // Explicit Gate A binding: identity conversion from glTF metre/Y-up/right-handed
    // space to the renderer. Preserve source optical framing inside the viewport.
    // Wider targets reveal horizontal padding; narrower targets reveal vertical padding.
    const double vertical=2*std::atan(std::tan(sample.vertical_fov/2)
        *std::max(1.0,sample.aspect/viewport_aspect));
    camera.setProjection(vertical*180/3.141592653589793,viewport_aspect,
        sample.near_plane,sample.far_plane,filament::Camera::Fov::VERTICAL);
    const auto& m=sample.world;
    camera.setModelMatrix(filament::math::mat4f{
        filament::math::float4{m[0],m[1],m[2],m[3]},filament::math::float4{m[4],m[5],m[6],m[7]},
        filament::math::float4{m[8],m[9],m[10],m[11]},filament::math::float4{m[12],m[13],m[14],m[15]}});
    const auto projection=camera.getProjectionMatrix();
    const double expected=1/std::tan(vertical/2);
    require(std::abs(projection[1][1]-expected)<1e-5
        && std::abs(projection[0][0]-expected/viewport_aspect)<1e-5,
        "Imported camera projection/aspect changed in renderer adapter");
}
FixtureScene::~FixtureScene() {
    auto& s=*state_; s.engine.flushAndWait(); // Offline fixture teardown only; preserves upload data lifetime.
    for (const auto entity:s.cards) {
        s.scene.remove(entity); s.engine.destroy(entity); utils::EntityManager::get().destroy(entity);
    }
    for (auto* instance:s.patches) s.engine.destroy(instance);
    for (auto* material:s.alpha_materials) s.engine.destroy(material);
    for (const auto entity:{s.character,s.floor,s.light}) {
        s.scene.remove(entity); s.engine.destroy(entity); utils::EntityManager::get().destroy(entity);
    }
    s.engine.destroy(s.texture); s.engine.destroy(s.vb); s.engine.destroy(s.ib);
    s.engine.destroy(s.character_material); s.engine.destroy(s.floor_material); s.engine.destroy(s.material);
}
}
