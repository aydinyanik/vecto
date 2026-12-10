#include "particles_3d_look_material.hpp"

#include "particles_3d_fields.hpp"
#include "shader_graph_resolve.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/particles_3d_object.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/surface_material.hpp"

#include <algorithm>

namespace vecto::core {

void particle_3d_look_materials(const Document& document, const Uuid& system, double frame, SpatialPoint origin,
                                std::span<const Uuid> owners, std::vector<Particle3DLook>& looks) {
    if (document.surface_materials.all().tags.empty()) {
        return;
    }
    ShadingParticleFrame particles;
    particles.origin = origin;
    if (const auto* board = document.owning_artboard(system)) {
        if (const auto* world = document.physics.physics_world(board->id)) {
            particles.units = world->units_per_meter;
        }
    }
    const auto count = std::min(owners.size(), looks.size());
    for (std::size_t population = 0; population < count; ++population) {
        const auto& owner = owners[population];
        if (owner.empty()) {
            continue;
        }
        auto source = owner;
        auto resolved = document.surface_materials.resolve_object(owner);
        bool from_object = false;
        if (resolved.material.empty() && particle_3d_object_look(looks[population])) {
            // Object particles drawn flat (Filament preview, 2.5D canvas) take the Material of the
            // first nested object, top row first, that resolves one: the copies' own look.
            for (const auto& object : looks[population].objects) {
                if (!object) {
                    continue;
                }
                resolved = document.surface_materials.resolve_object(object->source);
                if (!resolved.material.empty()) {
                    source = object->source;
                    from_object = true;
                    break;
                }
            }
        }
        if (resolved.material.empty()) {
            continue;
        }
        apply_particle_shader_graph(document, source, frame, particles, resolved);
        Particle3DLookMaterial material;
        material.material = resolved.material;
        material.tag = resolved.tag;
        material.from_object = from_object;
        const auto& surface = resolved.surface;
        material.base_color = {surface.base_color[0], surface.base_color[1], surface.base_color[2]};
        material.emission = surface.emissive;
        material.opacity = surface.base_color[3];
        material.unlit = surface.unlit;
        material.program = resolved.program.program;
        looks[population].material = std::move(material);
    }
}

}  // namespace vecto::core
