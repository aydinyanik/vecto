#include "shader_graph_resolve.hpp"

#include "particles_3d_fields.hpp"
#include "shader_camera_inputs.hpp"
#include "shader_graph_compiler.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/material_object_surface.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/texture_sequence.hpp"

#include <mutex>
#include <unordered_map>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {

// The last compile per Material: a parameter scrub recompiles once per frame, not once per
// object that uses the Material, and an unchanged graph keeps its program (and its hashes).
struct CachedCompile final {
    NodeGraphTag graph;
    ShaderCompileContext context;
    ShaderGraphResult result;
};

std::mutex cache_mutex;
std::unordered_map<std::uint64_t, CachedCompile> cache;

// A Material shading surfaces and particles keeps one compile of each (SG-005).
std::uint64_t cache_key(const Uuid& material, const ShaderCompileContext& context) {
    return (std::uint64_t(material.handle()) << 2u) | (context.particles ? 1u : 0u) | (context.particle_surface ? 2u : 0u);
}

ShaderGraphResult compiled(const Uuid& material, const NodeGraphTag& graph, const ShaderCompileContext& context) {
    {
        const std::lock_guard lock(cache_mutex);
        const auto found = cache.find(cache_key(material, context));
        const auto same_fields = [&](const ShaderCompileContext& cached) {
            if (!cached.fields || !context.fields) {
                return cached.fields == context.fields;
            }
            return *cached.fields == *context.fields;
        };
        // A moved or re-lensed Camera Projection camera recompiles (5.5).
        const auto same_cameras = [&](const ShaderCompileContext& cached) {
            if (!cached.cameras || !context.cameras) {
                return cached.cameras == context.cameras;
            }
            return *cached.cameras == *context.cameras;
        };
        if (found != cache.end() && found->second.context.frame == context.frame &&
            found->second.context.seconds == context.seconds &&
            found->second.context.particles == context.particles &&
            found->second.context.particle_surface == context.particle_surface && same_fields(found->second.context) &&
            same_cameras(found->second.context) &&
            found->second.graph == graph) {
            return found->second.result;
        }
    }
    auto result = compile_shader_graph(graph, context);
    const std::lock_guard lock(cache_mutex);
    if (cache.size() > 4096) {
        cache.clear();
    }
    cache[cache_key(material, context)] = CachedCompile{graph, context, result};
    return result;
}

// File `number` of the series `image` belongs to: the image's own bytes for its own number,
// else the file read from its folder (PNG or JPEG only). `revision` names the bytes.
std::shared_ptr<const ImageOriginal> sequence_frame(const ImageIntent& image, std::int64_t number,
                                                    std::string& revision) {
    if (image.locator.empty()) {
        return nullptr;
    }
    const auto file = reference_file_path(image.locator);
    const auto text = file.filename().u8string();
    const auto name = texture_sequence_name(std::string(text.begin(), text.end()));
    if (!name || name->number == number) {
        return nullptr;
    }
    auto bytes = texture_sequence_frame(file, number, revision);
    ImageIntent probe;
    probe.original = bytes;
    if (!bytes || !material_texture_image_supported(probe)) {
        return nullptr;
    }
    return bytes;
}

