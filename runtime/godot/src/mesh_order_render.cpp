// GAME-012: index-buffer updates of the mesh items (mesh_render.hpp). A pose stacks a Live
// Mesh attachment's triangles again when a bone's In Front changes (runtime/core,
// mesh_order.hpp); the item then needs that order in its index buffer. The RenderingServer
// API this extension builds against rewrites vertex and attribute regions in place but has
// no index-region update, so the surface is built again with the pose's vertices and the
// new order. That
// happens only on a pose whose order differs from the one the item holds; any other pose
// only compares the indices.

#include "mesh_render.hpp"

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>

#include <span>

namespace vecto_godot {

using godot::RenderingServer;

void MeshAttachmentRender::remember_indices(Entry& entry, const godot::PackedInt32Array& indices) {
    entry.indices.resize(static_cast<std::size_t>(indices.size()));
    for (std::size_t index = 0; index < entry.indices.size(); ++index) {
        entry.indices[index] = indices[static_cast<std::int64_t>(index)];
    }
}

void MeshAttachmentRender::refresh_indices(Entry& entry, const vecto_runtime::Pose& pose,
                                           const vecto_runtime::DrawItem& drawn, std::uint32_t first) {
    const std::span<const std::uint32_t> indices = pose.indices();
    if (drawn.index_count != entry.indices.size()) {
        return;
    }
    bool same = true;
    for (std::uint32_t index = 0; index < drawn.index_count && same; ++index) {
        same = static_cast<std::int32_t>(indices[drawn.first_index + index] - first) == entry.indices[index];
    }
    if (same) {
        return;
    }
    RenderingServer* server = RenderingServer::get_singleton();
    if (server == nullptr || !entry.mesh.is_valid()) {
        return;
    }
    const std::span<const vecto_runtime::Vertex> vertices = pose.vertices();
    const auto vertex_count = static_cast<std::int64_t>(entry.vertex_count);
    godot::PackedVector2Array positions;
    positions.resize(vertex_count);
    godot::PackedVector2Array uvs;
    uvs.resize(vertex_count);
    godot::PackedColorArray colors;
    colors.resize(vertex_count);
    for (std::int64_t vertex = 0; vertex < vertex_count; ++vertex) {
        const vecto_runtime::Vertex& source = vertices[first + static_cast<std::uint32_t>(vertex)];
        positions.set(vertex, godot::Vector2(source.x, source.y));
        uvs.set(vertex, godot::Vector2(source.u, source.v));
        colors.set(vertex, godot::Color(source.r, source.g, source.b, source.a));
    }
    godot::PackedInt32Array order;
    order.resize(static_cast<std::int64_t>(drawn.index_count));
    for (std::uint32_t index = 0; index < drawn.index_count; ++index) {
        entry.indices[index] = static_cast<std::int32_t>(indices[drawn.first_index + index] - first);
        order.set(static_cast<std::int64_t>(index), entry.indices[index]);
    }
    godot::Array arrays;
    arrays.resize(RenderingServer::ARRAY_MAX);
    arrays[RenderingServer::ARRAY_VERTEX] = positions;
    arrays[RenderingServer::ARRAY_TEX_UV] = uvs;
    arrays[RenderingServer::ARRAY_COLOR] = colors;
    arrays[RenderingServer::ARRAY_INDEX] = order;
    // The same flags as build(): the vertex and attribute layout, and with it the strides
    // upload() writes with, stay as they were.
    const godot::BitField<RenderingServer::ArrayFormat> flags(
        static_cast<std::uint64_t>(RenderingServer::ARRAY_FLAG_USE_2D_VERTICES) |
        static_cast<std::uint64_t>(RenderingServer::ARRAY_FLAG_USE_DYNAMIC_UPDATE));
    server->mesh_clear(entry.mesh);
    server->mesh_add_surface_from_arrays(entry.mesh, RenderingServer::PRIMITIVE_TRIANGLES, arrays, godot::Array(),
                                         godot::Dictionary(), flags);
    server->mesh_set_custom_aabb(entry.mesh, entry.aabb);
}

godot::PackedInt32Array MeshAttachmentRender::drawn_indices(std::uint32_t slot) const {
    RenderingServer* server = RenderingServer::get_singleton();
    if (server == nullptr) {
        return {};
    }
    for (const Entry& entry : entries_) {
        if (entry.slot != slot || !entry.mesh.is_valid()) {
            continue;
        }
        const godot::Array arrays = server->mesh_surface_get_arrays(entry.mesh, 0);
        if (arrays.size() > RenderingServer::ARRAY_INDEX) {
            return arrays[RenderingServer::ARRAY_INDEX];
        }
        return {};
    }
    return {};
}

}  // namespace vecto_godot
