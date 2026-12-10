#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include "vecto/core/group_intent.hpp"
#include <cmath>
#include <utility>
#include <vector>

namespace vecto::core {
namespace {
// Dimensions measured on `board` read its unit. Include keyed unit modes too; the
// sampled mode may follow this board even when the authored base uses an explicit unit.
std::vector<Uuid> board_unit_dimensions(const Document& document, const Uuid& board) {
  std::vector<Uuid> dimensions;
  for (const auto& group : document.groups()) if (group.dimension) {
    const auto* source_board = document.owning_artboard(group.dimension->start.object);
    if (source_board && source_board->id == board) dimensions.push_back(group.id);
  }
  return dimensions;
}
}  // namespace

void Document::rebase_render_settings(const ArtboardIntent& before, const ArtboardIntent& after) {
  auto* board = mutable_find<ArtboardIntent>(after.id);
  if (!board) return; // The artboard may not exist at this point in main history.
  const auto old = artboard_render_values(*board);
  patch_render_settings(*board, before, after);
  const auto next = artboard_render_values(*board);
  ++output_settings_revision_;
  if (old.width != next.width || old.height != next.height || old.background != next.background ||
      old.transparent_background != next.transparent_background || old.timeline != next.timeline)
    mark_changed({}, true);
  else if (old.settings.unit != next.settings.unit) {
    if (auto dimensions = board_unit_dimensions(*this, after.id); !dimensions.empty())
      mark_changed(std::move(dimensions), false);
  }
}
bool Document::set_overwrite_sequences_without_asking(bool value) noexcept {
  if (overwrite_sequences_without_asking_ == value) return false;
  overwrite_sequences_without_asking_ = value;
  ++output_settings_revision_;
  return true;
}
bool Document::apply_render_settings(const ArtboardIntent& draft) {
  auto* board = mutable_find<ArtboardIntent>(draft.id);
  if (!board || board->locks.contains(LockScope::full_branch) || !valid_render_settings(draft)) return false;
  const auto before = artboard_render_values(*board), after = artboard_render_values(draft);
  if (before == after && board->render_settings == draft.render_settings &&
      board->batch_selected == draft.batch_selected) return false;
  const bool visual = before.width != after.width || before.height != after.height ||
      before.background != after.background || before.transparent_background != after.transparent_background ||
      before.timeline != after.timeline;
  set_artboard_render_values(*board, after);
  board->render_settings = draft.render_settings;
  board->batch_selected = draft.batch_selected;
  for (auto& setting : board->render_settings)
    if (setting.inactive) setting.inactive->output_preset = canonical_output_preset(setting.inactive->output_preset);
  ++output_settings_revision_;
  if (before.width != after.width || before.height != after.height) arrange_artboards();
  if (visual) {
    mark_changed({}, true);
  } else if (before.settings.unit != after.settings.unit) {
    if (auto dimensions = board_unit_dimensions(*this, draft.id); !dimensions.empty())
      mark_changed(std::move(dimensions), false);
  }
  return true;
}
bool Document::apply_artboard_settings(const ArtboardIntent& draft, ResizeAnchor anchor,
                                       bool resize_artwork) {
  auto* board = mutable_find<ArtboardIntent>(draft.id);
  if (!board || !valid_artboard_settings(draft.settings, draft.width, draft.height) ||
      board->locks.contains(LockScope::full_branch) || anchor>ResizeAnchor::bottom_right) return false;
  const bool resized = board->width != draft.width || board->height != draft.height;
  const bool background = board->background != draft.background ||
      board->transparent_background != draft.transparent_background;
  if (!resized && !background && board->settings == draft.settings) return false;
  std::vector<std::array<double,6>> scaled;
  if (resized && resize_artwork) {
    for (const auto& child : board->children)
      if (!mutable_transform(child) || effective_lock(child, LockScope::transform)) return false;
    const AffineTransform scale{draft.width / board->width, 0, 0, draft.height / board->height, 0, 0};
    for (const auto& child : board->children) {
      auto& transform = *mutable_transform(child);
      auto matrix = scale;
      if (transform.animation_space) {
        const auto& p = *transform.animation_space;
        matrix = compose(matrix, {p[0], p[1], p[2], p[3], p[4], p[5]});
      }
      const std::array<double,6> values{matrix.a,matrix.b,matrix.c,matrix.d,matrix.tx,matrix.ty};
      for(const auto value:values) if(!std::isfinite(value)) return false;
      scaled.push_back(values);
    }
  }
  const auto previous_settings=board->settings;
  board->settings = draft.settings;
  if (resized && !resize_artboard(draft.id,draft.width,draft.height,anchor)) {
    board->settings=previous_settings; return false;
  }
  // Existing input-space compensation preserves base geometry and tracks.
  for(std::size_t i=0;i<scaled.size();++i) mutable_transform(board->children[i])->animation_space=scaled[i];
  board->background = draft.background;
  board->transparent_background = draft.transparent_background;
  ++output_settings_revision_;
  if (background && !resized) mark_changed({}, true);
  if (!background && !resized && previous_settings.unit != board->settings.unit) {
    if (auto dimensions = board_unit_dimensions(*this, draft.id); !dimensions.empty())
      mark_changed(std::move(dimensions), false);
  }
  return true;
}
std::uint64_t Document::output_settings_revision() const noexcept { return output_settings_revision_; }
bool Document::set_output_preset(const Uuid& id, RasterExportPreset preset) noexcept {
  preset = canonical_output_preset(preset);
  if (!valid_output_preset(preset)) return false;
  auto* board = mutable_find<ArtboardIntent>(id);
  if (!board || board->output_preset == preset) return false;
  board->output_preset = preset;
  ++output_settings_revision_;
  // This setting cannot affect the live scene. Preserve evaluation revision,
  // last-change IDs and validation state, including any pending artwork edit.
  return true;
}
} // namespace vecto::core