// A texture slot's source as the renderers bind it. Returns false when the source no longer
// exists. An embedded glTF texture is read from `resolved.texture_source`: the first imported
// file a graph reads becomes it, and textures of a second file are not bound.
bool bind_source(const Document& document, ResolvedSurfaceMaterial& resolved, std::size_t slot,
                 const ShaderTextureSlot& texture, GltfTextureBinding& binding) {
    const auto& material = resolved.material;
    using S = GraphTextureSourceKind;
    const auto& source = texture.source;
    binding.wrap_u = texture.wrap_u;
    binding.wrap_v = texture.wrap_v;
    switch (source.kind) {
        case S::image: {
            const auto* resource = document.raster.find_image(source.target);
            if (!resource || !material_texture_image_supported(*resource)) {
                return false;
            }
            binding.image = resource->original;
            binding.image_input_space = unsigned(resource->input_space);
            binding.image_alpha = unsigned(resource->alpha);
            auto revision = resource->digest;
            // Another file of the series this frame; a missing or unsupported one shows the
            // assigned file.
            if (texture.frame) {
                if (auto frame = sequence_frame(*resource, *texture.frame, revision)) {
                    binding.image = std::move(frame);
                } else {
                    revision = resource->digest;
                }
            }
            binding.image_revision = revision + ":" + std::to_string(binding.image_input_space) + ":" +
                                     std::to_string(binding.image_alpha);
            return true;
        }
        case S::artboard:
            if (!document.find_artboard(source.target)) {
                return false;
            }
            binding.artboard = source.target.text();
            return true;
        case S::group:
            if (!document.find_group(source.target) || source.bounds.empty()) {
                return false;
            }
            // One capture per Material slot, as fixed group slots are keyed by Material and slot.
            binding.artboard = material.text() + "/graph/" + std::to_string(slot);
            binding.artwork_group = source.target;
            binding.artwork_bounds = source.bounds;
            binding.artwork_members.push_back(source.target);
            for (std::size_t n = 0; n < binding.artwork_members.size(); ++n) {
                if (const auto* children = document.children_of(binding.artwork_members[n])) {
                    binding.artwork_members.insert(binding.artwork_members.end(), children->begin(), children->end());
                }
            }
            return true;
        case S::material_channel:
            if (!is_material(document, source.target)) {
                return false;
            }
            binding.material_object = source.target;
            binding.material_channel = source.channel;
            binding.artboard = material_channel_key(source.target, source.channel);
            return true;
        case S::imported: {
            const auto* image = document.raster.find_image(source.target);
            if (!image || !image->gltf_source || source.texture >= image->gltf_source->textures.size()) {
                return false;
            }
            if (!resolved.texture_source) {
                resolved.texture_source = image->gltf_source;
            }
            if (resolved.texture_source != image->gltf_source) {
                return false;
            }
            binding.texture = source.texture;
            return true;
        }
        case S::none: break;
    }
    return false;
}

// Defined below; `owner` (empty for none) is the shaded object, whose artboard's output camera
// an unpicked Camera Projection reads.
bool apply_compiled(const Document& document, const NodeGraphTag& graph, double frame, double fps,
                    const ShadingParticleFrame* particles, const Uuid& owner, ResolvedSurfaceMaterial& resolved);

}  // namespace

std::shared_ptr<const std::vector<ShaderFieldInput>> shader_field_inputs(const Document& document, const Uuid& material,
                                                                         const NodeGraphTag& graph, double frame,
                                                                         double seconds,
                                                                         const ShadingParticleFrame* particles) {
    auto inputs = std::make_shared<std::vector<ShaderFieldInput>>();
    for (const auto& node : graph.nodes) {
        if (node.kind != PropertyGraphNodeKind::sample_field || graph_input(node, 5)) {
            continue;
        }
        auto& input = inputs->emplace_back();
        input.node = node.id;
        std::string error;
        const auto target = resolve_graph_reference(document, material, node.reference, &error);
        const auto* field = target ? document.find_field(*target) : nullptr;
        if (!field) {
            input.warning = target ? "Sample Field reads a Field object; choose one." : "Choose the Field this Sample Field reads.";
            continue;
        }
        input.warning = std::string(shading_field_warning(*field));
        // A disabled Field reads 0, as Sample Field does on the canvas; so do Random and Particle
        // Property alone on a surface, which has no particle identity: no program.
        const bool identity = field->kind == FieldKind::random || field->kind == FieldKind::particle_property;
        if (!field->enabled || !shading_field_reads(*field) || (identity && !particles)) {
            continue;
        }
        FieldAssignment layer;
        layer.field_id = field->id;
        auto program = compile_shading_field(document, std::span(&layer, 1), seconds, frame, particles);
        input.words = std::move(program.words);
        for (auto& [word, record] : program.noises) {
            input.noises.push_back({word, std::move(record)});
        }
    }
    return inputs;
}

