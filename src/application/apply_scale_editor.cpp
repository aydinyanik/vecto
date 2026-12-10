// Apply Scale: bakes an image's or Paint Layer's Transform scale into its pixels.
#include "rasterize_tiles.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/transform_prefix_space.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
using namespace rasterize_detail;
namespace {
ActionResult failure(std::string message) { return {false, "Apply Scale: " + std::move(message)}; }

// The position/rotation/scale/origin part of a transform, without its input-space prefix.
AffineTransform local_trs(const TransformIntent& transform) {
  TransformIntent local;
  local.position = transform.position;
  local.rotation = transform.rotation;
  local.scale = transform.scale;
  local.origin = transform.origin;
  local.affine = transform.affine;
  return affine_from(local);
}

bool scale_track(const AnimationTrack& track) {
  return track.property == kTransformScaleX || track.property == kTransformScaleY;
}

bool origin_track(const AnimationTrack& track) {
  return track.property == kTransformOriginX || track.property == kTransformOriginY;
}

bool transform_track(const AnimationTrack& track) {
  return track.property.starts_with("transform.");
}

// One selected object's planned change, validated before any document edit.
struct Plan final {
  Uuid id;
  std::string name;
  TransformIntent next;             // The object's new base transform (scale 100%).
  Point scale{1, 1};                // The applied (sampled) scale, signed.
  bool rasterize{};                 // An image becomes a Paint Layer.
  bool resample{};                  // Pixels are re-rendered at the applied scale.
  bool discard_scale_keys{};
  std::vector<std::pair<Uuid, TransformIntent>> children;  // Compensated base transforms.
};
}  // namespace

