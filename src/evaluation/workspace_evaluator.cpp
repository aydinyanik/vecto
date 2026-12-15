#include "vecto/core/evaluator.hpp"
#include "video_denoise_pending.hpp"
#include "vecto/core/artboard_dependencies.hpp"
#include "layer_3d_evaluation.hpp"
#include <algorithm>
#include <cmath>
#include <iterator>

namespace vecto::core {
namespace {
bool pending_media(const EvaluatedScene& scene) {
  if (pending_temporal_sources(scene)) return true;
  return std::ranges::any_of(scene.items, [](const auto& item) {
    return item.image_pending || (item.filter_input && pending_media(*item.filter_input));
  });
}
void add_damage(std::optional<Rect>& damage, Rect value) {
  if (!damage) { damage = value; return; }
  const double x = std::min(damage->x, value.x), y = std::min(damage->y, value.y);
  *damage = {x, y, std::max(damage->x + damage->width, value.x + value.width) - x,
      std::max(damage->y + damage->height, value.y + value.height) - y};
}
// Cached playback can contain the entire workspace. Extract the active board's
// complete display list before replacing its still; ranges remain board-local.
std::shared_ptr<EvaluatedScene> board_scene(const EvaluatedScene& source,
    const Document& document, const Uuid& board) {
  auto result = std::make_shared<EvaluatedScene>(source);
  retain_layer_3d_artboard(*result, document, board);
  result->dirty_item_indices.clear();
  const auto owns = [&](const Uuid& id) { const auto* owner = document.owning_artboard(id); return owner && owner->id == board; };
  std::erase_if(result->manipulation_proxies, [&](const auto& proxy) { return !owns(proxy.owner); });
  std::erase_if(result->point_sources, [&](const auto& entry) { return !owns(Uuid{entry.first}); });
  std::erase_if(result->slice_cutter_paths, [&](const auto& entry) { return !owns(Uuid{entry.first}); });
  std::erase_if(result->rig_mesh_plans, [&](const auto& entry) { return !owns(Uuid{entry.first}); });
  std::erase_if(result->perspective_planes, [&](const auto& plane) { return !owns(plane.grid); });
  std::erase_if(result->stale_perspective_grids, [&](const auto& grid) { return !owns(grid); });
  result->playback = {}; result->playback_image.reset(); result->playback_view.clear();
  result->full_redraw = true; result->dirty_region.reset();
  return result;
}
}

void RectangleEvaluator::prepare_frame_scope(const Document& document) {
  const auto root = composition_root_ ? composition_root_ : output_artboard_ ? output_artboard_ :
      (canvas_isolation_.active() || !fx_stage_preview_.empty()) ? std::nullopt : workspace_artboard_;
  if (root == frame_scope_root_ && frame_scope_document_ == document.id().text() &&
      frame_scope_revision_ == document.mutation_revision()) return;
  const bool switched = root != frame_scope_root_ || frame_scope_document_ != document.id().text();
  frame_scope_root_ = root; frame_scope_document_ = document.id().text();
  frame_scope_revision_ = document.mutation_revision(); frame_scope_owners_.clear();
  frame_scope_boards_ = root ? artboard_dependencies(document, *root, false) : std::unordered_set<Uuid>{};
  // A Material the 3D Preview panel shows is evaluated with its artboard, as for a mesh using it.
  if (root)
    for (const auto& request : material_channel_preview_)
      if (const auto* board = document.owning_artboard(request.material))
        frame_scope_boards_.merge(artboard_dependencies(document, board->id, false));
  if (!switched) return;
  animation_document_.reset(); animation_samples_.clear(); subtree_cache_.clear(); clone_member_cache_.clear(); instance_overlays_.clear();
  structural_revision_ = 0;
  graph_cache_ = {}; graph_evaluation_ = {}; physics_definitions_.reset(); physics_simulation_.reset();
}
bool RectangleEvaluator::frame_owner_in_scope(const Document& document, const Uuid& owner) const {
  if (!frame_scope_root_) return true;
  if (const auto found = frame_scope_owners_.find(owner); found != frame_scope_owners_.end()) return found->second;
  const bool included = artboard_scope_includes(document, frame_scope_boards_, owner);
  // Keyed by the id itself: going through its text would intern that text again on every miss,
  // and every edit empties this cache.
  frame_scope_owners_.emplace(owner, included);
  return included;
}

EvaluationResult RectangleEvaluator::evaluate_workspace_frame(const Document& document, double frame,
    std::optional<Uuid> requested) {
  const auto* active = requested ? document.find_artboard(*requested) : nullptr;
  if (!active && !document.artboards().empty()) active = &document.artboards().front();
  struct Guard { bool& value; explicit Guard(bool& v) : value(v) { value = true; } ~Guard() { value = false; } };
  EvaluationResult result;
  {
    Guard guard(workspace_evaluating_);
    if (!active || !std::isfinite(frame)) return evaluate_frame(document, frame, requested);
    const bool new_document = workspace_document_ != document.id().text();
    const bool switched = workspace_artboard_ != active->id;
    const bool structure = new_document || workspace_structure_ != document.structural_revision();
    const bool environment = workspace_fonts_ != font_environment_generation_ || workspace_quality_ != quality_;
    const bool authored = new_document || workspace_revision_ != document.mutation_revision();
    const bool revision_gap = authored && document.mutation_revision() != workspace_revision_ + 1;
    // Skipped revisions refresh every board only when the change log no longer covers them.
    const auto gap_changes = revision_gap && !new_document ? document.changes_since(workspace_revision_) : std::nullopt;
    const bool skipped = revision_gap && !gap_changes;
    const auto& changed_nodes = gap_changes ? gap_changes->nodes : document.last_changed_nodes();
    if (new_document) { workspace_previews_.clear(); workspace_scene_.reset(); }
    std::erase_if(workspace_previews_, [&](const auto& entry) { return !document.find_artboard(Uuid{entry.first}); });
    std::unordered_set<Uuid> changed_boards;
    if (authored) for (const auto& id : changed_nodes) {
      if (document.find_artboard(id)) changed_boards.insert(id);
      for (const auto& owner : animation_affected_owners(document, id))
        if (const auto* board = document.owning_artboard(owner)) changed_boards.insert(board->id);
    }
    std::vector<Uuid> refresh;
    for (const auto& board : document.artboards()) {
      auto& preview = workspace_previews_[board.id];
      if (structure || authored || preview.dependencies.empty()) preview.dependencies = artboard_dependencies(document, board.id);
      if (board.id == active->id) continue;
      const bool dependent_edit = authored && (changed_boards.empty() || std::ranges::any_of(changed_boards,
          [&](const auto& changed) { return preview.dependencies.contains(changed); }));
      if (!preview.scene || preview.pending || structure || environment || skipped || dependent_edit) refresh.push_back(board.id);
    }
    // Background stills are part of a cached frame's identity. Changing which
    // board advances must never replay pixels containing an older workspace.
    // A single board has no background stills; its quality is already in the frame key.
    const bool background_quality = document.artboards().size() > 1 && workspace_quality_ != quality_;
    // Authored content and fonts already participate in the playback source
    // identity. Refreshing stills for a preview or transport-only edit must not
    // manufacture a second, irreversible invalidation of that identity.
    const bool completed_still = std::ranges::any_of(refresh, [&](const Uuid& id) {
      return workspace_previews_.at(id).pending;
    });
    if (!uncached_preview_ && (switched || background_quality || completed_still))
      ++workspace_generation_;
    workspace_artboard_ = active->id;
    begin_composition_frame(document);
    for (const auto& id : refresh) {
      auto& preview = workspace_previews_.at(id);
      if (!preview.scene) preview.frame = document.timeline(id).playback_start;
      auto lane = composition_evaluation_lane("workspace/" + id.text(), view_scale_);
      lane->workspace_borrowed_ = true; lane->output_artboard_ = id;
      if (preview.pending) { lane->subtree_cache_.clear(); lane->clone_member_cache_.clear(); lane->instance_overlays_.clear(); lane->structural_revision_ = 0; }
      auto evaluated = lane->evaluate_frame(document, preview.frame, id);
      preview.pending = lane->physics_pending_ || lane->optical_flow_pending_.value || pending_media(*evaluated.scene) || (evaluated.warning && evaluated.warning->stale_cache);
      if (evaluated.scene->artboards.empty() && lane->frame_document()) evaluated = lane->evaluate(*lane->frame_document(), id);
      preview.scene = board_scene(*evaluated.scene, document, id);
    }
    // Pure activation publishes the target's current still as the live board with
    // no document traversal; the scoped lane rebuilds on the next edit or frame.
    std::shared_ptr<const EvaluatedScene> activated;
    if (const auto& still = workspace_previews_.at(active->id);
        switched && workspace_scene_ && !authored && !structure && !environment && refresh.empty() &&
        still.scene && !still.pending && still.frame == frame) {
      activated = still.scene;
      playback_skip_retention_ = true;
    }
    result = activated ? EvaluationResult{&*activated, std::nullopt, std::nullopt, {}}
                       : evaluate_frame(document, frame, active->id);
    if (std::ranges::none_of(result.scene->artboards, [&](const auto& board) { return board.id == active->id; }) && frame_document()) {
      auto fallback = evaluate(*frame_document(), active->id);
      fallback.warning = result.warning; result = std::move(fallback);
    }
    auto& active_preview = workspace_previews_.at(active->id);
    auto active_scene = board_scene(*result.scene, document, active->id);
    active_preview.scene = active_scene; active_preview.frame = frame;
    active_preview.pending = physics_pending_ || optical_flow_pending_.value || pending_media(*result.scene) || (result.warning && result.warning->stale_cache);
    // One board has the same immutable display list in its still and workspace.
    const bool single_board = document.artboards().size() == 1;
    auto publication = single_board ? active_scene : std::make_shared<EvaluatedScene>(*result.scene);
    auto& next = *publication;
    const bool exact_damage = single_board && next.items.size() == result.scene->items.size();
    if (single_board) {
      next.playback = result.scene->playback; next.playback_image = result.scene->playback_image;
      next.playback_view = result.scene->playback_view;
      for (auto& board : next.artboards) board.active = true;
      // The single board owns every item, so the lane's incremental damage and
      // item indices remain exact; do not widen an edit to a whole-board repaint.
      if (exact_damage) {
        next.dirty_region = result.scene->dirty_region;
        next.dirty_item_indices = result.scene->dirty_item_indices;
      } else for (const auto& board : next.artboards) add_damage(next.dirty_region, board.world_bounds);
    } else {
      auto active_items = std::move(next.items);
      std::erase_if(active_items.edit(), [&](const auto& item) { return item.artboard_owner != active->id; });
      next.artboards.clear(); next.paint_scopes.clear(); next.manipulation_proxies.clear();
      // Boards without 3D layers publish no program; an empty workspace program
      // would replace their whole display list with nothing.
      std::shared_ptr<Layer3DScene> layers;
      next.point_sources.clear(); next.slice_cutter_paths.clear(); next.rig_mesh_plans.clear(); next.perspective_planes.clear(); next.stale_perspective_grids.clear();
      // The live lane found the picture of its previous evaluation (empty damage), and that
      // evaluation is the one the workspace shows: the active board needs no repaint either.
      const bool active_unchanged = !activated && !playback_hit_ && workspace_scene_ && refresh.empty() &&
          !result.scene->full_redraw && result.scene->dirty_region && result.scene->dirty_region->empty() &&
          workspace_published_source_.first + 1 == result.scene->generation;
      next.dirty_item_indices.clear(); next.dirty_region.reset();
      if (active_unchanged) next.dirty_region = Rect{};
      for (const auto& board : document.artboards()) {
        const auto& preview = workspace_previews_.at(board.id);
        if (!preview.scene) continue;
        const auto& part = *preview.scene;
        const auto offset = next.items.size(), order = next.paint_scopes.size();
        for (auto value : part.artboards) { value.active = value.id == active->id; next.artboards.push_back(std::move(value)); }
        if (board.id == active->id) {
          if (next.items.empty()) next.items = std::move(active_items);
          else next.items.insert(next.items.end(), std::make_move_iterator(active_items.begin()),
                                 std::make_move_iterator(active_items.end()));
        } else next.items.insert(next.items.end(), part.items.begin(), part.items.end());
        for (auto scope : part.paint_scopes) { scope.begin += offset; scope.end += offset; scope.order += order; next.paint_scopes.push_back(std::move(scope)); }
        if (part.layers_3d) {
          if (!layers) {
            layers = std::make_shared<Layer3DScene>();
            layers->support = inspect_layer_3d_support(document);
          }
          auto part_publication = *part.layers_3d;
          part_publication.support = layers->support;
          append_layer_3d_scene(*layers, part_publication, offset, order);
        }
        next.manipulation_proxies.insert(next.manipulation_proxies.end(), part.manipulation_proxies.begin(), part.manipulation_proxies.end());
        next.point_sources.insert(part.point_sources.begin(), part.point_sources.end());
        next.slice_cutter_paths.insert(part.slice_cutter_paths.begin(), part.slice_cutter_paths.end());
        next.rig_mesh_plans.insert(part.rig_mesh_plans.begin(), part.rig_mesh_plans.end());
        next.perspective_planes.insert(next.perspective_planes.end(), part.perspective_planes.begin(), part.perspective_planes.end());
        next.stale_perspective_grids.insert(next.stale_perspective_grids.end(), part.stale_perspective_grids.begin(), part.stale_perspective_grids.end());
        if ((board.id == active->id && !active_unchanged) || std::ranges::find(refresh, board.id) != refresh.end()) {
          for (const auto& value : part.artboards) add_damage(next.dirty_region, value.world_bounds);
        }
      }
      next.layers_3d = std::move(layers);
    }
    // The published workspace spans every composed board, not only the live one.
    next.artboard_bounds = {};
    for (const auto& board : next.artboards) next.artboard_bounds = united(next.artboard_bounds, board.world_bounds);
    next.full_redraw = !workspace_scene_ || structure || switched || environment ||
        (single_board && result.scene->full_redraw);
    if (!refresh.empty()) {
      next.paint_identity = std::make_shared<const std::uint8_t>(0);
      if (workspace_scene_) next.generation = std::max(next.generation, workspace_scene_->generation + 1);
    }
    if (next.full_redraw) next.dirty_region.reset();
    else if (next.dirty_region && !next.dirty_region->empty() && !exact_damage) {
      // A rectangular damage union can cross an unchanged artboard. Its cached
      // artwork must also repaint where the destination pixels were cleared.
      const auto& damage = *next.dirty_region;
      std::unordered_set<Uuid> damaged;
      for (const auto& board : next.artboards) {
        const auto& bounds = board.world_bounds;
        if (bounds.x <= damage.x + damage.width && damage.x <= bounds.x + bounds.width &&
            bounds.y <= damage.y + damage.height && damage.y <= bounds.y + bounds.height) damaged.insert(board.id);
      }
      for (std::size_t i = 0; i < next.items.size(); ++i)
        if (damaged.contains(next.items.view()[i].artboard_owner)) next.dirty_item_indices.push_back(i);
    }
    // A live lane's damage is relative to its own previous evaluation. When the last
    // publication came from elsewhere (a frame restored from the playback cache, an
    // activated still), the displayed pixels are not that baseline: repaint whole.
    if (exact_damage && !playback_hit_ && workspace_scene_ && !next.full_redraw &&
        workspace_published_source_.first + 1 != next.generation) {
      next.full_redraw = true;
      next.dirty_region.reset();
      next.dirty_item_indices.clear();
    }
    const std::pair<std::uint64_t, const void*> source{next.generation, next.paint_identity.get()};
    // A held frame restores the retained copy of the current publication, which carries the
    // published generation rather than its source: it is that publication, not new content.
    const bool restored_publication = playback_hit_ && workspace_scene_ && next.paint_identity &&
        next.paint_identity == workspace_scene_->paint_identity && next.generation == workspace_scene_->generation;
    if (!restored_publication) {
      if (!workspace_scene_ || source != workspace_published_source_) ++workspace_published_generation_;
      workspace_published_source_ = source;
    }
    next.generation = workspace_published_generation_;
    playback_skip_retention_ |= pending_media(next);
    // A restored frame keeps its key even when retention is deferred: its
    // interaction display list is drawable only through its cached image.
    next.playback = playback_skip_retention_ && !playback_hit_ ? PlaybackFrameKey{} : playback_frame_;
    workspace_scene_ = std::move(publication); workspace_document_ = document.id().text();
    workspace_revision_ = document.mutation_revision(); workspace_structure_ = document.structural_revision();
    workspace_fonts_ = font_environment_generation_; workspace_quality_ = quality_;
  }
  result.scene = &*workspace_scene_; result.dirty_region = workspace_scene_->dirty_region;
  retain_playback(result);
  return result;
}
void RectangleEvaluator::copy_workspace_stills_to(RectangleEvaluator& other) const {
  other.workspace_playback_ = workspace_playback_; other.workspace_artboard_ = workspace_artboard_;
  other.workspace_previews_ = workspace_previews_; other.workspace_document_ = workspace_document_;
  other.workspace_revision_ = workspace_revision_; other.workspace_structure_ = workspace_structure_;
  other.workspace_fonts_ = workspace_fonts_; other.workspace_quality_ = other.quality_;
  other.workspace_generation_ = workspace_generation_;
}
}
