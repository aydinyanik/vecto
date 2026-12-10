#pragma once
// API-012 Pencil strokes and brushes over explicit IDs (docs/slices/API-012-strokes.md): drawing a
// stroke from explicit samples through the Pencil's begin/append/commit commands in one undo step,
// Clean Up Path, Recognize Shapes, pressure profiles, the built-in brush catalog and brush assignment.
#include "vecto/core/animation_value.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/automation_paths.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/tool_session.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kStrokeSamples = 128, kStrokeTargets = 16, kStrokePressureKnots = 128,
                             kStrokeDescribedKnots = 1024, kStrokeSettings = 32;

using StrokeSetting = std::pair<std::string, AnimationValue>;
// A built-in preset by name, then Stroke width and brush-setting overrides.
struct StrokeBrushSpec final {
  std::string preset;
  std::optional<double> width;
  std::vector<StrokeSetting> settings;
};
// The Stroke settings a brush spec may set and a describe reports (stroke_width,
// stroke_pressure_influence and every brush_* field), in declaration order.
[[nodiscard]] std::span<const std::string_view> stroke_brush_fields() noexcept;
// Resolves `spec` against the built-in presets; a refusal names the unknown preset or invalid override.
[[nodiscard]] std::optional<LifecycleRefusal> stroke_brush(const StrokeBrushSpec& spec, AppearanceEntry& brush);

struct StrokeCatalogEntry final {
  std::string name, category, family;
  double width{};
};
struct StrokeEntryDescription final {
  Uuid entry;
  bool enabled{};
  std::vector<StrokeSetting> settings;
};
struct StrokeDescription final {
  Uuid id;
  bool curve{};
  std::vector<PathPressureKnot> pressure;  // Curves only, at most kStrokeDescribedKnots
  std::size_t pressure_count{};
  std::vector<StrokeEntryDescription> strokes;  // base-appearance Stroke entries
};
struct StrokeDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<StrokeDescription> targets;
  AutomationState state;
};

struct StrokeSample final {
  Point position;
  std::optional<double> pressure;  // absent: no pressure (a mouse)
  double tilt_x{}, tilt_y{}, roll{};
  std::optional<double> time;  // seconds; derives velocity as the canvas capture does
};
struct StrokeSculptSpec final {
  std::string owner, contour, segment;
  double parameter{0.5};
};
struct StrokeTargetSpec final {
  std::string target, entry;  // entry empty: the topmost Stroke
};
enum class StrokeSpace { world, artboard };
enum class StrokeMode { pencil, sculpt, knife, blob };
enum class StrokeEditKind { draw, brush, cleanup, recognize, pressure };
struct StrokeEditRequest final {
  StrokeEditKind kind{StrokeEditKind::draw};
  StrokeMode mode{StrokeMode::pencil};             // draw
  std::vector<StrokeSample> samples;               // draw
  StrokeSpace space{StrokeSpace::world};           // draw
  double zoom{1.0};                                // draw/cleanup: screen pixels per document unit
  double smoothing{50.0};                          // draw
  bool close{};                                    // draw (pencil)
  std::optional<StrokeBrushSpec> brush;            // draw (pencil/sculpt) and brush
  std::optional<StrokeSculptSpec> sculpt;          // draw (sculpt)
  double knife_width{};                            // draw (knife)
  BlobBrushSettings blob;                          // draw (blob)
  std::vector<std::string> targets;                // draw (knife/blob context), recognize
  std::vector<StrokeTargetSpec> entries;           // brush
  bool keep_width{};                               // brush
  std::string owner;                               // cleanup/pressure
  double amount{50.0};                             // cleanup
  std::optional<double> corner_angle;              // cleanup
  std::vector<PathAnchorSpec> anchors;             // cleanup
  std::vector<PathPressureKnot> knots;             // pressure
};
struct StrokeEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<Uuid> created, selection;
  std::vector<PathComponentRef> components;
  bool committed{}, history_recorded{};
  std::string label, message;
  AutomationState state;
};
}  // namespace vecto::core
