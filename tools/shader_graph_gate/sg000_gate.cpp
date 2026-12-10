// SG-000 Filament interpreter gate (docs/features/shader-graph.md 7.3). A throwaway
// measurement harness, never shipped: it renders one view-filling quad at 2560 x 1440 with
// today's lit_opaque package and with the probe interpreter package, and prints the numbers
// the five gate checks need.
//
//   vecto-sg000-gate timing  <packages-dir>
//   vecto-sg000-gate first   <packages-dir> lit|probe
//   vecto-sg000-gate compare <packages-dir> <out-dir>
//
// <packages-dir> holds lit_opaque.filamat and sg000_probe.filamat.

#include <backend/PixelBufferDescriptor.h>
#include <backend/platforms/VulkanPlatform.h>
#include <filament/Camera.h>
#include <filament/Engine.h>
#include <filament/IndexBuffer.h>
#include <filament/LightManager.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/RenderableManager.h>
#include <filament/Renderer.h>
#include <filament/Scene.h>
#include <filament/SwapChain.h>
#include <filament/Texture.h>
#include <filament/TextureSampler.h>
#include <filament/VertexBuffer.h>
#include <filament/View.h>
#include <filament/Viewport.h>
#include <utils/EntityManager.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>

namespace {

using namespace filament;
using Clock = std::chrono::steady_clock;

constexpr uint32_t kWidth = 2560;
constexpr uint32_t kHeight = 1440;

class HeadlessPlatform final : public backend::VulkanPlatform {
public:
    ExtensionSet getSwapchainInstanceExtensions() const override {
        return {};
    }

    SurfaceBundle createVkSurfaceKHR(void*, VkInstance, uint64_t) const noexcept override {
        return {VK_NULL_HANDLE, VkExtent2D{0, 0}};
    }
};

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

std::vector<uint8_t> read_file(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    require(stream.good(), "cannot open material package");
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(stream), {});
}

double private_megabytes() {
    PROCESS_MEMORY_COUNTERS_EX counters{};
    GetProcessMemoryInfo(GetCurrentProcess(),
                         reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                         sizeof(counters));
    return double(counters.PrivateUsage) / (1024.0 * 1024.0);
}

// One instruction of the probe program: opcode, destination, sources a|b<<8, operand c.
struct Instruction {
    uint32_t op;
    uint32_t dst;
    uint32_t ab;
    uint32_t c;
};

Instruction ins(uint32_t op, uint32_t dst, uint32_t a = 0, uint32_t b = 0, uint32_t c = 0) {
    return Instruction{op, dst, a | (b << 8u), c};
}

enum Op : uint32_t {
    End = 0,
    Pool = 1,
    Uv = 2,
    Position = 3,
    Add = 4,
    Mul = 5,
    Mix = 6,
    Noise = 7,
    Ramp = 8,
    Radial = 9,
    Tex = 10,
    Levels = 11,
    OutBase = 12,
    OutEmission = 13,
    OutRoughness = 14,
    OutMetallic = 15,
    OutNormal = 16,
    OutOcclusion = 17,
    Sin = 24,
    Clamp01 = 29,
    SplatX = 35,
    SplatY = 36,
    SplatZ = 37,
    Smooth = 41,
    OneMinus = 44,
    Square = 53,
    VertexColor = 58,
};

using PoolValues = std::array<float, 256 * 4>;

void set_pool(PoolValues& pool, uint32_t index, float x, float y, float z, float w) {
    pool[index * 4 + 0] = x;
    pool[index * 4 + 1] = y;
    pool[index * 4 + 2] = z;
    pool[index * 4 + 3] = w;
}

