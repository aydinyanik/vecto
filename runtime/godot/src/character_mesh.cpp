#include "character_mesh.hpp"

#include "sequence_render.hpp"  // GAME-033

#include <algorithm>
#include <cmath>

namespace vecto_godot {

namespace {

using vecto_runtime::AttachmentKind;
using vecto_runtime::AttachmentRecord;
using vecto_runtime::Character;
using vecto_runtime::kNone;

// Page of the attachment, or kNone when the attachment draws nothing in format 0.1.
std::uint32_t attachment_page(const Character& character, std::uint32_t attachment) {
    if (attachment == kNone || attachment >= character.attachment_count()) {
        return kNone;
    }
    const AttachmentRecord record = character.attachment(attachment);
    if (record.kind == static_cast<std::uint32_t>(AttachmentKind::sequence)) {
        return sequence_page(character, record);  // GAME-033 (sequence_render.cpp)
    }
    if (record.kind != static_cast<std::uint32_t>(AttachmentKind::region)) {
        return kNone;
    }
    const std::uint32_t region = character.region_attachment(record.data).region;
    return character.region(region).page;
}

void add_page(std::vector<std::uint32_t>& pages, std::uint32_t page) {
    if (page != kNone && std::find(pages.begin(), pages.end(), page) == pages.end()) {
        pages.push_back(page);
    }
}

}  // namespace

MeshLayout build_mesh_layout(const Character& character) {
    const std::uint32_t slot_count = character.slot_count();
    std::vector<std::vector<std::uint32_t>> pages(slot_count);
    for (std::uint32_t slot = 0; slot < slot_count; ++slot) {
        add_page(pages[slot], attachment_page(character, character.slot(slot).attachment));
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
                const auto attachment = static_cast<std::uint32_t>(value);
                add_page(pages[track.target], attachment_page(character, attachment));
            }
        }
    }

    MeshLayout layout;
    layout.slot_first.resize(slot_count);
    layout.slot_count.resize(slot_count);
    for (std::uint32_t slot = 0; slot < slot_count; ++slot) {
        std::sort(pages[slot].begin(), pages[slot].end());
        layout.slot_first[slot] = static_cast<std::uint32_t>(layout.quads.size());
        layout.slot_count[slot] = static_cast<std::uint32_t>(pages[slot].size());
        const auto blend = static_cast<vecto_runtime::BlendMode>(character.slot(slot).blend);
        for (const std::uint32_t page : pages[slot]) {
            const auto quad = static_cast<std::uint32_t>(layout.quads.size());
            layout.quads.push_back(QuadEntry{slot, page});
            if (!layout.runs.empty() && layout.runs.back().page == page && layout.runs.back().blend == blend) {
                ++layout.runs.back().quad_count;
            } else {
                layout.runs.push_back(MeshRun{page, blend, quad, 1});
            }
        }
    }
    return layout;
}

void fill_quads(const MeshLayout& layout, const vecto_runtime::Pose& pose, std::span<vecto_runtime::Vertex> out) {
    std::fill(out.begin(), out.end(), vecto_runtime::Vertex{0, 0, 0, 0, 0, 0, 0, 0});
    const std::span<const vecto_runtime::Vertex> vertices = pose.vertices();
    const std::span<const std::uint32_t> indices = pose.indices();
    for (const vecto_runtime::DrawItem& draw : pose.draws()) {
        if (draw.attachment < layout.mesh_attachment.size() && layout.mesh_attachment[draw.attachment]) {
            continue;  // GAME-010: mesh attachments draw through mesh_render.cpp
        }
        const std::uint32_t first = layout.slot_first[draw.slot];
        const std::uint32_t count = layout.slot_count[draw.slot];
        for (std::uint32_t quad = first; quad < first + count; ++quad) {
            if (layout.quads[quad].page != draw.page) {
                continue;
            }
            // Region quads are emitted as four vertices; their first index is vertex 0.
            const std::uint32_t source = indices[draw.first_index];
            std::copy_n(vertices.begin() + source, 4, out.begin() + static_cast<std::ptrdiff_t>(quad) * 4);
            break;
        }
    }
}

void Bounds::add(float x, float y) {
    if (empty) {
        min_x = max_x = x;
        min_y = max_y = y;
        empty = false;
        return;
    }
    min_x = std::min(min_x, x);
    min_y = std::min(min_y, y);
    max_x = std::max(max_x, x);
    max_y = std::max(max_y, y);
}

Bounds pose_bounds(const vecto_runtime::Pose& pose) {
    Bounds bounds;
    const std::span<const vecto_runtime::Vertex> vertices = pose.vertices();
    const std::span<const std::uint32_t> indices = pose.indices();
    for (const vecto_runtime::DrawItem& draw : pose.draws()) {
        for (std::uint32_t index = draw.first_index; index < draw.first_index + draw.index_count; ++index) {
            const vecto_runtime::Vertex& vertex = vertices[indices[index]];
            bounds.add(vertex.x, vertex.y);
        }
    }
    return bounds;
}

Bounds reach_bounds(vecto_runtime::Instance& instance, vecto_runtime::Pose& scratch) {
    Bounds bounds;
    const auto include = [&]() {
        instance.pose(scratch);
        const Bounds pose = pose_bounds(scratch);
        if (!pose.empty) {
            bounds.add(pose.min_x, pose.min_y);
            bounds.add(pose.max_x, pose.max_y);
        }
    };
    const Character& character = instance.character();
    for (std::uint32_t action = 0; action < character.action_count(); ++action) {
        instance.set_action_index(action);
        const auto frames = static_cast<std::uint32_t>(std::ceil(character.action(action).duration));
        for (std::uint32_t frame = 0; frame <= frames; ++frame) {
            instance.set_frame(static_cast<double>(frame));
            include();
        }
    }
    instance.set_action_index(kNone);
    instance.set_frame(0.0);
    include();
    return bounds;
}

}  // namespace vecto_godot
