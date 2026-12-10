#pragma once
// Solved Camera fields (TRACK-003; motion-tracking.md 12.1). A camera channel that a Solved Camera
// graph writes (a Write input fed directly by the Solved Camera Sample socket that drives it:
// GraphEvaluation::solved_writes) shows the graph's result on the current frame, read-only and
// marked as solved, instead of the base value every other graph-driven field shows and edits.
// Where the sample applies no solved camera (no accepted solve, an Ambiguous or Insufficient
// outcome, a frame without a solved camera) the camera's own value applies: the field shows and
// edits it as usual and its tooltip says why. Nothing is written: the base values stay authored.
#include "vecto/core/animation.hpp"
#include "vecto/core/document_value_types.hpp"

#include <QtCore/QString>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class QLabel;
class QWidget;
namespace vecto::core {
class Document;
struct EditorServices;
} // namespace vecto::core

namespace vecto::ui { class ScrubbableDoubleSpinBox; }
namespace vecto::ui::windows {
struct SolvedFieldState final {
  bool solved{};               // every address shows an applied solved value: read-only
  std::optional<double> value; // their common solved value (none: mixed)
  std::optional<std::string> text; // the common solved text value of a choice (Lens Model; none: mixed)
  std::optional<core::Uuid> tracker; // the one tracker whose solve every address shows
  QString tip;                 // why the field shows what it shows; empty: no Solved Camera write
};
[[nodiscard]] SolvedFieldState solved_field_state(core::EditorServices&, const std::vector<core::AnimationPropertyAddress>&);
// The canvas follows the same rule, per object and per channel (WRAP-A fix MJ2; solved_channel_edits.hpp): a canvas
// manipulation (the 3-D move, the transform handles incl. the pivot, look-through camera navigation) writes
// `channels` (Position / Rotation property ids) of each of `objects`. An object with one of those channels solved on
// this frame is skipped by the edit, which says so once; when every object would be skipped nothing is left to edit
// and the gesture is refused with the inspector's explanation (the field's tooltip). Empty: the gesture proceeds.
[[nodiscard]] QString solved_transform_refusal(core::EditorServices&, const std::vector<core::Uuid>& objects,
                                               std::initializer_list<std::string_view> channels);
// A field's key gestures and track commands skip the Solved Camera channels it shows solved the same way: `targets`
// without them, and the status of the skip (empty: nothing skipped).
[[nodiscard]] QString drop_solved_addresses(core::EditorServices&, std::vector<core::AnimationPropertyAddress>& targets);
// "1370 px · 55.4° H": the solve's focal length in source pixels and the footage's horizontal field
// of view (its source width), beside the focal length in mm that the camera's film gate converts.
[[nodiscard]] QString solved_focal_readout(const core::Document&, const core::Uuid& tracker);
// Shows a numeric field's Solved Camera state (WRAP-A #17): while solved, the solved value read-only with as many
// of the field's decimals as fit beside its label, trailing button and unit (large solved positions keep their
// unit in view instead of clipping it), refitted whenever the field's text area is resized (the width actually
// available to it); out of the solved state the field's own decimals return.
void show_solved_number(ui::ScrubbableDoubleSpinBox&, const SolvedFieldState&);
// The read-only readout label beside the focal length field (hidden until a solve drives it).
[[nodiscard]] QLabel* make_solved_focal_readout(QWidget* parent);
// Shows the readout for the field's current Solved Camera state (animation_key_button.cpp publishes it).
void refresh_solved_focal_readout(QLabel& readout, const QWidget& field);
} // namespace vecto::ui::windows
