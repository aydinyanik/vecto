// GAME-034: clipped slots (clip_render.hpp).

#include "clip_render.hpp"

#include "vecto_runtime/clip_bounds.hpp"

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector4.hpp>

namespace vecto_godot {

namespace {

using godot::RenderingServer;
using vecto_runtime::Character;
using vecto_runtime::kNone;

// Declarations added in front of vertex(): the clip's edges (a, b per vec4) in the clip
// node's frame, the map from canvas space into that frame, and the coverage test (winding
// number under the fill rule; the distance to the nearest edge antialiases about one pixel).
constexpr const char* kClipDeclarations = R"(uniform int vecto_clip_count = 0;
uniform bool vecto_clip_even_odd = false;
uniform vec4 vecto_clip_edges[64];
uniform vec4 vecto_clip_basis = vec4(1.0, 0.0, 0.0, 1.0);
uniform vec2 vecto_clip_origin = vec2(0.0);

varying vec2 vecto_clip_point;

float vecto_clip_coverage(vec2 p, float pixel) {
	int winding = 0;
	float nearest = 1e30;
	for (int i = 0; i < 64; i++) {
		if (i >= vecto_clip_count) {
			break;
		}
		vec2 a = vecto_clip_edges[i].xy;
		vec2 b = vecto_clip_edges[i].zw;
		vec2 ab = b - a;
		float t = clamp(dot(p - a, ab) / max(dot(ab, ab), 1e-12), 0.0, 1.0);
		nearest = min(nearest, length(p - a - ab * t));
		float side = ab.x * (p.y - a.y) - (p.x - a.x) * ab.y;
		if (a.y <= p.y) {
			if (b.y > p.y && side > 0.0) {
				winding += 1;
			}
		} else if (b.y <= p.y && side < 0.0) {
			winding -= 1;
		}
	}
	bool inside = vecto_clip_even_odd ? (abs(winding) % 2 == 1) : (winding != 0);
	return clamp(0.5 + (inside ? nearest : -nearest) / pixel, 0.0, 1.0);
}

)";

constexpr const char* kClipFragmentStart = R"(void fragment() {
	vec2 vecto_clip_at = vecto_clip_basis.xy * vecto_clip_point.x + vecto_clip_basis.zw * vecto_clip_point.y + vecto_clip_origin;
	float vecto_clip = vecto_clip_coverage(vecto_clip_at, max(length(fwidth(vecto_clip_at)) * 0.70710678, 1e-6));
)";

// The blend mode's shader with every texel multiplied by the clip's coverage, so each mode's
// fixed-function blend sees a source that fades out where the clip ends.
godot::String clip_code(const char* base) {
    godot::String code(base);
    code = code.replace("void vertex() {\n", godot::String(kClipDeclarations) + "void vertex() {\n\tvecto_clip_point = VERTEX;\n");
    code = code.replace("void fragment() {\n", kClipFragmentStart);
    code = code.replace("texture(TEXTURE, UV)", "(texture(TEXTURE, UV) * vecto_clip)");
    return code;
}

// The shape's edges as (a.x, a.y, b.x, b.y), contour by contour, padded to 64 edges.
godot::PackedFloat32Array clip_edges(const Character& character, const vecto_runtime::ShapeRecord& shape,
                                     std::int64_t& count) {
    godot::PackedFloat32Array edges;
    edges.resize(static_cast<std::int64_t>(vecto_runtime::kMaximumClipPoints) * 4);
    edges.fill(0.0f);
    count = 0;
    for (std::uint32_t index = 0; index < shape.contour_count; ++index) {
        const vecto_runtime::ShapeContourRecord contour = character.shape_contour(shape.first_contour + index);
        for (std::uint32_t point = 0; point < contour.point_count; ++point) {
            const std::uint32_t next = point + 1 == contour.point_count ? 0 : point + 1;
            const vecto_runtime::ShapePointRecord a = character.shape_point(contour.first_point + point);
            const vecto_runtime::ShapePointRecord b = character.shape_point(contour.first_point + next);
            edges.set(count * 4, a.x);
            edges.set(count * 4 + 1, a.y);
            edges.set(count * 4 + 2, b.x);
            edges.set(count * 4 + 3, b.y);
            ++count;
        }
    }
    return edges;
}

}  // namespace