// The glTF-equivalent program: the lit_opaque look over five textures, about 20
// instructions. Pool: 0 base factor, 1 texture footprint, 2 metallic/roughness factors,
// 3 normal scale (2), 4 normal bias (-1), 5 emission factor, 6 ones, 7 occlusion strength.
std::vector<Instruction> gltf_program() {
    char debug[32] = {};
    if (GetEnvironmentVariableA("SG000_DEBUG_PROGRAM", debug, sizeof(debug)) > 0) {
        const std::string which = debug;
        if (which == "uv") {
            return {ins(Uv, 0), ins(OutBase, 0, 0), ins(OutEmission, 0, 0), ins(End, 0)};
        }
        if (which == "pool") {
            return {ins(Pool, 1, 0, 0, 6), ins(OutBase, 0, 1), ins(OutEmission, 0, 1), ins(End, 0)};
        }
        if (which == "texture") {
            return {ins(Uv, 0), ins(Pool, 1, 0, 0, 6), ins(Tex, 2, 0, 0, 1), ins(OutBase, 0, 2),
                    ins(OutEmission, 0, 2), ins(End, 0)};
        }
    }
    return {
        ins(Uv, 0),
        ins(Pool, 1, 0, 0, 0),
        ins(Tex, 2, 0, 0, 1),
        ins(Mul, 2, 2, 1),
        ins(VertexColor, 3),
        ins(Mul, 2, 2, 3),
        ins(OutBase, 0, 2),
        ins(Tex, 4, 0, 1, 1),
        ins(Pool, 5, 0, 0, 2),
        ins(Mul, 6, 4, 5),
        ins(SplatZ, 7, 6),
        ins(OutMetallic, 0, 7),
        ins(SplatY, 8, 6),
        ins(OutRoughness, 0, 8),
        ins(Tex, 9, 0, 2, 1),
        ins(Pool, 10, 0, 0, 3),
        ins(Mul, 9, 9, 10),
        ins(Pool, 10, 0, 0, 4),
        ins(Add, 9, 9, 10),
        ins(OutNormal, 0, 9),
        ins(Tex, 11, 0, 3, 1),
        ins(Pool, 12, 0, 0, 5),
        ins(Mul, 11, 11, 12),
        ins(OutEmission, 0, 11),
        ins(Tex, 13, 0, 4, 1),
        ins(SplatX, 13, 13),
        ins(Pool, 14, 0, 0, 6),
        ins(Pool, 15, 0, 0, 7),
        ins(Mix, 13, 14, 13, 15),
        ins(OutOcclusion, 0, 13),
        ins(End, 0),
    };
}

// The reference program: 64 instructions, 4 textures, one Noise, one Radial Field, one
// Gradient Ramp. Pool: 1 texture footprint, 3/4 normal scale/bias, 10 noise scale,
// 11 radial (centre, radius), 12/13 levels, 14 constants, 20..23 ramp stops.
std::vector<Instruction> reference_program() {
    std::vector<Instruction> program = {
        ins(Uv, 0),
        ins(Position, 1),
        ins(Pool, 2, 0, 0, 10),
        ins(Noise, 3, 1, 2),
        ins(Radial, 4, 1, 0, 11),
        ins(Mul, 5, 3, 4),
        ins(Ramp, 6, 5, 0, 20u | (4u << 8u)),
        ins(Tex, 7, 0, 0, 1),
        ins(Tex, 8, 0, 1, 1),
        ins(Tex, 9, 0, 2, 1),
        ins(Tex, 10, 0, 3, 1),
        ins(Mix, 11, 7, 6, 5),
        ins(Levels, 12, 5, 0, 12),
        ins(Levels, 13, 3, 0, 13),
        ins(Pool, 14, 0, 0, 14),
    };
    // Arithmetic that keeps every register live, as a wired graph would.
    const std::array<Instruction, 6> block = {
        ins(Mul, 15, 12, 14),
        ins(Sin, 15, 15),
        ins(Add, 12, 12, 15),
        ins(Clamp01, 12, 12),
        ins(Smooth, 13, 13),
        ins(Square, 13, 13),
    };
    while (program.size() < 54) {
        for (const auto& step : block) {
            if (program.size() < 54) {
                program.push_back(step);
            }
        }
    }
    const std::vector<Instruction> tail = {
        ins(Mul, 11, 11, 10),
        ins(OutBase, 0, 11),
        ins(Mul, 6, 6, 12),
        ins(OutEmission, 0, 6),
        ins(SplatY, 8, 8),
        ins(OutRoughness, 0, 8),
        ins(OutMetallic, 0, 13),
        ins(Pool, 15, 0, 0, 3),
        ins(Mul, 9, 9, 15),
        ins(OutNormal, 0, 9),
    };
    program.insert(program.end(), tail.begin(), tail.end());
    program.push_back(ins(End, 0));
    return program;
}

