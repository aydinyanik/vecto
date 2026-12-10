// GAME-010: drawing a character's mesh attachments with Godot.
//
// Each (slot, mesh attachment) pair a slot can ever show gets its own child canvas item
// and RenderingServer mesh, created once with the dynamic-update flag: its triangles
// never change, and each pose rewrites the vertex buffer (skinned positions) and the
// attribute buffer (UVs and tint) in place. A mesh the pose does not draw is collapsed
// to zero-area, transparent vertices. Region quads keep their runs (character_mesh.hpp);
// runs are split at slots that can show a mesh, and every run and mesh item gets its
// draw index from its slot, so that the back-to-front slot order holds.
// GAME-012: a Live Mesh attachment's triangle order changes when a keyed In Front changes
// it; that pose rebuilds the item's surface with the new order (mesh_order_render.cpp).
#pragma once

#include "character_mesh.hpp"

#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>  // GAME-012
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/transform2d.hpp>  // GAME-052
#include <godot_cpp/variant/typed_array.hpp>

#include <array>
#include <cstdint>
#include <utility>  // GAME-035
#include <vector>

namespace vecto_godot {

// Splits runs of `layout` so that no run holds quads on both sides of a slot that can
// show a mesh attachment, and marks the mesh attachments (MeshLayout::mesh_attachment).
void split_runs_at_meshes(MeshLayout& layout, const vecto_runtime::Character& character);

class MeshAttachmentRender {
public:
    using ShaderCode = const char* (*)(vecto_runtime::BlendMode);

    // Creates the mesh items under `parent` and sets the draw index of the run items
    // (one per layout run, in run order) and the mesh items by slot order. Shaders are
    // shared with the runs through `shaders`, created on first use from `shader_code`.
    // Returns false (and frees what it made) when the vertex layout is unexpected.
    bool build(const vecto_runtime::Character& character, const MeshLayout& layout,
               const std::vector<godot::RID>& run_items, godot::RID parent,
               const godot::TypedArray<godot::Texture2D>& pages, std::array<godot::RID, 4>& shaders,
               ShaderCode shader_code, const godot::AABB& aabb);
    // Writes the pose's mesh vertices into every mesh item.
    void upload(const vecto_runtime::Pose& pose);
    // Frees the mesh items (not the shared shaders).
    void free();
    bool empty() const {
        return entries_.empty();
    }
    // GAME-012: the index buffer of the first mesh item of `slot`, read back from the
    // RenderingServer (empty when there is none).
    godot::PackedInt32Array drawn_indices(std::uint32_t slot) const;
    // GAME-052 (mesh_render_lod.cpp): every mesh item's transform (the flip) and culling bounds.
    void set_transform(const godot::Transform2D& transform);
    void set_aabb(const godot::AABB& aabb);
    // GAME-034 (clip_render.cpp): each mesh item's slot and material.
    std::size_t item_count() const {
        return entries_.size();
    }
    std::uint32_t item_slot(std::size_t index) const {
        return entries_[index].slot;
    }
    godot::RID item_material(std::size_t index) const {
        return entries_[index].material;
    }
    // GAME-035 (draw_order_render.cpp): every mesh item with its slot.
    void slot_items(std::vector<std::pair<std::uint32_t, godot::RID>>& out) const;

private:
    struct Entry {
        std::uint32_t slot = 0;
        std::uint32_t attachment = 0;
        std::uint32_t vertex_count = 0;
        godot::RID item;
        godot::RID mesh;
        godot::RID material;
        godot::PackedByteArray vertex_bytes;
        godot::PackedByteArray attribute_bytes;
        std::uint32_t vertex_stride = 0;
        std::uint32_t position_offset = 0;
        std::uint32_t attribute_stride = 0;
        std::uint32_t uv_offset = 0;
        std::uint32_t color_offset = 0;
        // GAME-012: the index buffer the item holds (relative to its first vertex) and its bounds.
        std::vector<std::int32_t> indices;
        godot::AABB aabb;
    };

    // GAME-012 (mesh_order_render.cpp): index-buffer updates when In Front re-stacks a mesh.
    static void remember_indices(Entry& entry, const godot::PackedInt32Array& indices);
    void refresh_indices(Entry& entry, const vecto_runtime::Pose& pose, const vecto_runtime::DrawItem& drawn,
                         std::uint32_t first);

    std::vector<Entry> entries_;
};

}  // namespace vecto_godot