void split_runs_at_clips(MeshLayout& layout, const Character& character) {
    if (character.shape_count() == 0) {
        return;
    }
    std::vector<MeshRun> runs;
    for (const MeshRun& run : layout.runs) {
        std::uint32_t first = run.first_quad;
        std::uint32_t clip = vecto_runtime::clip_of_slot(character, layout.quads[first].slot);
        for (std::uint32_t quad = run.first_quad + 1; quad < run.first_quad + run.quad_count; ++quad) {
            const std::uint32_t next = vecto_runtime::clip_of_slot(character, layout.quads[quad].slot);
            if (next != clip) {
                runs.push_back(MeshRun{run.page, run.blend, first, quad - first});
                first = quad;
                clip = next;
            }
        }
        runs.push_back(MeshRun{run.page, run.blend, first, run.first_quad + run.quad_count - first});
    }
    layout.runs = std::move(runs);
}

void ClipRender::build(const Character& character, const MeshLayout& layout,
                       const std::vector<godot::RID>& run_materials, const MeshAttachmentRender& meshes,
                       MeshAttachmentRender::ShaderCode shader_code) {
    free();
    if (character.shape_count() == 0) {
        return;
    }
    RenderingServer* server = RenderingServer::get_singleton();
    const auto clip_material = [&](godot::RID material, std::uint32_t slot) {
        const std::uint32_t shape = vecto_runtime::clip_of_slot(character, slot);
        if (shape == kNone || !material.is_valid()) {
            return;
        }
        const auto blend = static_cast<vecto_runtime::BlendMode>(character.slot(slot).blend);
        godot::RID& shader = shaders_[static_cast<std::size_t>(blend)];
        if (!shader.is_valid()) {
            shader = server->shader_create();
            server->shader_set_code(shader, clip_code(shader_code(blend)));
        }
        server->material_set_shader(material, shader);
        const vecto_runtime::ShapeRecord record = character.shape(shape);
        std::int64_t count = 0;
        const godot::PackedFloat32Array edges = clip_edges(character, record, count);
        server->material_set_param(material, "vecto_clip_edges", edges);
        server->material_set_param(material, "vecto_clip_count", count);
        server->material_set_param(material, "vecto_clip_even_odd",
                                   record.fill_rule ==
                                       static_cast<std::uint32_t>(vecto_runtime::ShapeFillRule::even_odd));
        materials_.push_back(Entry{material, shape});
    };
    for (std::size_t run = 0; run < layout.runs.size() && run < run_materials.size(); ++run) {
        clip_material(run_materials[run], layout.quads[layout.runs[run].first_quad].slot);
    }
    for (std::size_t item = 0; item < meshes.item_count(); ++item) {
        clip_material(meshes.item_material(item), meshes.item_slot(item));
    }
}

void ClipRender::upload(const vecto_runtime::Instance& instance) {
    if (materials_.empty()) {
        return;
    }
    RenderingServer* server = RenderingServer::get_singleton();
    std::uint32_t shape = kNone;
    godot::Vector4 basis;
    godot::Vector2 origin;
    for (const Entry& entry : materials_) {
        if (entry.shape != shape) {
            shape = entry.shape;
            double frame[6];
            (void)vecto_runtime::shape_inverse_frame(instance, shape, frame);
            basis = godot::Vector4(static_cast<float>(frame[0]), static_cast<float>(frame[1]),
                                   static_cast<float>(frame[2]), static_cast<float>(frame[3]));
            origin = godot::Vector2(static_cast<float>(frame[4]), static_cast<float>(frame[5]));
        }
        server->material_set_param(entry.material, "vecto_clip_basis", basis);
        server->material_set_param(entry.material, "vecto_clip_origin", origin);
    }
}

void ClipRender::free() {
    materials_.clear();
    RenderingServer* server = RenderingServer::get_singleton();
    for (godot::RID& shader : shaders_) {
        if (shader.is_valid() && server != nullptr) {
            server->free_rid(shader);
        }
        shader = godot::RID();
    }
}

}  // namespace vecto_godot