PoolValues base_pool(float tiling) {
    PoolValues pool{};
    set_pool(pool, 0, 1.0f, 1.0f, 1.0f, 1.0f);
    set_pool(pool, 1, tiling, tiling, 0.0f, 0.0f);
    set_pool(pool, 2, 1.0f, 1.0f, 1.0f, 1.0f);
    set_pool(pool, 3, 2.0f, 2.0f, 2.0f, 0.0f);
    set_pool(pool, 4, -1.0f, -1.0f, -1.0f, 0.0f);
    set_pool(pool, 5, 1.0f, 1.0f, 1.0f, 0.0f);
    set_pool(pool, 6, 1.0f, 1.0f, 1.0f, 1.0f);
    set_pool(pool, 7, 1.0f, 0.0f, 0.0f, 0.0f);
    set_pool(pool, 10, 6.0f, 0.0f, 0.0f, 0.0f);
    set_pool(pool, 11, 0.2f, 0.1f, 0.0f, 1.4f);
    set_pool(pool, 12, 0.1f, 0.9f, 0.0f, 1.0f);
    set_pool(pool, 13, 0.2f, 0.8f, 0.1f, 0.9f);
    set_pool(pool, 14, 3.0f, 3.0f, 3.0f, 3.0f);
    set_pool(pool, 20, 0.0f, 0.05f, 0.02f, 0.3f);
    set_pool(pool, 21, 0.35f, 0.9f, 0.2f, 0.1f);
    set_pool(pool, 22, 0.7f, 1.0f, 0.8f, 0.2f);
    set_pool(pool, 23, 1.0f, 1.0f, 1.0f, 1.0f);
    return pool;
}

struct Vertex {
    float position[3];
    float tangent[4];
    float uv[2];
    float color[4];
};

