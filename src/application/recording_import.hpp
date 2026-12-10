#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/image_intent.hpp"
#include <algorithm>

namespace vecto::core {
// Wrap at the resolved insertion point; ordinary creation handles hierarchy modes.
inline Uuid import_recording_artwork(Document& document, const Uuid& video_id) {
  const auto* video = document.raster.find_image(video_id);
  if (!video || !video->video || video->video->take_id.empty()) return video_id;
  const auto board = document.owning_artboard(video_id)->id;
  const auto parent = video->parent;
  const auto* siblings = parent ? document.children_of(*parent) : &document.find_artboard(board)->children;
  const auto index = std::size_t(std::ranges::find(*siblings, video_id)-siblings->begin());
  const bool baked = video->video->cursor_baked;
  const auto recording = document.create_group({board, parent, index}, video->transform, "Recording");
  if (recording.text().empty() || !document.hierarchy.move_hierarchy({video_id}, {board, recording, 0})) return {};
  auto placed = *document.raster.find_image(video_id); placed.name = "Video";
  if (!document.raster.replace_image(video_id, placed)) return {};
  for (const auto kind : {RecordingOverlayKind::cursor, RecordingOverlayKind::clicks}) {
    const bool cursor = kind == RecordingOverlayKind::cursor;
    const auto id = document.create_group({board, recording, cursor ? 1u : 2u}, {}, cursor ? "Cursor" : "Clicks");
    if (id.text().empty()) return {};
    auto group = *document.find_group(id); group.recording = RecordingOverlayIntent{video_id, kind};
    if (cursor && baked) group.visibility = Visibility::off;
    if (!document.replace_group(id, group)) return {};
    if (cursor) {
      PathContourIntent contour; contour.id = make_uuid_v7(); contour.closed = true;
      for (const auto p : {Point{0,0}, Point{0,24}, Point{6,18}, Point{11,29}, Point{15,27}, Point{10,16}, Point{20,16}}) {
        contour.anchors.push_back({make_uuid_v7(), p}); contour.segments.push_back(make_uuid_v7());
      }
      const auto path = document.create_path({board, id, 0}, {}, {contour});
      if (path.text().empty()) return {};
      auto stroke = document.appearance.appearance_of(path)->base_entries.front();
      stroke.color = {0,0,0,255}; stroke.stroke_width = 1.;
      stroke.stroke_cap = StrokeCap::butt; stroke.stroke_join = StrokeJoin::miter;
      if (!document.appearance.apply_appearance_entry(path, stroke)) return {};
      const AppearanceTarget appearance{AppearanceOwnerKind::base, path};
      const auto fill = document.appearance.add_appearance_entry(appearance, AppearanceEntryKind::fill, 0);
      AppearanceProperties white; white.color = Color{255,255,255,255};
      if (fill.text().empty() || !document.appearance.set_appearance_properties({{appearance, fill}}, white) ||
          !document.rename_node(path, "Cursor Artwork")) return {};
    } else {
      const auto shape = document.create_primitive(PrimitiveKind::circle, {board, id, 0});
      if (shape.text().empty()) return {};
      auto circle = *document.find_primitive(shape); circle.radius = 18; circle.name = "Click Artwork";
      if (!document.replace_primitive(shape, circle)) return {};
    }
  }
  return recording;
}
} // namespace vecto::core
