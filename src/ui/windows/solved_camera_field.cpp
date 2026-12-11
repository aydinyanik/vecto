#include "solved_camera_field.hpp"
#include "attribute_tooltips.hpp"
#include "mixed_value_widgets.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/solved_camera.hpp"
#include "vecto/core/tracking_commands.hpp"

#include <QtCore/QEvent>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::ui::windows {
namespace {
// A solved camera's source frame number (the Tracks list's Frames column and the solve's ranges).
QString frame_label(const core::Document& document, const core::MotionTrackerIntent& tracker, std::int64_t pts) {
  const auto* image = document.raster.find_image(document.motion_tracking.footage(tracker.owner));
  const double fps = image && image->video ? image->video->frames_per_second : 0;
  if (!tracker.frames || !(fps > 0)) return QString::number(pts);
  const auto& table = *tracker.frames;
  return QString::number(std::llround((double(pts) - double(table.origin_pts)) * table.time_base_num / table.time_base_den * fps));
}
QString solved_tip(core::EditorServices& editor, const core::GraphSolvedWrite& write) {
  const auto& document = editor.session.document();
  const auto tracker_name = document.name_of(write.tracker);
  const auto name = QString::fromUtf8(tracker_name.data(), qsizetype(tracker_name.size()));
  const auto* tracker = document.motion_tracking.find(write.tracker);
  if (!tracker || !tracker->solve) return QStringLiteral("Solved Camera graph: %1 has no accepted camera solve, so the camera's own value applies.").arg(name);
  const auto& solve = *tracker->solve;
  if (!core::camera_solve_published(solve.outcome))
    return QStringLiteral("Solved Camera graph: the solve of %1 is %2, so no solved camera is applied; the camera's own value applies.")
        .arg(name, QString::fromUtf8(core::camera_solve_outcome_label(solve.outcome).data()));
  const auto range = solve.cameras.empty() ? QStringLiteral("none")
      : frame_label(document, *tracker, solve.cameras.front().pts) + QChar(0x2013) + frame_label(document, *tracker, solve.cameras.back().pts);
  if (!write.applied)
    return QStringLiteral("Solved Camera graph: %1 has no solved camera on this frame (solved frames %2), so the camera's own value applies.")
        .arg(name, range);
  auto tip = write.held ? QStringLiteral("Solved by %1 (frames %2), held from the nearest solved frame. Turn off or delete the Solved Camera graph to edit.")
                        : QStringLiteral("Solved by %1 (frames %2). Turn off or delete the Solved Camera graph to edit.");
  tip = tip.arg(name, range);
  if (editor.tracking.camera_solve_outdated(write.tracker))
    tip += QStringLiteral(" The solve is outdated: its tracks or settings changed since; Solve again.");
  return tip;
}
} // namespace

SolvedFieldState solved_field_state(core::EditorServices& editor, const std::vector<core::AnimationPropertyAddress>& addresses) {
  SolvedFieldState state;
  const auto& evaluation = editor.node_graphs.graph_evaluation();
  if (evaluation.solved_writes.empty() || addresses.empty()) return state;
  QStringList tips;
  std::size_t applied{};
  bool mixed{}, one_tracker{true};
  for (const auto& address : addresses) {
    const auto same = [&](const auto& write) { return write.owner == address.owner && write.property == address.property; };
    const auto solved = std::ranges::find_if(evaluation.solved_writes, same);
    if (solved == evaluation.solved_writes.end()) continue;
    const auto write = std::ranges::find_if(evaluation.writes, same);
    const auto* number = write == evaluation.writes.end() ? nullptr : std::get_if<double>(&write->value);
    const auto* text = write == evaluation.writes.end() ? nullptr : std::get_if<std::string>(&write->value);
    if (!number && !text) continue;
    if (const auto tip = solved_tip(editor, *solved); !tips.contains(tip)) tips << tip;
    if (!solved->applied) continue;
    if (number && state.value && std::abs(*state.value - *number) > 1e-9) mixed = true;
    if (text && state.text && *state.text != *text) mixed = true;
    if (state.tracker && *state.tracker != solved->tracker) one_tracker = false;
    if (number) state.value = *number; else state.text = *text;
    state.tracker = solved->tracker;
    ++applied;
  }
  state.tip = tips.join(QLatin1Char('\n'));
  state.solved = applied == addresses.size();
  if (!state.solved || mixed) { state.value.reset(); state.text.reset(); }
  if (!state.solved || !one_tracker) state.tracker.reset();
  return state;
}

QString solved_transform_refusal(core::EditorServices& editor, const std::vector<core::Uuid>& objects,
                                 std::initializer_list<std::string_view> channels) {
  const auto& evaluation = editor.node_graphs.graph_evaluation();
  if (evaluation.solved_writes.empty() || objects.empty()) return {};
  QString tip;
  for (const auto& object : objects) {
    const core::GraphSolvedWrite* write{};
    for (const auto channel : channels)
      if ((write = core::applied_solved_write(evaluation, object, channel))) break;
    if (!write) return {};  // this object is edited (its solved channels, if any, are skipped)
    if (tip.isEmpty()) tip = solved_tip(editor, *write);
  }
  return tip;
}

