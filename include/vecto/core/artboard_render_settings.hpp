#pragma once
#include "vecto/core/match_const.hpp"
#include <concepts>
#include "vecto/core/document_intents.hpp"
#include <algorithm>

namespace vecto::core {
[[nodiscard]] inline ArtboardRenderValues artboard_render_values(const ArtboardIntent& board) {
  return {board.width, board.height, board.background, board.transparent_background,
          board.timeline, board.output_preset, board.settings};
}
inline void set_artboard_render_values(ArtboardIntent& board, const ArtboardRenderValues& v) {
  board.width = v.width; board.height = v.height; board.background = v.background;
  board.transparent_background = v.transparent_background; board.timeline = v.timeline;
  board.output_preset = canonical_output_preset(v.output_preset); board.settings = v.settings;
}
// Replay only render intent touched by an edit; artwork and unrelated page edits
// belong to the main window's history, even when both windows edit this artboard.
inline void patch_render_settings(ArtboardIntent& target, const ArtboardIntent& before,
                                  const ArtboardIntent& after) {
  const auto patch = [](auto& value, const auto& from, const auto& to) { if (from != to) value = to; };
  patch(target.width, before.width, after.width); patch(target.height, before.height, after.height);
  patch(target.background, before.background, after.background);
  patch(target.transparent_background, before.transparent_background, after.transparent_background);
  patch(target.timeline, before.timeline, after.timeline);
  patch(target.output_preset, before.output_preset, after.output_preset);
  // Page settings members are patched one by one: the main window can change Units
  // while Render Settings changes PPI (CORE-069). The delivery profile and the ICC
  // destination exclude each other, so they move together.
  patch(target.settings.unit, before.settings.unit, after.settings.unit);
  patch(target.settings.resolution_ppi, before.settings.resolution_ppi, after.settings.resolution_ppi);
  patch(target.settings.bleed, before.settings.bleed, after.settings.bleed);
  patch(target.settings.margins, before.settings.margins, after.settings.margins);
  if (before.settings.output_profile != after.settings.output_profile ||
      before.settings.output_icc != after.settings.output_icc) {
    target.settings.output_profile = after.settings.output_profile;
    target.settings.output_icc = after.settings.output_icc;
  }
  patch(target.render_settings, before.render_settings, after.render_settings);
  patch(target.batch_selected, before.batch_selected, after.batch_selected);
}
template <class Board> requires std::same_as<std::remove_const_t<Board>, ArtboardIntent>
[[nodiscard]] match_const_t<Board, RenderSetting>* find_render_setting(Board& board, const Uuid& id) {
  const auto it = std::ranges::find(board.render_settings, id, &RenderSetting::id);
  return it == board.render_settings.end() ? nullptr : &*it;
}
template <class Board> requires std::same_as<std::remove_const_t<Board>, ArtboardIntent>
[[nodiscard]] match_const_t<Board, RenderSetting>* active_render_setting(Board& board) {
  const auto it = std::ranges::find_if(board.render_settings, [](const auto& s) { return !s.inactive; });
  return it == board.render_settings.end() ? nullptr : &*it;
}
[[nodiscard]] inline ArtboardRenderValues render_setting_values(const ArtboardIntent& board,
                                                               const RenderSetting& setting) {
  return setting.inactive ? *setting.inactive : artboard_render_values(board);
}
// Operate on a draft. Document/Editor own validation, invalidation and history.
[[nodiscard]] inline bool activate_render_setting(ArtboardIntent& board, const Uuid& id) {
  auto* next = find_render_setting(board, id);
  auto* previous = active_render_setting(board);
  if (!next || !previous) return false;
  if (next == previous) return true;
  const auto values = *next->inactive;
  previous->inactive = artboard_render_values(board);
  set_artboard_render_values(board, values);
  next->inactive.reset();
  return true;
}
[[nodiscard]] inline bool valid_render_settings(const ArtboardIntent& board) noexcept {
  if (board.render_settings.empty() || board.render_settings.size() > 64 ||
      !valid_render_values(artboard_render_values(board))) return false;
  std::size_t active{};
  for (std::size_t i = 0; i < board.render_settings.size(); ++i) {
    const auto& s = board.render_settings[i];
    if (!is_uuid_v7(s.id.text()) || s.name.empty() || s.name.size() > 128 ||
        !valid_render_request(s.request) || (s.inactive && !valid_render_values(*s.inactive))) return false;
    if (!s.inactive) ++active;
    for (std::size_t j = 0; j < i; ++j) if (board.render_settings[j].id == s.id) return false;
  }
  return active == 1;
}
} // namespace vecto::core
