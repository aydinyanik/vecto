// GAME-052: the flip and the culling bounds of the mesh attachment items (mesh_render.hpp).

#include "mesh_render.hpp"

#include <godot_cpp/classes/rendering_server.hpp>

namespace vecto_godot {

void MeshAttachmentRender::set_transform(const godot::Transform2D& transform) {
    godot::RenderingServer* server = godot::RenderingServer::get_singleton();
    if (server == nullptr) {
        return;
    }
    for (const Entry& entry : entries_) {
        if (entry.item.is_valid()) {
            server->canvas_item_set_transform(entry.item, transform);
        }
    }
}

void MeshAttachmentRender::set_aabb(const godot::AABB& aabb) {
    godot::RenderingServer* server = godot::RenderingServer::get_singleton();
    if (server == nullptr) {
        return;
    }
    for (Entry& entry : entries_) {
        entry.aabb = aabb;  // kept for the GAME-012 surface rebuilds
        if (entry.mesh.is_valid()) {
            server->mesh_set_custom_aabb(entry.mesh, aabb);
        }
    }
}

}  // namespace vecto_godot