ActionResult PaintLayerCommands::apply_scale(const BranchRasterizer& rasterizer) {
  if (!rasterizer) return failure("the output renderer is unavailable");
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("open a document and finish the active edit first");
  const auto& document = editor_.session_.document;
  std::vector<Uuid> targets;
  for (const auto& id : document.hierarchy_roots(editor_.session_.selection.ordered))
    if (document.raster.find_image(id) || document.raster.find_paint_layer(id)) targets.push_back(id);
  if (targets.empty()) return failure("select the images or Paint Layers whose scale to apply");
  editor_.motion.end_motion_audition();
  const auto sampled = sampled_document_at_frame(document, editor_.timeline_.current_frame,
                                                 document.mutation_revision(), {});
  const auto& tracks = document.base_animation_tracks();

  std::vector<Plan> plans;
  for (const auto& id : targets) {
    const auto* object = document.object_of(id);
    const auto* base = document.transform_of(id);
    const auto* current = sampled->transform_of(id);
    if (!object || !base || !current) return failure("the selection changed; try again");
    Plan plan{id, object->name, *base, {}, {}, {}, {}, {}};
    const auto& name = plan.name;
    if (const auto* image = document.raster.find_image(id)) {
      if (image->video || is_editorial_audio(*image))
        return failure(name + " is a video; video keeps its Transform scale");
      if (image->gltf) return failure(name + " is a 3D model; it keeps its Transform scale");
    } else if (const auto* layer = document.raster.find_paint_layer(id)) {
      if (layer->indexed) return failure(name + " uses Indexed Color; convert it to RGBA first");
      if (layer->floating) return failure(name + " has floating pixels; place them first");
    }
    if (document.effective_lock(id, LockScope::transform)) return failure(name + "'s transform is locked");
    if (current->spatial != SpatialTransformIntent{})
      return failure(name + " has a 3D transform; Apply Scale works on 2D transforms only");
    const auto decomposed = decompose(local_trs(*current), current->origin);
    if (!decomposed || decomposed->affine) return failure(name + " has shear; remove it first");
    // TRS scale keeps its authored reflection axis. Decomposition can move a
    // negative X scale into Rotation, whose animation remains after Apply Scale.
    plan.scale = current->affine ? decomposed->scale : current->scale;
    const bool keyed_scale = std::ranges::any_of(tracks, [&](const AnimationTrack& track) {
      return track.owner == id && scale_track(track);
    });
    const bool unit = std::abs(plan.scale.x - 1) < 1e-9 && std::abs(plan.scale.y - 1) < 1e-9;
    if (unit && !keyed_scale) continue;
    if (std::ranges::any_of(tracks, [&](const AnimationTrack& track) {
          return track.owner == id && origin_track(track); }))
      return failure(name + "'s pivot is animated; remove its Origin keys first");
    const auto* children = document.children_of(id);
    const bool has_children = children && !children->empty();
    if (keyed_scale && has_children)
      return failure(name + "'s scale is animated and it has children; remove the Scale keys first");
    plan.discard_scale_keys = keyed_scale;
    plan.resample = !unit;
    plan.rasterize = plan.resample && document.raster.find_image(id);

    // The object keeps its position and rotation; its local space becomes the scaled
    // one, so the pivot moves with it: local p' = D p and origin' = D origin.
    plan.next.affine.reset();
    // Ordinary TRS retains authored Position/Rotation; their sampled values are
    // still supplied by the surviving tracks. Affine input needs explicit channels.
    if (current->affine) {
      plan.next.position = decomposed->position;
      plan.next.rotation = decomposed->rotation;
    }
    plan.next.scale = {1, 1};
    plan.next.origin = {plan.scale.x * current->origin.x, plan.scale.y * current->origin.y};

    // Children keep their world placement: their input space loses D, so each local
    // TRS becomes Q^-1 D Q TRS, where Q is the child's input space inside the parent.
    const AffineTransform scale_matrix{plan.scale.x, 0, 0, plan.scale.y, 0, 0};
    const auto parent_world = sampled->world_matrix(id);
    const auto parent_inverse = parent_world ? inverse(*parent_world) : std::nullopt;
    if (has_children && plan.resample) for (const auto& child : *children) {
      const auto* child_transform = sampled->transform_of(child);
      const auto* child_base = document.transform_of(child);
      if (!child_transform || !child_base) continue;
      const auto* child_object = document.object_of(child);
      const std::string child_name = child_object ? child_object->name : std::string("a child");
      if (document.effective_lock(child, LockScope::transform))
        return failure(child_name + "'s transform is locked; it could not stay in place");
      if (std::ranges::any_of(tracks, [&](const AnimationTrack& track) {
            return track.owner == child && transform_track(track); }))
        return failure(child_name + "'s transform is animated; it could not stay in place");
      const auto input = transform_input_world_matrix(*sampled, child);
      if (!parent_inverse || !input) return failure(child_name + " has no invertible placement");
      const auto space = compose(*parent_inverse, *input);
      const auto space_inverse = inverse(space);
      if (!space_inverse) return failure(child_name + " has no invertible placement");
      const auto change = compose(*space_inverse, compose(scale_matrix, space));
      const auto next = decompose(compose(change, local_trs(*child_transform)), child_transform->origin);
      if (!next || next->affine)
        return failure(child_name + " would need shear to stay in place; apply a uniform scale or unparent it");
      auto updated = *child_base;
      updated.affine.reset();
      updated.position = next->position;
      updated.rotation = next->rotation +
          360. * std::round((child_transform->rotation - next->rotation) / 360.);
      updated.scale = next->scale;
      plan.children.emplace_back(child, std::move(updated));
    }
    plans.push_back(std::move(plan));
  }
  if (plans.empty()) return failure("the selected scale is already 100%");

  const bool render = std::ranges::any_of(plans, &Plan::resample);
  EvaluationResult evaluated{};
  const auto restore_preview = [&] {
    if (!render) return;
    editor_.evaluation_.set_quality(EvaluationQuality::preview);
    editor_.evaluate();
  };
  if (render) {
    // Final quality waits for exact media.
    evaluated = editor_.evaluation.evaluate_final_for_export(document.mutation_revision());
    if (!evaluated.scene || evaluated.scene->quality != EvaluationQuality::final) {
      restore_preview();
      return failure("Final evaluation of the current frame failed");
    }
  }

  Document candidate = document;
  for (const auto& plan : plans) {
    const auto& id = plan.id;
    const auto& name = plan.name;
    if (plan.resample) {
      DrawItem item;
      if (const auto captured = capture_own_pixels(*sampled, id, item); !captured.ok) {
        restore_preview();
        return failure(captured.message);
      }
      const auto local = item.local_bounds;
      if (!(local.width > 0 && local.height > 0)) { restore_preview(); return failure(name + " has no area"); }
      // An image keeps its own pixel density, a Paint Layer its layer density.
      const auto* layer_source = candidate.raster.find_paint_layer(id);
      const double density = layer_source ? layer_source->density
          : item.image_pixels ? std::clamp(std::max(item.image_pixels->width / local.width,
                                                    item.image_pixels->height / local.height),
                                           kMinimumPaintDensity, kMaximumPaintDensity)
          : 0.;
      if (!(density > 0)) { restore_preview(); return failure(name + " has no pixels at this frame"); }
      const AffineTransform scale_matrix{plan.scale.x, 0, 0, plan.scale.y, 0, 0};
      const auto bounds = transformed_bounds(local, scale_matrix);
      const auto grid = fit_grid(bounds, {}, density);
      if (!grid || grid->density != density) {
        restore_preview();
        return failure(name + " would be too large at this scale");
      }
      const Rect page{double(grid->x0) / grid->density, double(grid->y0) / grid->density,
                      double(grid->x1 - grid->x0) / grid->density, double(grid->y1 - grid->y0) / grid->density};
      const auto found = std::ranges::find(evaluated.scene->artboards, item.artboard_owner, &EvaluatedArtboard::id);
      if (found == evaluated.scene->artboards.end()) {
        restore_preview();
        return failure("activate " + name + "'s artboard first");
      }
      const auto scene = local_item_scene(*evaluated.scene, *found, std::move(item), page, bounds, scale_matrix);
      PaintLayerIntent layer;
      if (layer_source) {
        layer = *layer_source;
        layer.tiles.clear();
      } else {
        static_cast<VectoObjectIntent&>(layer) = *candidate.raster.find_image(id);
        layer.density = density;
        layer.format = PaintPixelFormat::rgba16f;
      }
      if (const auto rendered = render_tiles(rasterizer, scene, *grid, {}, layer.format, layer.tiles);
          !rendered.ok) {
        restore_preview();
        return failure(rendered.message);
      }
      if (layer.tiles.empty()) { restore_preview(); return failure(name + " has no visible pixels"); }
      const bool replaced = plan.rasterize
          ? candidate.raster.replace_image_with_paint_layer(id, std::move(layer))
          : candidate.raster.replace_paint_layer(id, std::move(layer));
      if (!replaced) {
        restore_preview();
        return failure(name + (plan.rasterize ? " must stay an image for an object that uses it"
                                              : "'s pixels could not be replaced"));
      }
    }
    if (plan.discard_scale_keys)
      std::erase_if(candidate.mutable_animation_tracks(), [&](const AnimationTrack& track) {
        return track.owner == id && scale_track(track);
      });
    if (auto* transform = candidate.mutable_transform(id)) *transform = plan.next;
    for (const auto& [child, transform] : plan.children)
      if (auto* target = candidate.mutable_transform(child)) *target = transform;
  }
  if (!candidate.finite()) { restore_preview(); return failure("the result is not finite"); }
  if (render) editor_.evaluation_.set_quality(EvaluationQuality::preview);
  const auto result = editor_.structural_action("Apply Scale", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
  if (!result.ok) { restore_preview(); return result; }
  editor_.evaluation_.evaluator().prune_to(editor_.session_.document);
  return result;
}
}  // namespace vecto::core
