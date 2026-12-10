#pragma once

// Material graphs at resolution (docs/features/shader-graph.md 4.2, 6.9): fills a resolved
// Material's surface values and program from its graph for one frame.

#include <memory>
#include <vector>

namespace vecto::core {

class Document;
struct NodeGraphTag;
struct ResolvedSurfaceMaterial;
struct ShaderFieldInput;
struct ShadingParticleFrame;
struct Uuid;

// The Field program of each Sample Field node in `material`'s graph for one frame (6.6), with
// the warnings their cards show. A compile context's `fields`.
[[nodiscard]] std::shared_ptr<const std::vector<ShaderFieldInput>> shader_field_inputs(
    const Document&, const Uuid& material, const NodeGraphTag&, double frame, double seconds,
    const ShadingParticleFrame* particles = nullptr);

// `owner` is the shaded object, whose artboard supplies the frame rate of Time nodes. A
// Material without a graph is left as resolved. Returns false when a texture node's source is
// missing (deleted or unsupported); its slot then reads the neutral value.
[[nodiscard]] bool apply_shader_graph(const Document&, const Uuid& owner, double frame, ResolvedSurfaceMaterial&);

// The program of `resolved`'s Material for flat particles (SG-005, 5.8), compiled with
// Particle Info reading the particle and Fields in the particle Field pass's frame. `owner` is
// the appearance owner (its artboard supplies the frame rate). Texture nodes read neutral (D10).
void apply_particle_shader_graph(const Document&, const Uuid& owner, double frame, const ShadingParticleFrame&,
                                 ResolvedSurfaceMaterial&);

// A surface program for Object-particle copies of `owner` (SG-006): Particle Info and the Random
// and Particle Property Fields read the copy's particle; textures bind as on any mesh.
[[nodiscard]] bool apply_particle_surface_graph(const Document&, const Uuid& owner, double frame,
                                                const ShadingParticleFrame&, ResolvedSurfaceMaterial&);

// The same for a graph no document Material owns (the 3D Preview's graph of a 2D Material
// object, shader-graph.md 4.7), compiled under `resolved.material` at `fps`.
[[nodiscard]] bool apply_material_graph(const Document&, const NodeGraphTag&, double frame, double fps,
                                        ResolvedSurfaceMaterial&);

}  // namespace vecto::core
