// Fixed mesh layout for drawing a character's region attachments with Godot.
//
// Godot draws fastest when the mesh structure never changes and only the vertex data is
// rewritten in place. The pose, however, changes which attachments are visible and which
// atlas page they use (attachment swaps, visibility keys). So the layout reserves one
// quad per (slot, page) pair the slot can ever show, in slot draw order, and groups
// consecutive quads with the same page and blend mode into runs. Each run becomes one
// mesh surface with its own texture and material. Per frame, every quad is either
// filled from the pose or collapsed to a zero-area, transparent quad.
//
// No Godot types here: the layout is plain data built from the runtime core.
#pragma once

#include "vecto_runtime/instance.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace vecto_godot {

struct QuadEntry {
    std::uint32_t slot;
    std::uint32_t page;
};

struct MeshRun {
    std::uint32_t page;
    vecto_runtime::BlendMode blend;
    std::uint32_t first_quad;
    std::uint32_t quad_count;
};

struct MeshLayout {
    std::vector<QuadEntry> quads;
    std::vector<MeshRun> runs;
    // Quads of slot s are quads[slot_first[s] .. slot_first[s] + slot_count[s]).
    std::vector<std::uint32_t> slot_first;
    std::vector<std::uint32_t> slot_count;
    // GAME-010: true for each mesh attachment (set by split_runs_at_meshes); their draws
    // are not quads.
    std::vector<bool> mesh_attachment;
};

// Builds the layout from the slots' default attachments and every attachment key of
// every action.
MeshLayout build_mesh_layout(const vecto_runtime::Character& character);

// Writes 4 vertices per quad of the layout into `out` (size 4 * quads.size()) from a
// pose: quads the pose draws get its vertices, the others are collapsed (all zero).
void fill_quads(const MeshLayout& layout, const vecto_runtime::Pose& pose, std::span<vecto_runtime::Vertex> out);

struct Bounds {
    float min_x = 0;
    float min_y = 0;
    float max_x = 0;
    float max_y = 0;
    bool empty = true;

    void add(float x, float y);
};

// Bounds of the vertices the pose draws.
Bounds pose_bounds(const vecto_runtime::Pose& pose);

// Bounds that cover the setup pose and every action sampled at each whole frame, for
// culling. `instance` and `scratch` are used as working space; the instance's action and
// position are left at the setup pose, frame 0.
Bounds reach_bounds(vecto_runtime::Instance& instance, vecto_runtime::Pose& scratch);

}  // namespace vecto_godot