bool apply_shader_graph(const Document& document, const Uuid& owner, double frame, ResolvedSurfaceMaterial& resolved) {
    if (resolved.material.empty()) {
        return true;
    }
    const auto* graph = document.surface_materials.graph(resolved.material);
    if (!graph) {
        return true;
    }
    const auto* board = document.owning_artboard(owner);
    const double fps = board ? board->timeline.fps : document.timeline().fps;
    return apply_compiled(document, *graph, frame, fps, nullptr, owner, resolved);
}

void apply_particle_shader_graph(const Document& document, const Uuid& owner, double frame,
                                 const ShadingParticleFrame& particles, ResolvedSurfaceMaterial& resolved) {
    if (resolved.material.empty()) {
        return;
    }
    const auto* graph = document.surface_materials.graph(resolved.material);
    if (!graph) {
        return;
    }
    const auto* board = document.owning_artboard(owner);
    const double fps = board ? board->timeline.fps : document.timeline().fps;
    const double seconds = fps > 0 ? frame / fps : 0.0;
    ShaderCompileContext context{frame, seconds, fps,
                                 shader_field_inputs(document, resolved.material, *graph, frame, seconds, &particles)};
    context.cameras = shader_camera_inputs(document, resolved.material, *graph, owner);
    context.particles = true;
    const auto result = compiled(resolved.material, *graph, context);
    resolved.surface = result.surface;
    resolved.program = result.program;
    // Flat particles bind no Material textures (D10): texture nodes compiled to their neutral value.
    resolved.program_textures.clear();
}

namespace {

bool apply_compiled(const Document& document, const NodeGraphTag& graph, double frame, double fps,
                    const ShadingParticleFrame* particles, const Uuid& owner, ResolvedSurfaceMaterial& resolved) {
    const double seconds = fps > 0 ? frame / fps : 0.0;
    ShaderCompileContext context{frame, seconds, fps,
                                 shader_field_inputs(document, resolved.material, graph, frame, seconds, particles)};
    context.cameras = shader_camera_inputs(document, resolved.material, graph, owner);
    context.particle_surface = particles != nullptr;
    const auto result = compiled(resolved.material, graph, context);
    // Mapping and Field placement stay the tag's; the graph supplies the look. A surface the
    // object shows double-sided stays so.
    const auto double_sided = resolved.surface.double_sided || result.surface.double_sided;
    resolved.surface = result.surface;
    resolved.surface.double_sided = double_sided;
    resolved.program = result.program;
    // The program's texture table, bound as fixed slots are (6.5); a missing source keeps an
    // empty binding, which reads the neutral value.
    resolved.program_textures.clear();
    bool complete = true;
    if (result.program) {
        const auto& textures = result.program.program->textures;
        for (std::size_t slot = 0; slot < textures.size(); ++slot) {
            ShaderTextureBinding texture;
            texture.color = textures[slot].color;
            if (!bind_source(document, resolved, slot, textures[slot], texture.binding)) {
                texture.binding = GltfTextureBinding{};
                complete = false;
            }
            resolved.program_textures.push_back(std::move(texture));
        }
    }
    return complete;
}

}  // namespace

bool apply_material_graph(const Document& document, const NodeGraphTag& graph, double frame, double fps,
                          ResolvedSurfaceMaterial& resolved) {
    return apply_compiled(document, graph, frame, fps, nullptr, Uuid{}, resolved);
}

bool apply_particle_surface_graph(const Document& document, const Uuid& owner, double frame,
                                  const ShadingParticleFrame& particles, ResolvedSurfaceMaterial& resolved) {
    if (resolved.material.empty()) {
        return true;
    }
    const auto* graph = document.surface_materials.graph(resolved.material);
    if (!graph) {
        return true;
    }
    const auto* board = document.owning_artboard(owner);
    const double fps = board ? board->timeline.fps : document.timeline().fps;
    return apply_compiled(document, *graph, frame, fps, &particles, owner, resolved);
}

}  // namespace vecto::core
