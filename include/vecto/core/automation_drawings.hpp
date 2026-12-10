#pragma once
// API-022 Drawing Layers over explicit IDs and frames (docs/slices/API-022-drawings.md): cel and exposure commands at
// an explicit frame (the playhead for the command only), exposure timing, raster/Pencil strokes into the cel exposed
// at a frame (API-021/API-012 strokes), and a side-effect free describe of drawings and exposures. API-038 adds Shape
// Tween spans (docs/slices/API-038-shape-tweens.md): create, remove and multi-edit settings, and their describe.
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/automation_paint.hpp"
#include "vecto/core/automation_strokes.hpp"
#include "vecto/core/drawing_sheet.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kDrawingTargets = 16, kDrawingDescribedDrawings = 256, kDrawingDescribedExposures = 1024;
inline constexpr std::int32_t kDrawingHoldFrames = 10000;
inline constexpr std::size_t kDrawingTweenSpans = 64;

enum class DrawingEditKind {
  new_cel, duplicate, clear, blank, remove, make_unique, expose, hold,  // at `frame`
  length, move, merge, expose_on, insert_time, delete_time,             // timing
  draw,                                                                 // a stroke into the cel at `frame`
  tween_create, tween_remove, tween_settings, tween_copy, tween_paste, tween_link, tween_unlink  // the tween of the exposure starting at `frame` (settings: `starts`)
};
struct DrawingEditRequest final {
  DrawingEditKind kind{DrawingEditKind::new_cel};
  std::string layer;
  std::int32_t frame{};    // the playhead for frame-context kinds; `start` for length/move; the seam for merge
  std::int32_t frames{1};  // hold, length, expose_on, insert_time, delete_time
  std::int32_t delta{};    // move
  bool copy{};             // move
  std::string drawing;     // expose
  std::optional<PaintEditRequest> raster;   // draw: API-021's stroke (its `layer` is replaced by this layer)
  std::optional<StrokeEditRequest> vector;  // draw: API-012's Pencil stroke
  std::vector<std::int32_t> starts;         // tween_settings: key cel A starts of the edited spans (1-64)
  std::optional<double> ease_out, ease_in;  // tween_settings: 0-1; absent keeps each span's own
  std::string source_layer;
  std::int32_t source_start{};
  std::optional<std::int32_t> step;         // tween_settings: 1-3
};
struct DrawingEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<Uuid> created, selection;
  bool committed{}, history_recorded{};
  std::string label, message;
  AutomationState state;
};

enum class DrawingCelKind { paint_layer, group, other };
struct DrawingCelDescription final {
  Uuid id;
  std::string name;
  DrawingCelKind kind{DrawingCelKind::other};
  DrawingRole role{DrawingRole::none};
  std::size_t exposures{};
};
// A tween span: key cel A's exposure from `start`, morphing into the next exposure's drawing (`drawing_b`, empty when
// blank or absent) until `end` (key cel B's start while live, else A's own end: a broken tween holds).
struct DrawingTweenSpanDescription final {
  std::int32_t start{}, end{};
  Uuid drawing_a, drawing_b;
  DrawingTween tween;
  bool live{};
};
// The live in-between shown at the described frame: its span's start and eased progress.
struct DrawingInbetweenDescription final {
  std::int32_t start{};
  double progress{};
};
struct DrawingLayerDescription final {
  Uuid id;
  std::string name;
  std::int32_t frame{};
  std::optional<Uuid> exposed;
  std::vector<DrawingCelDescription> drawings;
  std::size_t drawing_count{};
  std::vector<DrawingExposure> exposures;
  std::size_t exposure_count{};
  std::vector<DrawingTweenSpanDescription> tweens;  // spans of the described exposures
  std::optional<DrawingInbetweenDescription> inbetween;
  std::vector<std::string> takes;
  std::string active_take;
  std::int32_t session_exposure{};
};
struct DrawingDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<DrawingLayerDescription> layers;
  AutomationState state;
};
}  // namespace vecto::core