QString drop_solved_addresses(core::EditorServices& editor, std::vector<core::AnimationPropertyAddress>& targets) {
  const auto& evaluation = editor.node_graphs.graph_evaluation();
  if (evaluation.solved_writes.empty()) return {};
  std::vector<core::Uuid> skipped;
  std::string property;
  std::erase_if(targets, [&](const core::AnimationPropertyAddress& address) {
    if (!core::applied_solved_write(evaluation, address.owner, address.property)) return false;
    if (std::ranges::find(skipped, address.owner) == skipped.end()) skipped.push_back(address.owner);
    if (property.empty()) property = address.property;
    return true;
  });
  return skipped.empty() ? QString() : QString::fromStdString(core::solved_channels_skipped_text(editor.session.document(), skipped, property));
}

namespace {
constexpr const char* kOwnDecimals = "solvedOwnDecimals";
// The line edit's frame and inner margins around its text.
constexpr int kTextInset = 6;
// What the field's minimum width needs besides its label, text and trailing button: the gap before that button and
// the line edit's own inset in the field.
constexpr int kFieldInset = 10;
// The text area the field's minimum width keeps free for its value (ScrubbableDoubleSpinBox::minimumSizeHint).
void keep_text_area(ui::ScrubbableDoubleSpinBox& field, int width) {
  if (field.property("minimumTextArea").toInt() == width) return;
  field.setProperty("minimumTextArea", width);
  field.updateGeometry();
}
// A solved field's value with as many of its own decimals as fit the text area between its label and its trailing
// button (the line edit's margins) as laid out now.
void fit_solved_decimals(ui::ScrubbableDoubleSpinBox& field) {
  const auto own = field.property(kOwnDecimals);
  if (!own.isValid()) return;
  const auto solved = field.property("solvedValue");
  const auto value = solved.isValid() ? std::optional{solved.toDouble()} : std::nullopt;
  const auto* line = field.findChild<QLineEdit*>();
  const auto margins = line ? line->textMargins() : QMargins{};
  const int room = line ? line->width() - margins.left() - margins.right() - kTextInset : 0;
  // Zero decimals would turn a fractional field into an integer field that
  // rounds its value, so only a field that is integer already reaches it.
  const int fewest = std::min(1, own.toInt());
  // A read-only value cannot be scrolled into view, so the field never gets narrower than the value with its fewest
  // decimals and its unit, whatever the width of the interface font.
  if (line) {
    field.setDecimals(fewest);
    set_numeric_mixed(field, !value, value);
    keep_text_area(field, line->fontMetrics().horizontalAdvance(line->text()) + kTextInset + kFieldInset);
  }
  for (int shown = own.toInt(); shown >= fewest; --shown) {
    field.setDecimals(shown);
    set_numeric_mixed(field, !value, value);
    if (room <= 0 || !line || line->fontMetrics().horizontalAdvance(line->text()) <= room) break;
  }
}
// Re-fits while the field is solved whenever its text area changes size (the inspector's width, the Coordinates
// labels), so the decimals always follow the width actually available to the field.
class SolvedDecimalsFit final : public QObject {
 public:
  explicit SolvedDecimalsFit(ui::ScrubbableDoubleSpinBox& field) : QObject(&field), field_(field) {}
 protected:
  bool eventFilter(QObject*, QEvent* event) override {
    if (event->type() == QEvent::Resize && field_.property(kOwnDecimals).isValid()) fit_solved_decimals(field_);
    return false;
  }
 private:
  ui::ScrubbableDoubleSpinBox& field_;
};
} // namespace

void show_solved_number(ui::ScrubbableDoubleSpinBox& field, const SolvedFieldState& solved) {
  const auto own = field.property(kOwnDecimals);
  if (!solved.solved) {
    if (!own.isValid()) return;
    field.setProperty(kOwnDecimals, QVariant{});
    keep_text_area(field, 0);
    field.setDecimals(own.toInt());
    set_numeric_mixed(field, field.property("vectoMixed").toBool(), field.value());  // the panel's value, re-shown
    return;
  }
  if (!own.isValid()) field.setProperty(kOwnDecimals, field.displayDecimals());
  if (auto* line = field.findChild<QLineEdit*>(); line && !field.property("solvedDecimalsFit").toBool()) {
    field.setProperty("solvedDecimalsFit", true);
    line->installEventFilter(new SolvedDecimalsFit(field));
  }
  fit_solved_decimals(field);
}

QString solved_focal_readout(const core::Document& document, const core::Uuid& tracker_id) {
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker || !tracker->solve || !(tracker->solve->lens.focal > 0) || !tracker->source.width) return {};
  const double focal = tracker->solve->lens.focal;
  const double field_of_view = 2 * std::atan(double(tracker->source.width) / (2 * focal)) * 180 / std::numbers::pi;
  return QStringLiteral("%1 px · %2° H").arg(std::llround(focal)).arg(field_of_view, 0, 'f', 1);
}

QLabel* make_solved_focal_readout(QWidget* parent) {
  auto* readout = new QLabel(parent);
  readout->setObjectName(QStringLiteral("camera.focal_length.solved"));
  readout->setToolTip(attribute_tooltip(readout->objectName()));
  readout->setAccessibleName(QStringLiteral("Solved focal length in pixels and horizontal field of view"));
  readout->setTextInteractionFlags(Qt::TextSelectableByMouse);
  readout->hide();
  return readout;
}

void refresh_solved_focal_readout(QLabel& readout, const QWidget& field) {
  const auto text = field.property("solvedReadout").toString();
  if (readout.text() != text) readout.setText(text);
  readout.setVisible(!text.isEmpty());
}
} // namespace vecto::ui::windows
