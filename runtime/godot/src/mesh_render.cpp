#include "mesh_render.hpp"

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/transform2d.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <span>
#include <utility>

namespace vecto_godot {

namespace {

using godot::RenderingServer;
using vecto_runtime::AttachmentKind;
using vecto_runtime::Character;
using vecto_runtime::kNone;

bool is_mesh(const Character& character, std::uint32_t attachment) {
    return attachment != kNone && attachment < character.attachment_count() &&
           character.attachment(attachment).kind == static_cast<std::uint32_t>(AttachmentKind::mesh);
}

void add_mesh(const Character& character, std::vector<std::uint32_t>& meshes, std::uint32_t attachment) {
    if (is_mesh(character, attachment) && std::find(meshes.begin(), meshes.end(), attachment) == meshes.end()) {
        meshes.push_back(attachment);
    }
}

// The mesh attachments each slot can show: its default attachment and every attachment
// key of every action.
std::vector<std::vector<std::uint32_t>> slot_meshes(const Character& character) {
    std::vector<std::vector<std::uint32_t>> meshes(character.slot_count());
    for (std::uint32_t slot = 0; slot < character.slot_count(); ++slot) {
        add_mesh(character, meshes[slot], character.slot(slot).attachment);
    }
    for (std::uint32_t index = 0; index < character.track_count(); ++index) {
        const vecto_runtime::TrackRecord track = character.track(index);
        if (track.target_kind != static_cast<std::uint32_t>(vecto_runtime::TargetKind::slot) ||
            track.channel != static_cast<std::uint32_t>(vecto_runtime::Channel::attachment)) {
            continue;
        }
        for (std::uint32_t key = 0; key < track.key_count; ++key) {
            const float value = character.key(track.first_key + key).value;
            if (value >= 0.0f) {
                add_mesh(character, meshes[track.target], static_cast<std::uint32_t>(value));
            }
        }
    }
    for (auto& list : meshes) {
        std::sort(list.begin(), list.end());
    }
    return meshes;
}

// Same as vecto_character.cpp: 2D positions in the vertex buffer, UV and color in the
// attribute buffer, 32-bit indices; both buffers are rewritten in place.
std::uint64_t surface_format() {
    return static_cast<std::uint64_t>(RenderingServer::ARRAY_FORMAT_VERTEX) |
           static_cast<std::uint64_t>(RenderingServer::ARRAY_FORMAT_TEX_UV) |
           static_cast<std::uint64_t>(RenderingServer::ARRAY_FORMAT_COLOR) |
           static_cast<std::uint64_t>(RenderingServer::ARRAY_FORMAT_INDEX) |
           static_cast<std::uint64_t>(RenderingServer::ARRAY_FLAG_USE_2D_VERTICES) |
           static_cast<std::uint64_t>(RenderingServer::ARRAY_FLAG_USE_DYNAMIC_UPDATE);
}

std::uint8_t unorm8(float value) {
    const float clamped = std::clamp(value, 0.0f, 1.0f);
    return static_cast<std::uint8_t>(std::lround(clamped * 255.0f));
}

}  // namespace

void split_runs_at_meshes(MeshLayout& layout, const Character& character) {
    layout.mesh_attachment.assign(character.attachment_count(), false);
    for (std::uint32_t attachment = 0; attachment < character.attachment_count(); ++attachment) {
        layout.mesh_attachment[attachment] = is_mesh(character, attachment);
    }
    const std::vector<std::vector<std::uint32_t>> meshes = slot_meshes(character);
    std::vector<bool> mesh_slot(meshes.size(), false);
    bool any = false;
    for (std::size_t slot = 0; slot < meshes.size(); ++slot) {
        mesh_slot[slot] = !meshes[slot].empty();
        any = any || mesh_slot[slot];
    }
    if (!any) {
        return;
    }
    const auto straddles = [&](std::uint32_t from, std::uint32_t to) {
        if (from >= to) {
            return false;
        }
        for (std::uint32_t slot = from; slot <= to; ++slot) {
            if (mesh_slot[slot]) {
                return true;
            }
        }
        return false;
    };
    std::vector<MeshRun> runs;
    for (std::uint32_t quad = 0; quad < static_cast<std::uint32_t>(layout.quads.size()); ++quad) {
        const QuadEntry& entry = layout.quads[quad];
        const auto blend = static_cast<vecto_runtime::BlendMode>(character.slot(entry.slot).blend);
        if (!runs.empty()) {
            MeshRun& last = runs.back();
            const std::uint32_t previous_slot = layout.quads[quad - 1].slot;
            if (last.page == entry.page && last.blend == blend && !straddles(previous_slot, entry.slot)) {
                ++last.quad_count;
                continue;
            }
        }
        runs.push_back(MeshRun{entry.page, blend, quad, 1});
    }
    layout.runs = std::move(runs);
}

bool MeshAttachmentRender::build(const Character& character, const MeshLayout& layout,
                                 const std::vector<godot::RID>& run_items, godot::RID parent,
                                 const godot::TypedArray<godot::Texture2D>& pages, std::array<godot::RID, 4>& shaders,
                                 ShaderCode shader_code, const godot::AABB& aabb) {
    free();
    RenderingServer* server = RenderingServer::get_singleton();
    if (server == nullptr) {
        return true;
    }
    const godot::BitField<RenderingServer::ArrayFormat> format(surface_format());
    const godot::BitField<RenderingServer::ArrayFormat> flags(
        static_cast<std::uint64_t>(RenderingServer::ARRAY_FLAG_USE_2D_VERTICES) |
        static_cast<std::uint64_t>(RenderingServer::ARRAY_FLAG_USE_DYNAMIC_UPDATE));
    const std::vector<std::vector<std::uint32_t>> meshes = slot_meshes(character);

    for (std::uint32_t slot = 0; slot < static_cast<std::uint32_t>(meshes.size()); ++slot) {
        for (const std::uint32_t attachment : meshes[slot]) {
            const vecto_runtime::MeshRecord mesh = character.mesh(character.attachment(attachment).data);
            const std::uint32_t page_index = character.region(mesh.region).page;
            const auto vertex_count = static_cast<std::int64_t>(mesh.vertex_count);
            Entry entry;
            entry.slot = slot;
            entry.attachment = attachment;
            entry.vertex_count = mesh.vertex_count;
            entry.vertex_stride =
                server->mesh_surface_get_format_vertex_stride(format, static_cast<int>(vertex_count));
            entry.position_offset = server->mesh_surface_get_format_offset(format, static_cast<int>(vertex_count),
                                                                           RenderingServer::ARRAY_VERTEX);
            entry.attribute_stride =
                server->mesh_surface_get_format_attribute_stride(format, static_cast<int>(vertex_count));
            entry.uv_offset = server->mesh_surface_get_format_offset(format, static_cast<int>(vertex_count),
                                                                     RenderingServer::ARRAY_TEX_UV);
            entry.color_offset = server->mesh_surface_get_format_offset(format, static_cast<int>(vertex_count),
                                                                        RenderingServer::ARRAY_COLOR);
            if (entry.vertex_stride < entry.position_offset + 2 * sizeof(float) ||
                entry.attribute_stride < entry.uv_offset + 2 * sizeof(float) ||
                entry.attribute_stride < entry.color_offset + 4) {
                godot::UtilityFunctions::push_error("VectoCharacter: unexpected vertex layout; drawing disabled.");
                free();
                return false;
            }
            entry.vertex_bytes.resize(entry.vertex_stride * vertex_count);
            entry.attribute_bytes.resize(entry.attribute_stride * vertex_count);

            godot::PackedVector2Array positions;
            positions.resize(vertex_count);
            godot::PackedVector2Array uvs;
            uvs.resize(vertex_count);
            godot::PackedColorArray colors;
            colors.resize(vertex_count);
            godot::PackedInt32Array indices;
            indices.resize(static_cast<std::int64_t>(mesh.triangle_count) * 3);
            for (std::uint32_t triangle = 0; triangle < mesh.triangle_count; ++triangle) {
                const vecto_runtime::MeshTriangleRecord record = character.mesh_triangle(mesh.first_triangle + triangle);
                indices.set(static_cast<std::int64_t>(triangle) * 3, static_cast<std::int32_t>(record.a));
                indices.set(static_cast<std::int64_t>(triangle) * 3 + 1, static_cast<std::int32_t>(record.b));
                indices.set(static_cast<std::int64_t>(triangle) * 3 + 2, static_cast<std::int32_t>(record.c));
            }
            godot::Array arrays;
            arrays.resize(RenderingServer::ARRAY_MAX);
            arrays[RenderingServer::ARRAY_VERTEX] = positions;
            arrays[RenderingServer::ARRAY_TEX_UV] = uvs;
            arrays[RenderingServer::ARRAY_COLOR] = colors;
            arrays[RenderingServer::ARRAY_INDEX] = indices;

            entry.mesh = server->mesh_create();
            server->mesh_add_surface_from_arrays(entry.mesh, RenderingServer::PRIMITIVE_TRIANGLES, arrays,
                                                 godot::Array(), godot::Dictionary(), flags);
            server->mesh_set_custom_aabb(entry.mesh, aabb);

            const auto blend = static_cast<vecto_runtime::BlendMode>(character.slot(slot).blend);
            godot::RID& shader = shaders[static_cast<std::size_t>(blend)];
            if (!shader.is_valid()) {
                shader = server->shader_create();
                server->shader_set_code(shader, shader_code(blend));
            }
            entry.material = server->material_create();
            server->material_set_shader(entry.material, shader);

            godot::RID texture;
            if (page_index < static_cast<std::uint32_t>(pages.size())) {
                const godot::Ref<godot::Texture2D> page = pages[static_cast<std::int64_t>(page_index)];
                if (page.is_valid()) {
                    texture = page->get_rid();
                }
            }
            if (!texture.is_valid()) {
                godot::UtilityFunctions::push_warning("VectoCharacter: atlas page ", page_index,
                                                      " has no texture; its attachments draw untextured.");
            }
            const bool nearest = character.page(page_index).filter ==
                                 static_cast<std::uint32_t>(vecto_runtime::TextureFilter::nearest);
            entry.item = server->canvas_item_create();
            server->canvas_item_set_parent(entry.item, parent);
            server->canvas_item_set_material(entry.item, entry.material);
            server->canvas_item_set_default_texture_filter(
                entry.item, nearest ? RenderingServer::CANVAS_ITEM_TEXTURE_FILTER_NEAREST
                                    : RenderingServer::CANVAS_ITEM_TEXTURE_FILTER_LINEAR);
            server->canvas_item_set_default_texture_repeat(entry.item,
                                                           RenderingServer::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
            server->canvas_item_add_mesh(entry.item, entry.mesh, godot::Transform2D(),
                                         godot::Color(1.0f, 1.0f, 1.0f, 1.0f), texture);
            remember_indices(entry, indices);  // GAME-012
            entry.aabb = aabb;                 // GAME-012
            entries_.push_back(entry);
        }
    }
    if (entries_.empty()) {
        return true;
    }

    // Back-to-front by slot: each run sits at its first quad's slot (split_runs_at_meshes
    // keeps runs from straddling a mesh slot), each mesh at its slot.
    std::vector<std::pair<std::uint32_t, godot::RID>> order;
    for (std::size_t run = 0; run < layout.runs.size() && run < run_items.size(); ++run) {
        order.emplace_back(layout.quads[layout.runs[run].first_quad].slot, run_items[run]);
    }
    for (const Entry& entry : entries_) {
        order.emplace_back(entry.slot, entry.item);
    }
    std::stable_sort(order.begin(), order.end(),
                     [](const auto& left, const auto& right) { return left.first < right.first; });
    for (std::size_t index = 0; index < order.size(); ++index) {
        server->canvas_item_set_draw_index(order[index].second, static_cast<int>(index));
    }
    return true;
}

void MeshAttachmentRender::upload(const vecto_runtime::Pose& pose) {
    RenderingServer* server = RenderingServer::get_singleton();
    if (server == nullptr) {
        return;
    }
    const std::span<const vecto_runtime::Vertex> vertices = pose.vertices();
    const std::span<const std::uint32_t> indices = pose.indices();
    for (Entry& entry : entries_) {
        // The pose's draw of this slot and attachment; its vertices are consecutive from
        // the smallest index.
        const vecto_runtime::DrawItem* drawn = nullptr;
        for (const vecto_runtime::DrawItem& draw : pose.draws()) {
            if (draw.slot == entry.slot && draw.attachment == entry.attachment) {
                drawn = &draw;
                break;
            }
        }
        std::uint32_t first = 0;
        if (drawn != nullptr) {
            first = indices[drawn->first_index];
            for (std::uint32_t index = 0; index < drawn->index_count; ++index) {
                first = std::min(first, indices[drawn->first_index + index]);
            }
            refresh_indices(entry, pose, *drawn, first);  // GAME-012: a new In Front order
        }
        std::uint8_t* positions = entry.vertex_bytes.ptrw();
        std::uint8_t* attributes = entry.attribute_bytes.ptrw();
        for (std::uint32_t vertex = 0; vertex < entry.vertex_count; ++vertex) {
            vecto_runtime::Vertex source{0, 0, 0, 0, 0, 0, 0, 0};
            if (drawn != nullptr) {
                source = vertices[first + vertex];
            }
            const float position[2] = {source.x, source.y};
            const float uv[2] = {source.u, source.v};
            const std::uint8_t color[4] = {unorm8(source.r), unorm8(source.g), unorm8(source.b), unorm8(source.a)};
            std::memcpy(positions + static_cast<std::size_t>(vertex) * entry.vertex_stride + entry.position_offset,
                        position, sizeof(position));
            std::uint8_t* attribute = attributes + static_cast<std::size_t>(vertex) * entry.attribute_stride;
            std::memcpy(attribute + entry.uv_offset, uv, sizeof(uv));
            std::memcpy(attribute + entry.color_offset, color, sizeof(color));
        }
        server->mesh_surface_update_vertex_region(entry.mesh, 0, 0, entry.vertex_bytes);
        server->mesh_surface_update_attribute_region(entry.mesh, 0, 0, entry.attribute_bytes);
    }
}

void MeshAttachmentRender::free() {
    bool owns = false;
    for (const Entry& entry : entries_) {
        owns = owns || entry.item.is_valid() || entry.mesh.is_valid() || entry.material.is_valid();
    }
    RenderingServer* server = owns ? RenderingServer::get_singleton() : nullptr;
    if (server != nullptr) {
        for (Entry& entry : entries_) {
            for (godot::RID* rid : {&entry.item, &entry.mesh, &entry.material}) {
                if (rid->is_valid()) {
                    server->free_rid(*rid);
                }
            }
        }
    }
    entries_.clear();
}

}  // namespace vecto_godot
