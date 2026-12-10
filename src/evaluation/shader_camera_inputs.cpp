// Camera Projection cameras at resolution (docs/features/shader-graph.md 5.5).

#include "shader_camera_inputs.hpp"

#include "vecto/core/camera_intent.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/property_graph_node_kind.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/spatial.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>

namespace vecto::core {
namespace {

std::array<float, 4> row_of(const std::array<double, 4>& values) {
    return {float(values[0]), float(values[1]), float(values[2]), float(values[3])};
}

// A reference that names nothing: the artboard's output camera.
bool empty_reference(const GraphObjectReference& reference) {
    return reference.absolute ? reference.target.empty() : reference.path.empty();
}

// The view of camera object `id` with its artboard's frame, or the reason it has none.
std::optional<CameraView> camera_view(const Document& document, const Uuid& id, std::string& warning) {
    const auto* camera = camera_of(document, id);
    if (!camera) {
        warning = "Camera Projection reads a Camera object; choose one.";
        return std::nullopt;
    }
    const auto* board = document.owning_artboard(id);
    const auto world = spatial_world(document, id);
    const auto view_from_world = world && rigid(*world) ? inverse(*world) : std::nullopt;
    if (!board || !valid_camera(*camera) || !view_from_world || board->width <= 0 || board->height <= 0) {
        warning = "The chosen camera has an invalid lens or a scaled parent; Camera Projection reads 0.";
        return std::nullopt;
    }
    CameraView view;
    view.lens = *camera;
    view.world_to_view = *view_from_world;
    view.width = board->width;
    view.height = board->height;
    return view;
}

}  // namespace

ShaderCameraInput shader_camera_projection(const CameraView& view) {
    ShaderCameraInput result;
    const auto intrinsics = camera_intrinsics(view);
    const auto& m = view.world_to_view.m;
    const auto row = [&](std::size_t index) {
        return std::array<double, 4>{m[index * 4], m[index * 4 + 1], m[index * 4 + 2], m[index * 4 + 3]};
    };
    const auto r0 = row(0);
    const auto r1 = row(1);
    const auto r2 = row(2);
    std::array<double, 4> u{};
    std::array<double, 4> v{};
    // Perspective: pixel x = (fx x + cx z) / z; orthographic: fx x + cx (camera_intrinsics).
    for (std::size_t i = 0; i < 4; ++i) {
        const double centre_weight = intrinsics.orthographic ? (i == 3 ? 1.0 : 0.0) : r2[i];
        u[i] = (intrinsics.fx * r0[i] + intrinsics.cx * centre_weight) / view.width;
        v[i] = (intrinsics.fy * r1[i] + intrinsics.cy * centre_weight) / view.height;
    }
    result.u_row = row_of(u);
    result.v_row = row_of(v);
    result.w_row = intrinsics.orthographic ? std::array<float, 4>{0, 0, 0, 1} : row_of(r2);
    // The implicit front view composes every depth: everything is in front of it.
    result.depth_row = view.clip_depth ? row_of(r2) : std::array<float, 4>{0, 0, 0, 1};
    const auto world_from_view = inverse(view.world_to_view);
    if (world_from_view) {
        const auto& w = world_from_view->m;
        result.eye = intrinsics.orthographic
            ? std::array<float, 4>{float(-w[2]), float(-w[6]), float(-w[10]), 0.0f}
            : std::array<float, 4>{float(w[3]), float(w[7]), float(w[11]), 1.0f};
    }
    result.footprint = float(std::max(std::abs(intrinsics.fx) / view.width, std::abs(intrinsics.fy) / view.height));
    result.valid = world_from_view.has_value() && std::isfinite(result.footprint) && view.width > 0 && view.height > 0;
    return result;
}

std::shared_ptr<const std::vector<ShaderCameraInput>> shader_camera_inputs(const Document& document,
                                                                           const Uuid& material,
                                                                           const NodeGraphTag& graph,
                                                                           const Uuid& owner) {
    std::shared_ptr<std::vector<ShaderCameraInput>> inputs;
    for (const auto& node : graph.nodes) {
        if (node.kind != PropertyGraphNodeKind::shader_camera_projection) {
            continue;
        }
        if (!inputs) {
            inputs = std::make_shared<std::vector<ShaderCameraInput>>();
        }
        std::optional<CameraView> view;
        std::string warning;
        const auto* shaded_board = owner.empty() ? nullptr : document.owning_artboard(owner);
        if (empty_reference(node.reference)) {
            if (shaded_board) {
                view = output_camera_view(document, *shaded_board, &warning);
            }
        } else if (const auto target = resolve_graph_reference(document, material, node.reference, &warning)) {
            warning.clear();
            view = camera_view(document, *target, warning);
            const auto* camera_board = document.owning_artboard(*target);
            if (view && shaded_board && camera_board && camera_board->id != shaded_board->id) {
                warning = "The camera is on another artboard; its frame is placed as if both artboards shared "
                          "their origin.";
            }
        }
        ShaderCameraInput input = view ? shader_camera_projection(*view) : ShaderCameraInput{};
        input.node = node.id;
        input.warning = std::move(warning);
        inputs->push_back(std::move(input));
    }
    return inputs;
}

}  // namespace vecto::core