class Harness {
public:
    explicit Harness(const std::filesystem::path& packages) : packages_(packages) {
        engine_ = Engine::Builder().backend(Engine::Backend::VULKAN).platform(&platform_).build();
        require(engine_ != nullptr, "Filament Vulkan engine unavailable");
        swapchain_ = engine_->createSwapChain(kWidth, kHeight, SwapChain::CONFIG_READABLE);
        renderer_ = engine_->createRenderer();
        scene_ = engine_->createScene();
        view_ = engine_->createView();
        camera_entity_ = utils::EntityManager::get().create();
        camera_ = engine_->createCamera(camera_entity_);
        const double aspect = double(kWidth) / double(kHeight);
        camera_->setProjection(Camera::Projection::ORTHO, -aspect, aspect, -1.0, 1.0, 0.1, 10.0);
        camera_->lookAt({0.0, 0.0, 5.0}, {0.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
        view_->setCamera(camera_);
        view_->setScene(scene_);
        view_->setViewport({0, 0, kWidth, kHeight});
        view_->setPostProcessingEnabled(false);
        view_->setShadowingEnabled(false);
        renderer_->setClearOptions({.clearColor = {0.0f, 0.0f, 0.0f, 1.0f}, .clear = true});
        build_light();
        build_quad(float(aspect));
        build_textures();
    }

    ~Harness() {
        scene_->remove(renderable_);
        engine_->destroy(renderable_);
        engine_->destroy(light_);
        if (lit_instance_) {
            engine_->destroy(lit_instance_);
        }
        if (probe_instance_) {
            engine_->destroy(probe_instance_);
        }
        if (lit_) {
            engine_->destroy(lit_);
        }
        if (probe_) {
            engine_->destroy(probe_);
        }
        for (Texture* texture : textures_) {
            engine_->destroy(texture);
        }
        if (code_) {
            engine_->destroy(code_);
        }
        engine_->destroy(vertices_);
        engine_->destroy(indices_);
        engine_->destroyCameraComponent(camera_entity_);
        engine_->destroy(view_);
        engine_->destroy(scene_);
        engine_->destroy(renderer_);
        engine_->destroy(swapchain_);
        Engine::destroy(&engine_);
    }

    Engine& engine() {
        return *engine_;
    }

    void load_lit(float tiling) {
        if (lit_instance_) {
            use(engine_->getDefaultMaterial()->getDefaultInstance());
            engine_->destroy(lit_instance_);
            engine_->destroy(lit_);
        }
        const auto data = read_file(packages_ / "lit_opaque.filamat");
        lit_ = Material::Builder().package(data.data(), data.size()).build(*engine_);
        require(lit_ != nullptr, "lit_opaque package rejected");
        lit_instance_ = lit_->createInstance();
        MaterialInstance& m = *lit_instance_;
        m.setParameter("baseColor", math::float4{1.0f, 1.0f, 1.0f, 1.0f});
        m.setParameter("emission", math::float3{1.0f, 1.0f, 1.0f});
        m.setParameter("metalChannel", int32_t(2));
        m.setParameter("roughChannel", int32_t(1));
        m.setParameter("occlusionChannel", int32_t(0));
        m.setParameter("metallic", 1.0f);
        m.setParameter("roughness", 1.0f);
        m.setParameter("normalScale", 1.0f);
        m.setParameter("normalOrientation", math::float4{1.0f, 0.0f, 0.0f, 1.0f});
        m.setParameter("normalDeriveTangent", false);
        m.setParameter("occlusionStrength", 1.0f);
        const char* names[] = {"base", "metalRough", "normal", "emissive", "occlusion", "height"};
        for (int slot = 0; slot < 6; ++slot) {
            const std::string name = names[slot];
            m.setParameter((name + "Texture").c_str(), textures_[size_t(slot)], sampler_);
            m.setParameter((name + "Row0").c_str(), math::float3{tiling, 0.0f, 0.0f});
            m.setParameter((name + "Row1").c_str(), math::float3{0.0f, tiling, 0.0f});
            m.setParameter((name + "UV").c_str(), int32_t(0));
        }
        m.setParameter("heightScale", 0.0f);
        m.setParameter("heightLevel", 0.0f);
    }

    void load_probe(const std::vector<Instruction>& program, const PoolValues& pool) {
        if (probe_instance_) {
            use(engine_->getDefaultMaterial()->getDefaultInstance());
            engine_->destroy(probe_instance_);
            engine_->destroy(probe_);
        }
        const auto data = read_file(packages_ / "sg000_probe.filamat");
        probe_ = Material::Builder().package(data.data(), data.size()).build(*engine_);
        require(probe_ != nullptr, "probe package rejected");
        probe_instance_ = probe_->createInstance();
        upload_program(program);
        MaterialInstance& m = *probe_instance_;
        m.setParameter("code", code_, TextureSampler(TextureSampler::MinFilter::NEAREST,
                                                     TextureSampler::MagFilter::NEAREST));
        m.setParameter("codeLength", int32_t(program.size()));
        set_pool(pool);
        const char* names[] = {"texture0", "texture1", "texture2", "texture3",
                               "texture4", "texture5", "texture6", "texture7"};
        for (int slot = 0; slot < 8; ++slot) {
            m.setParameter(names[slot], textures_[size_t(std::min(slot, 4))], sampler_);
        }
    }

    void upload_program(const std::vector<Instruction>& program) {
        if (!code_) {
            code_ = Texture::Builder()
                        .width(256)
                        .height(1)
                        .levels(1)
                        .format(Texture::InternalFormat::RGBA32UI)
                        .sampler(Texture::Sampler::SAMPLER_2D)
                        .build(*engine_);
        }
        auto* words = new uint32_t[256 * 4]();
        std::memcpy(words, program.data(), program.size() * sizeof(Instruction));
        code_->setImage(*engine_, 0,
                        Texture::PixelBufferDescriptor(
                            words, 256 * 4 * sizeof(uint32_t), Texture::Format::RGBA_INTEGER,
                            Texture::Type::UINT,
                            [](void* buffer, size_t, void*) { delete[] static_cast<uint32_t*>(buffer); }));
    }

    void set_pool(const PoolValues& pool) {
        probe_instance_->setParameter("pool", reinterpret_cast<const math::float4*>(pool.data()), 256);
    }

    void use(const MaterialInstance* instance) {
        RenderableManager& manager = engine_->getRenderableManager();
        manager.setMaterialInstanceAt(manager.getInstance(renderable_), 0, instance);
    }

    MaterialInstance* lit() {
        return lit_instance_;
    }

    MaterialInstance* probe() {
        return probe_instance_;
    }

    // Renders until `count` frames were submitted; returns the GPU time of each frame (ms).
    std::vector<double> render_frames(int count, const std::function<void(int)>& before = {}) {
        std::map<uint32_t, double> gpu;
        int submitted = 0;
        int skipped = 0;
        while (submitted < count) {
            if (before) {
                before(submitted);
            }
            if (renderer_->beginFrame(swapchain_)) {
                renderer_->render(view_);
                renderer_->endFrame();
                ++submitted;
                skipped = 0;
            } else if (++skipped > 1000) {
                // A skipped frame waits for the GPU; let the driver make progress.
                engine_->flushAndWait();
                skipped = 0;
            }
            collect(gpu);
        }
        engine_->flushAndWait();
        for (int i = 0; i < 8; ++i) {
            if (renderer_->beginFrame(swapchain_)) {
                renderer_->render(view_);
                renderer_->endFrame();
            }
            engine_->flushAndWait();
            collect(gpu);
        }
        std::vector<double> result;
        for (const auto& [id, ms] : gpu) {
            result.push_back(ms);
        }
        return result;
    }

    // One frame and a full wait; returns the wall time in milliseconds.
    double timed_frame() {
        const auto start = Clock::now();
        while (!renderer_->beginFrame(swapchain_)) {
        }
        renderer_->render(view_);
        renderer_->endFrame();
        engine_->flushAndWait();
        return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    }

    std::vector<uint8_t> read_image() {
        std::vector<uint8_t> pixels(size_t(kWidth) * kHeight * 4);
        std::atomic<bool> done{false};
        while (!renderer_->beginFrame(swapchain_)) {
        }
        renderer_->render(view_);
        renderer_->readPixels(0, 0, kWidth, kHeight,
                              backend::PixelBufferDescriptor(
                                  pixels.data(), pixels.size(), backend::PixelDataFormat::RGBA,
                                  backend::PixelDataType::UBYTE,
                                  [](void*, size_t, void* user) {
                                      static_cast<std::atomic<bool>*>(user)->store(true);
                                  },
                                  &done));
        renderer_->endFrame();
        while (!done.load()) {
            engine_->flushAndWait();
            engine_->pumpMessageQueues();
        }
        return pixels;
    }

private:
    void collect(std::map<uint32_t, double>& gpu) {
        const auto history = renderer_->getFrameInfoHistory(renderer_->getMaxFrameHistorySize());
        for (const auto& info : history) {
            if (info.gpuFrameDuration > 0) {
                gpu[info.frameId] = double(info.gpuFrameDuration) / 1.0e6;
            }
        }
    }

    void build_light() {
        light_ = utils::EntityManager::get().create();
        LightManager::Builder(LightManager::Type::SUN)
            .color({1.0f, 1.0f, 1.0f})
            .intensity(110000.0f)
            .direction({0.3f, -0.4f, -1.0f})
            .castShadows(false)
            .build(*engine_, light_);
        scene_->addEntity(light_);
    }

    void build_quad(float aspect) {
        static Vertex quad[4];
        const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        for (int i = 0; i < 4; ++i) {
            quad[i] = Vertex{{corners[i][0] * aspect, corners[i][1], 0.0f},
                             {0.0f, 0.0f, 0.0f, 1.0f},
                             {(corners[i][0] + 1.0f) * 0.5f, (corners[i][1] + 1.0f) * 0.5f},
                             {1.0f, 1.0f, 1.0f, 1.0f}};
        }
        static const uint16_t triangles[6] = {0, 1, 2, 0, 2, 3};
        const uint8_t stride = sizeof(Vertex);
        vertices_ = VertexBuffer::Builder()
                        .vertexCount(4)
                        .bufferCount(1)
                        .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3,
                                   offsetof(Vertex, position), stride)
                        .attribute(VertexAttribute::TANGENTS, 0, VertexBuffer::AttributeType::FLOAT4,
                                   offsetof(Vertex, tangent), stride)
                        .attribute(VertexAttribute::UV0, 0, VertexBuffer::AttributeType::FLOAT2,
                                   offsetof(Vertex, uv), stride)
                        .attribute(VertexAttribute::UV1, 0, VertexBuffer::AttributeType::FLOAT2,
                                   offsetof(Vertex, uv), stride)
                        .attribute(VertexAttribute::COLOR, 0, VertexBuffer::AttributeType::FLOAT4,
                                   offsetof(Vertex, color), stride)
                        .build(*engine_);
        vertices_->setBufferAt(*engine_, 0, VertexBuffer::BufferDescriptor(quad, sizeof(quad)));
        indices_ = IndexBuffer::Builder().indexCount(6).bufferType(IndexBuffer::IndexType::USHORT).build(*engine_);
        indices_->setBuffer(*engine_, IndexBuffer::BufferDescriptor(triangles, sizeof(triangles)));
        renderable_ = utils::EntityManager::get().create();
        RenderableManager::Builder(1)
            .boundingBox({{-aspect, -1.0f, -0.1f}, {aspect, 1.0f, 0.1f}})
            .geometry(0, RenderableManager::PrimitiveType::TRIANGLES, vertices_, indices_)
            .culling(false)
            .castShadows(false)
            .receiveShadows(false)
            .build(*engine_, renderable_);
        scene_->addEntity(renderable_);
    }

    Texture* make_texture(uint32_t size, bool srgb, const std::function<std::array<uint8_t, 4>(uint32_t, uint32_t)>& texel) {
        const uint8_t levels = uint8_t(std::floor(std::log2(double(size)))) + 1;
        Texture* texture = Texture::Builder()
                               .width(size)
                               .height(size)
                               .levels(levels)
                               .format(srgb ? Texture::InternalFormat::SRGB8_A8 : Texture::InternalFormat::RGBA8)
                               .usage(Texture::Usage::DEFAULT | Texture::Usage::GEN_MIPMAPPABLE)
                               .build(*engine_);
        auto* data = new uint8_t[size_t(size) * size * 4];
        for (uint32_t y = 0; y < size; ++y) {
            for (uint32_t x = 0; x < size; ++x) {
                const auto value = texel(x, y);
                std::memcpy(data + (size_t(y) * size + x) * 4, value.data(), 4);
            }
        }
        texture->setImage(*engine_, 0,
                          Texture::PixelBufferDescriptor(
                              data, size_t(size) * size * 4, Texture::Format::RGBA, Texture::Type::UBYTE,
                              [](void* buffer, size_t, void*) { delete[] static_cast<uint8_t*>(buffer); }));
        texture->generateMipmaps(*engine_);
        return texture;
    }

    void build_textures() {
        const auto checker = [](uint32_t x, uint32_t y) -> std::array<uint8_t, 4> {
            const bool on = ((x / 64) + (y / 64)) % 2 == 0;
            return on ? std::array<uint8_t, 4>{230, 220, 200, 255} : std::array<uint8_t, 4>{30, 60, 120, 255};
        };
        textures_.push_back(make_texture(1024, true, checker));
        textures_.push_back(make_texture(256, false, [](uint32_t x, uint32_t) -> std::array<uint8_t, 4> {
            return {255, uint8_t(80 + x % 128), uint8_t(x % 256), 255};
        }));
        textures_.push_back(make_texture(256, false, [](uint32_t, uint32_t) -> std::array<uint8_t, 4> {
            return {128, 128, 255, 255};
        }));
        textures_.push_back(make_texture(512, true, [](uint32_t x, uint32_t y) -> std::array<uint8_t, 4> {
            const bool on = ((x / 32) + (y / 32)) % 7 == 0;
            return on ? std::array<uint8_t, 4>{90, 40, 10, 255} : std::array<uint8_t, 4>{0, 0, 0, 255};
        }));
        textures_.push_back(make_texture(256, false, [](uint32_t x, uint32_t y) -> std::array<uint8_t, 4> {
            return {uint8_t(160 + (x ^ y) % 96), 0, 0, 255};
        }));
        textures_.push_back(make_texture(4, false, [](uint32_t, uint32_t) -> std::array<uint8_t, 4> {
            return {0, 0, 0, 255};
        }));
        sampler_ = TextureSampler(TextureSampler::MinFilter::LINEAR_MIPMAP_LINEAR,
                                  TextureSampler::MagFilter::LINEAR, TextureSampler::WrapMode::REPEAT);
        sampler_.setAnisotropy(8.0f);
    }

    std::filesystem::path packages_;
    HeadlessPlatform platform_;
    Engine* engine_ = nullptr;
    SwapChain* swapchain_ = nullptr;
    Renderer* renderer_ = nullptr;
    Scene* scene_ = nullptr;
    View* view_ = nullptr;
    utils::Entity camera_entity_;
    Camera* camera_ = nullptr;
    utils::Entity light_;
    utils::Entity renderable_;
    VertexBuffer* vertices_ = nullptr;
    IndexBuffer* indices_ = nullptr;
    std::vector<Texture*> textures_;
    TextureSampler sampler_;
    Texture* code_ = nullptr;
    Material* lit_ = nullptr;
    Material* probe_ = nullptr;
    MaterialInstance* lit_instance_ = nullptr;
    MaterialInstance* probe_instance_ = nullptr;
};

struct Stats {
    double median = 0.0;
    double p90 = 0.0;
    size_t count = 0;
};

Stats stats(std::vector<double> values, size_t skip) {
    if (values.size() > skip) {
        values.erase(values.begin(), values.begin() + std::ptrdiff_t(skip));
    }
    Stats result;
    result.count = values.size();
    if (values.empty()) {
        return result;
    }
    std::sort(values.begin(), values.end());
    result.median = values[values.size() / 2];
    result.p90 = values[std::min(values.size() - 1, values.size() * 9 / 10)];
    return result;
}

const char* level_name(backend::FeatureLevel level) {
    switch (level) {
        case backend::FeatureLevel::FEATURE_LEVEL_0: return "0";
        case backend::FeatureLevel::FEATURE_LEVEL_1: return "1";
        case backend::FeatureLevel::FEATURE_LEVEL_2: return "2";
        case backend::FeatureLevel::FEATURE_LEVEL_3: return "3";
    }
    return "?";
}

void print_levels(Engine& engine) {
    std::printf("feature level: supported %s, active %s\n",
                level_name(engine.getSupportedFeatureLevel()),
                level_name(engine.getActiveFeatureLevel()));
}

int run_timing(const std::filesystem::path& packages) {
    Harness harness(packages);
    print_levels(harness.engine());
    harness.load_lit(4.0f);
    harness.load_probe(gltf_program(), base_pool(4.0f));
    harness.use(harness.lit());
    harness.render_frames(60);
    harness.use(harness.probe());
    harness.render_frames(60);

    constexpr int kFrames = 600;
    constexpr size_t kSkip = 60;
    std::printf("warm-up done\n");
    std::fflush(stdout);
    for (int pass = 0; pass < 2; ++pass) {
        harness.use(harness.lit());
        const Stats lit = stats(harness.render_frames(kFrames), kSkip);
        harness.upload_program(gltf_program());
        harness.probe()->setParameter("codeLength", int32_t(gltf_program().size()));
        harness.set_pool(base_pool(4.0f));
        harness.use(harness.probe());
        const Stats gltf = stats(harness.render_frames(kFrames), kSkip);
        harness.upload_program(reference_program());
        harness.probe()->setParameter("codeLength", int32_t(reference_program().size()));
        const Stats reference = stats(harness.render_frames(kFrames), kSkip);
        std::printf("pass %d (GPU ms, median / p90 / frames)\n", pass + 1);
        std::printf("  lit_opaque, 5 textures      %.3f / %.3f / %zu\n", lit.median, lit.p90, lit.count);
        std::printf("  probe, glTF program (%zu)    %.3f / %.3f / %zu  delta %+.3f\n",
                    gltf_program().size(), gltf.median, gltf.p90, gltf.count, gltf.median - lit.median);
        std::printf("  probe, reference program (%zu) %.3f / %.3f / %zu  delta %+.3f\n",
                    reference_program().size(), reference.median, reference.p90, reference.count,
                    reference.median - lit.median);
    }

    // Check 4: scrub one pool value for 600 frames. Nothing is created in the loop; the
    // only per-frame work is the uniform array update.
    PoolValues pool = base_pool(4.0f);
    harness.render_frames(30);
    harness.engine().flushAndWait();
    const double before = private_megabytes();
    const Stats scrub = stats(harness.render_frames(600, [&](int frame) {
                                  pool[11 * 4 + 0] = std::sin(float(frame) * 0.05f);
                                  pool[22 * 4 + 1] = 0.5f + 0.5f * std::cos(float(frame) * 0.03f);
                                  harness.set_pool(pool);
                              }),
                              0);
    harness.engine().flushAndWait();
    const double after = private_megabytes();
    std::printf("scrub 600 frames: GPU median %.3f ms, p90 %.3f ms; private memory %.1f -> %.1f MiB (%+.2f)\n",
                scrub.median, scrub.p90, before, after, after - before);
    return 0;
}

int run_first(const std::filesystem::path& packages, const std::string& which) {
    Harness harness(packages);
    harness.engine().flushAndWait();
    const auto start = Clock::now();
    if (which == "lit") {
        harness.load_lit(4.0f);
        harness.use(harness.lit());
    } else {
        harness.load_probe(gltf_program(), base_pool(4.0f));
        harness.use(harness.probe());
    }
    const double first = harness.timed_frame();
    const double build = std::chrono::duration<double, std::milli>(Clock::now() - start).count() - first;
    double warm = 0.0;
    for (int i = 0; i < 5; ++i) {
        warm = harness.timed_frame();
    }
    std::printf("%s: material build %.2f ms, first frame %.2f ms, warm frame %.2f ms, first-frame excess %.2f ms\n",
                which.c_str(), build, first, warm, first - warm);
    return 0;
}

void write_ppm(const std::filesystem::path& path, const std::vector<uint8_t>& rgba) {
    std::ofstream out(path, std::ios::binary);
    out << "P6\n" << kWidth << " " << kHeight << "\n255\n";
    for (size_t row = 0; row < kHeight; ++row) {
        // readPixels returns the bottom row first.
        const size_t source = size_t(kHeight - 1 - row) * kWidth * 4;
        for (size_t x = 0; x < kWidth; ++x) {
            out.write(reinterpret_cast<const char*>(&rgba[source + x * 4]), 3);
        }
    }
}

int run_compare(const std::filesystem::path& packages, const std::filesystem::path& out) {
    std::filesystem::create_directories(out);
    Harness harness(packages);
    int failures = 0;
    for (const float tiling : {40.0f, 1.5f}) {
        harness.load_lit(tiling);
        harness.load_probe(gltf_program(), base_pool(tiling));
        harness.use(harness.lit());
        const auto lit = harness.read_image();
        harness.use(harness.probe());
        const auto probe = harness.read_image();
        int max_difference = 0;
        double total = 0.0;
        size_t over_two = 0;
        for (size_t i = 0; i < lit.size(); ++i) {
            if (i % 4 == 3) {
                continue;
            }
            const int difference = std::abs(int(lit[i]) - int(probe[i]));
            max_difference = std::max(max_difference, difference);
            total += difference;
            over_two += difference > 2 ? 1 : 0;
        }
        const double mean = total / double(lit.size() / 4 * 3);
        const std::string tag = tiling > 10.0f ? "minified" : "magnified";
        write_ppm(out / ("lit_" + tag + ".ppm"), lit);
        write_ppm(out / ("probe_" + tag + ".ppm"), probe);
        std::printf("%s (tiling %.1f): max channel difference %d, mean %.4f, channels over 2: %zu\n",
                    tag.c_str(), double(tiling), max_difference, mean, over_two);
        failures += max_difference > 2 ? 1 : 0;
    }
    return failures == 0 ? 0 : 2;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        require(argc >= 3, "usage: vecto-sg000-gate timing|first|compare <packages-dir> [...]");
        const std::string mode = argv[1];
        const std::filesystem::path packages = argv[2];
        if (mode == "timing") {
            return run_timing(packages);
        }
        if (mode == "first" && argc >= 4) {
            return run_first(packages, argv[3]);
        }
        if (mode == "compare" && argc >= 4) {
            return run_compare(packages, argv[3]);
        }
        require(false, "unknown mode");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "sg000 gate: %s\n", error.what());
        return 1;
    }
    return 0;
}
