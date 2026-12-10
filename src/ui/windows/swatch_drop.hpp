#pragma once

#include "swatch_chip_grid.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/swatch.hpp"

#include <QtCore/QPoint>
#include <QtCore/QString>
#include <QtGui/QCursor>

#include <functional>
#include <optional>
#include <vector>

class QDropEvent;
class QMimeData;
class QWidget;

namespace vecto::core {
enum class AppearanceEntryKind : std::uint8_t;
}  // namespace vecto::core

namespace vecto::ui::windows {

// Material drops use the same native assignment/relink commands as RPC and Attributes.
bool handle_material_drop(core::EditorServices&, QDropEvent*, const std::vector<core::Uuid>& targets,
    bool tags, bool commit, const std::function<void()>& changed, const std::function<void(QString)>& failed);

// SWATCH-001 drag-apply and Ctrl+Alt sampling helpers shared by the canvas,
// Object Manager rows, color cards and the Swatches panel.

// A Recent/Document color chip or other plain color drag (payload: hex).
inline constexpr char kSwatchColorMimeType[] = "application/x-vecto-color";
// A whole Color Set dragged from the Paint Brush bar (payload: one hex color per line).
inline constexpr char kColorSetMimeType[] = "application/x-vecto-color-set";

// The swatch a panel chip drag carries. `source` owns it: the document, or a library
// the Swatches panel shows (library swatches are copied into the document on drop).
struct DraggedSwatch final {
  core::Uuid id;
  const core::SwatchIntent* swatch{};
  const core::Document* source{};
};
[[nodiscard]] std::optional<DraggedSwatch> dragged_swatch(const QMimeData* mime, const core::Document& document);
// Swatch id of a panel chip drag, when the swatch still exists.
[[nodiscard]] std::optional<core::Uuid> swatch_drag_id(const QMimeData* mime, const core::Document& document);
// Color of a Recent/Document chip drag.
[[nodiscard]] std::optional<core::Color> dragged_plain_color(const QMimeData* mime);
// A dropped swatch copies. Holding Alt links it, which only a Global swatch can do.
[[nodiscard]] core::SwatchApplyMode swatch_apply_mode(Qt::KeyboardModifiers modifiers) noexcept;
// Targets the gesture would change (the rest are skipped as ineligible).
[[nodiscard]] std::size_t swatch_eligible_count(const core::Document& document, const core::SwatchIntent& swatch,
                                                const std::vector<core::AnimationPropertyAddress>& targets,
                                                core::SwatchApplyMode mode);
// Drag tooltip: "Link 'Red' to 2 targets · 1 ineligible skipped".
[[nodiscard]] QString swatch_drop_tip(const core::Document& document, const core::SwatchIntent& swatch,
                                      const std::vector<core::AnimationPropertyAddress>& targets,
                                      core::SwatchApplyMode mode);
// Handles a swatch or plain color DragEnter/DragMove (drop = false) or Drop (true) onto
// `targets`, showing the tooltip at the pointer. Every entry is accepted: Qt sends no more
// moves to a widget that ignored DragEnter, and the targets under the pointer change as it
// moves. Moves and drops without eligible targets are ignored. A drop is one undo record.
// Returns whether the event was a swatch or plain color drag.
bool handle_swatch_drop(core::EditorServices& editor, QDropEvent* event, QWidget* widget,
                        const std::vector<core::AnimationPropertyAddress>& targets, bool drop,
                        const std::function<void()>& changed, const std::function<void(QString)>& failed);
// A color swatch or chip over an empty part of a gradient ramp, which adds a stop there.
// Shows the tip and accepts the drag. Returns the color only for a drop that may go ahead
// (`available`: the ramp has a target); the caller adds the stop as one undo record.
// `can_link`: the ramp's stops can link, so Alt asks for a link and refuses a Plain swatch.
[[nodiscard]] std::optional<core::Color> accept_ramp_stop_drag(core::EditorServices& editor, QDropEvent* event,
                                                               QWidget* widget, bool drop, bool available,
                                                               bool can_link);
// Applies the drag's swatch to the new stops in the caller's transaction, under the drop's
// modifiers: Alt links them to a Global swatch. A plain color chip already gave them their color.
[[nodiscard]] core::ActionResult apply_dragged_swatch(core::EditorServices& editor, const QDropEvent& event,
                                                      const std::vector<core::AnimationPropertyAddress>& stops);
// Appearance color targets of an object's first base Fill/Stroke. When the object
// is selected, every selected object's matching entry joins the gesture.
[[nodiscard]] std::vector<core::AnimationPropertyAddress> swatch_object_targets(
    const core::EditorServices& editor, const core::Uuid& object, core::AppearanceEntryKind kind,
    std::optional<core::AnimationPropertyAddress> field = std::nullopt);
// Plain color carried by a color chip or Fill/Stroke settings drag.
[[nodiscard]] std::optional<core::Color> dragged_color(const QMimeData* mime, const core::Document& document);

// Process-wide hooks the canvas and Swatches panel register for the shared
// eyedropper gesture (see SwatchEyedropperGesture).
// What a Ctrl+Alt sample would link to at a screen point: the solid vector Fill or
// Stroke color under it, or why nothing there can link (a pixel object, a gradient,
// an animated color, empty canvas or another window).
struct ColorLinkSample final {
  std::optional<core::AnimationPropertyAddress> source;
  QString refusal;
};

struct SwatchSamplingHooks final {
  // The canvas color a Ctrl+Alt sample links to under a global screen point.
  std::function<ColorLinkSample(QPoint)> color_link_at;
  // Whether a global point is over the Swatches panel (release creates a swatch).
  std::function<bool(QPoint)> swatches_panel_at;
  // SWATCH-002 rail mini palette: follows a sampler drag at a global point
  // (entering the rail button spring-loads the flyout) and returns the flyout
  // chip under it, resolved by identity (authored value + swatch id).
  std::function<std::optional<SwatchChip>(QPoint)> palette_track;
  // The sampler drag ended (hover cleared; the flyout closes once the pointer leaves).
  std::function<void()> palette_end;
  // Library chip drags name a swatch outside the document: the library that shows it...
  std::function<const core::Document*(const core::Uuid&)> library_of_swatch;
  // ...and its copy in the document, made inside the caller's transaction.
  std::function<std::optional<core::Uuid>(const core::Uuid&)> use_library_swatch;
};
[[nodiscard]] SwatchSamplingHooks& swatch_sampling_hooks();
// Flyout chip under a sampler drag from the color control `owner` (see palette_track).
[[nodiscard]] std::optional<SwatchChip> track_palette_sample(QWidget& owner, QPoint global);
void end_palette_sample();
// Whether releasing on `chip` links (Global/Spot, or Ctrl+Alt) rather than copying.
[[nodiscard]] bool palette_chip_links(const SwatchChip& chip, Qt::KeyboardModifiers modifiers) noexcept;
// Applies a flyout swatch chip to `owner`'s targets (link, or a gradient copy);
// one undo record. Color copies commit through the sampler's own preview instead.
bool apply_palette_swatch(QWidget& owner, const SwatchChip& chip, Qt::KeyboardModifiers modifiers);
// A Ctrl+Alt sample from the color control `owner` at `global`; nullopt when the
// modifiers do not ask for a link or `owner` has no chain badge.
[[nodiscard]] std::optional<ColorLinkSample> sampled_color_link(QWidget& owner, QPoint global,
                                                                Qt::KeyboardModifiers modifiers);
// Links the targets of `owner`'s chain badge with the sampled `source` color through a
// shared Global swatch (one undo record).
bool link_sampled_color(QWidget& owner, const core::AnimationPropertyAddress& source);
// Shows `message` through `owner`'s chain badge warning path.
void warn_sampled_link(QWidget& owner, const QString& message);
// Whether releasing a sample from `owner` at `global` lands on the Swatches panel.
[[nodiscard]] bool swatches_panel_drop_at(QWidget& owner, QPoint global);
// Creates a Global swatch from `owner`'s current color (drag onto the panel).
bool create_swatch_from_control(QWidget& owner);
// Crosshair with a chain badge, shown while a Ctrl+Alt link is available.
[[nodiscard]] const QCursor& swatch_link_cursor();

}  // namespace vecto::ui::windows
