#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/alignment_commands.hpp"
#include "vecto/core/transform_prefix.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::core {
namespace {
constexpr std::array<std::string_view, 4> pivot_channels{
    kTransformOriginX, kTransformOriginY, kTransformPositionX, kTransformPositionY};

std::optional<Point> pivot_target(const Document& source, const Document& displayed,
    const EvaluatedScene& scene, const Uuid& id, GeneratedMemberAnchor location) {
  const auto* transform = displayed.transform_of(id);
  if (!transform || source.effective_lock(id, LockScope::transform) ||
      source.effective_lock(id, LockScope::full_branch)) return std::nullopt;
  for (const auto channel : pivot_channels)
    if (!animation_component_editable(source, {id, std::string(channel)}))
      return std::nullopt;
  if (transform->affine) {
    if (transform->prefixes.size() >= kMaximumTransformPrefixes) return std::nullopt;
    auto local = *transform;
    local.affine.reset(); local.animation_space.reset(); local.prefixes.clear();
    if (!inverse(affine_from(local))) return std::nullopt;
  }
  std::optional<Rect> bounds;
  for (const auto& proxy : scene.manipulation_proxies)
    if (proxy.owner == id && !proxy.empty_parent) {
      bounds = proxy.local_bounds;
      break;
    }
  // Degenerate transforms may have a drawable but no invertible proxy frame.
  if (!bounds) for (const auto& item : scene.items)
    if (item.owner == id) { bounds = item.local_bounds; break; }
  if (!bounds) return std::nullopt;
  double x = 0.5, y = 0.5;
  switch (location) {
    case GeneratedMemberAnchor::top_left: x = 0; y = 0; break;
    case GeneratedMemberAnchor::top_center: y = 0; break;
    case GeneratedMemberAnchor::top_right: x = 1; y = 0; break;
    case GeneratedMemberAnchor::left: x = 0; break;
    case GeneratedMemberAnchor::center: break;
    case GeneratedMemberAnchor::right: x = 1; break;
    case GeneratedMemberAnchor::bottom_left: x = 0; y = 1; break;
    case GeneratedMemberAnchor::bottom_center: y = 1; break;
    case GeneratedMemberAnchor::bottom_right: x = 1; y = 1; break;
    case GeneratedMemberAnchor::baseline:
      if (!displayed.find_text(id)) return std::nullopt;
      for (const auto& item : scene.items)
        if ((item.owner == id || item.source == id) && item.text_layout &&
            !item.text_layout->lines.empty())
          return Point{bounds->x + bounds->width * 0.5,
                       item.text_layout->lines.front().baseline};
      return std::nullopt;
    default: return std::nullopt;
  }
  const Point result{bounds->x + bounds->width * x, bounds->y + bounds->height * y};
  return is_finite(result.x) && is_finite(result.y) ? std::optional{result} : std::nullopt;
}

// A channel edit clears the exact affine override. Preserve its residual shear
// in the existing input-prefix representation before editing the local TRS.
bool retain_pivot_affine(TransformIntent& target, const TransformIntent& shown) {
  if (shown.affine) {
    TransformPrefix local{make_uuid_v7(), shown.position, shown.rotation,
                          shown.scale, shown.origin, shown.affine};
    if (target.prefixes.size() >= kMaximumTransformPrefixes ||
        !retain_transform_prefix_affine(local)) return false;
    TransformPrefix residual;
    residual.id = local.id;
    residual.animation_space = local.animation_space;
    target.prefixes.push_back(std::move(residual));
    target.affine.reset();
  }
  return true;
}
} // namespace

bool AlignmentCommands::can_set_selection_pivot(GeneratedMemberAnchor location) const {
  if (!editor_.session_.document_open) return false;
  return std::ranges::any_of(editor_.session_.selection.ordered, [&](const auto& id) {
    return pivot_target(editor_.session_.document, editor_.session.evaluated_document(), editor_.evaluation_.evaluator().scene(), id, location).has_value();
  });
}

ActionResult AlignmentCommands::set_selection_pivot(GeneratedMemberAnchor location) {
  if (!editor_.session_.document_open || editor_.session_.transaction)
    return {false, "Finish the active edit before changing the pivot"};
  const auto started = editor_.session.begin_transaction("Set Pivot");
  if (!started.ok) return started;
  const auto result = stream_selection_pivot(location);
  if (!result.ok) {
    (void)editor_.session.cancel_transaction();
    return result;
  }
  return editor_.session.commit_transaction();
}

ActionResult AlignmentCommands::stream_selection_pivot(GeneratedMemberAnchor location) {
  if (!editor_.session_.document_open || !editor_.session_.transaction)
    return {false, "Pivot previews require an active edit transaction"};
  const auto before = editor_.session_.transaction->before;
  const auto targets = editor_.session_.transaction->captured_targets;
  editor_.restore(before);
  Document candidate = editor_.session_.document;
  std::vector<Uuid> owners;
  for (const auto& id : targets) {
    const auto pivot = pivot_target(editor_.session_.document, editor_.session.evaluated_document(), editor_.evaluation_.evaluator().scene(), id, location);
    if (!pivot) continue;
    const auto& shown = *editor_.session.evaluated_document().transform_of(id);
    if (shown.origin == *pivot) continue;
    auto local = shown;
    local.affine.reset(); local.animation_space.reset(); local.prefixes.clear();
    // Position is the pivot in TRS input space. P' = P + RS (O' - O)
    // leaves the complete local/world mapping unchanged, including descendants.
    const auto position = transform_point(affine_from(local), *pivot);
    const std::array<double, 4> values{pivot->x, pivot->y, position.x, position.y};
    const std::array<double, 4> previous{
        shown.origin.x, shown.origin.y, shown.position.x, shown.position.y};
    auto* target = candidate.mutable_transform(id);
    if (!retain_pivot_affine(*target, shown))
      return {false, "The object's exact transform cannot retain this pivot"};
    const std::array<double*, 4> base{
        &target->origin.x, &target->origin.y, &target->position.x, &target->position.y};
    std::vector<AnimationSample> keys;
    for (std::size_t index = 0; index < values.size(); ++index) {
      if (!is_finite(values[index])) return {false, "Pivot coordinates must be finite"};
      if (values[index] == previous[index]) continue;
      const auto* track = editor_.session_.document.find_container_animation_track(id, pivot_channels[index]);
      if (track ? track->enabled : editor_.timeline_.auto_key) {
        keys.push_back({{}, id, std::string(pivot_channels[index]), values[index]});
      } else {
        *base[index] = values[index];
        target->affine.reset();
      }
    }
    // Key insertion replaces candidate storage, so finish base writes first.
    for (const auto& key : keys)
      if (!candidate.upsert_animation_key(id, key.property, editor_.timeline_.current_frame,
              key.value, editor_.timeline_.default_interpolation))
        return {false, "Pivot animation edit was rejected"};
    owners.push_back(id);
  }
  if (owners.empty()) return {true, {}};
  publish_component_edit(editor_.session_.document, std::move(candidate), owners);
  editor_.session_.transaction->position_feedback_excluded = true;
  editor_.evaluation_.set_quality(EvaluationQuality::interactive);
  editor_.evaluate();
  return {true, {}};
}
} // namespace vecto::core
