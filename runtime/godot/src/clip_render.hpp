// GAME-034: drawing clipped slots with Godot (runtime/spec/format.md section 23.3).
//
// A clipped slot draws through a variant of its blend mode's shader that multiplies every
// texel by the coverage of the clip shape at that fragment: each fragment maps its canvas
// position into the clip node's frame (two uniforms written per pose) and tests every edge of
// the shape (a uniform array set once). This costs no extra draw call and no render target or
// back-buffer copy; a run of quads only splits where the clip changes, which adds one draw per
// split. The edge is antialiased across about one pixel from the distance to the nearest edge.
#pragma once

#include "character_mesh.hpp"
#include "mesh_render.hpp"

#include <godot_cpp/variant/rid.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace vecto_godot {

// Splits runs of `layout` so that every run's quads share one clip (or none).
void split_runs_at_clips(MeshLayout& layout, const vecto_runtime::Character& character);

class ClipRender {
public:
    // Gives every run material (one per layout run, in run order) and every mesh item material
    // whose slot is clipped the clip shader of its blend mode, with the clip's edges.
    void build(const vecto_runtime::Character& character, const MeshLayout& layout,
               const std::vector<godot::RID>& run_materials, const MeshAttachmentRender& meshes,
               MeshAttachmentRender::ShaderCode shader_code);
    // Writes each clip's frame of the last pose into its materials.
    void upload(const vecto_runtime::Instance& instance);
    // Frees the clip shaders (call after the materials that use them are freed).
    void free();
    bool empty() const {
        return materials_.empty();
    }

private:
    struct Entry {
        godot::RID material;
        std::uint32_t shape = 0;
    };
    std::vector<Entry> materials_;
    std::array<godot::RID, 4> shaders_{};
};

}  // namespace vecto_godot
