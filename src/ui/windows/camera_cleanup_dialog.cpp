#include "vecto/platform/environment.hpp"
#include "camera_cleanup_dialog.hpp"
#include "attribute_tooltips.hpp"
#include "mixed_value_widgets.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace vecto::ui::windows {
CameraCleanupDialog::CameraCleanupDialog(QWidget* parent, core::EditorServices& editor, core::Uuid tracker)
    : ProductDialog(parent, QStringLiteral("Clean Up Tracks"),
          QStringLiteral("Turn off the frames and tracks the camera solve found bad. Their samples stay: turning Enabled on restores them. "
                         "Solve with Refine afterwards."), DialogTone::question, u"eraser"),
      editor_(editor), tracker_(tracker) {
  setObjectName(QStringLiteral("tracking.cleanup"));
  auto* body = new QWidget(this);
  auto* grid = new QGridLayout(body); grid->setContentsMargins(0, 0, 0, 0); grid->setHorizontalSpacing(8); grid->setVerticalSpacing(6);
  int row = 0;
  const auto criterion = [&](MixedStateCheckBox*& check, ui::NumericField*& field, const QString& name, const QString& text, const QString& unit,
                             double minimum, double maximum, int decimals, double step) {
    check = new MixedStateCheckBox(text, body);
    check->setObjectName(QStringLiteral("tracking.cleanup.") + name); check->setToolTip(attribute_tooltip(check->objectName()));
    field = ui::make_numeric_field(unit, minimum, {.object_name = QStringLiteral("tracking.cleanup.") + name + QStringLiteral("-value"),
        .accessible_name = text, .minimum = minimum, .maximum = maximum, .decimals = decimals, .step = step, .keyboard_tracking = false}, body);
    field->setToolTip(attribute_tooltip(check->objectName()));
    grid->addWidget(check, row, 0); grid->addWidget(field, row, 1); ++row;
    connect(check, &QCheckBox::toggled, this, [this, field](bool on) { field->setEnabled(on); update_preview(); });
    connect(field->editor(), qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this] { update_preview(); });
  };
  criterion(bad_, bad_px_, QStringLiteral("bad-frames"), QStringLiteral("Frames above"), QStringLiteral("px"), .1, core::kCleanupPixelsMax, 1, .1);
  criterion(worst_, worst_percent_, QStringLiteral("worst"), QStringLiteral("Worst frames"), QStringLiteral("%"), .1, core::kCleanupPercentMax, 1, .1);
  criterion(short_, short_frames_, QStringLiteral("short"), QStringLiteral("Tracks shorter than"), QStringLiteral("frames"), 2,
            core::kCleanupFramesMax, 0, 1);
  criterion(high_, high_px_, QStringLiteral("high-error"), QStringLiteral("Tracks with solve error above"), QStringLiteral("px"), .1,
            core::kCleanupPixelsMax, 1, .1);
  corrected_ = new MixedStateCheckBox(QStringLiteral("Include manual and corrected tracks"), body);
  corrected_->setObjectName(QStringLiteral("tracking.cleanup.corrected")); corrected_->setToolTip(attribute_tooltip(corrected_->objectName()));
  grid->addWidget(corrected_, row++, 0, 1, 2);
  connect(corrected_, &QCheckBox::toggled, this, [this] { update_preview(); });
  delete_ = new MixedStateCheckBox(QStringLiteral("Delete affected automatic tracks"), body);
  delete_->setObjectName(QStringLiteral("tracking.cleanup.delete")); delete_->setToolTip(attribute_tooltip(delete_->objectName()));
  grid->addWidget(delete_, row++, 0, 1, 2);
  connect(delete_, &QCheckBox::toggled, this, [this] { update_preview(); });
  preview_ = new QLabel(body); preview_->setObjectName(QStringLiteral("tracking.cleanup.preview")); preview_->setWordWrap(true);
  grid->addWidget(preview_, row++, 0, 1, 2);
  grid->setColumnStretch(1, 1);
  add_body(body);
  confirm_ = add_button(QStringLiteral("Clean Up"), QDialog::Accepted, ButtonRole::primary);
  confirm_->setObjectName(QStringLiteral("tracking.cleanup.confirm"));
  add_cancel_button();
  set_default_button(confirm_);
  // Decoded once: scrubbing a threshold re-plans these inputs without decoding any track (m4).
  inputs_ = editor_.tracking.camera_cleanup_inputs(tracker_);
  outdated_ = editor_.tracking.camera_solve_outdated(tracker_);
  const auto* intent = editor_.session.document().motion_tracking.find(tracker_);
  set_settings(intent && intent->solve ? core::camera_cleanup_defaults(*intent->solve) : core::CameraCleanupSettings{});
}
core::CameraCleanupSettings CameraCleanupDialog::settings() const {
  core::CameraCleanupSettings s;
  s.bad_frames = bad_->isChecked(); s.bad_frame_px = bad_px_->editor()->value();
  s.worst = worst_->isChecked(); s.worst_percent = worst_percent_->editor()->value();
  s.short_lived = short_->isChecked(); s.short_frames = int(std::lround(short_frames_->editor()->value()));
  s.high_error = high_->isChecked(); s.high_error_px = high_px_->editor()->value();
  s.delete_automatic = delete_->isChecked();
  s.corrected = corrected_->isChecked();
  return s;
}
void CameraCleanupDialog::set_settings(const core::CameraCleanupSettings& s) {
  loading_ = true;  // one preview for the whole set, not one per control
  bad_->setChecked(s.bad_frames); bad_px_->editor()->setValue(s.bad_frame_px); bad_px_->setEnabled(s.bad_frames);
  worst_->setChecked(s.worst); worst_percent_->editor()->setValue(s.worst_percent); worst_percent_->setEnabled(s.worst);
  short_->setChecked(s.short_lived); short_frames_->editor()->setValue(s.short_frames); short_frames_->setEnabled(s.short_lived);
  high_->setChecked(s.high_error); high_px_->editor()->setValue(s.high_error_px); high_px_->setEnabled(s.high_error);
  delete_->setChecked(s.delete_automatic);
  corrected_->setChecked(s.corrected);
  loading_ = false;
  update_preview();
}
QString CameraCleanupDialog::preview_text() const { return preview_->text(); }
void CameraCleanupDialog::update_preview() {
  if (!preview_ || loading_ || !inputs_) return;
  if (outdated_) {
    preview_->setText(QStringLiteral("The camera solve is outdated (tracks or solve settings changed): Solve again before Clean Up."));
    if (confirm_) confirm_->setEnabled(false);
    return;
  }
  // VECTO_TRACKING_PROFILE: the cost of one preview (re-planning the cached inputs).
  static const bool profile = vecto::platform::environment_set("VECTO_TRACKING_PROFILE");
  const auto began = std::chrono::steady_clock::now();
  const auto plan = core::camera_cleanup_plan(*inputs_, settings());
  if (profile)
    std::fprintf(stderr, "clean up preview: %zu tracks, %.3f ms\n", inputs_->tracks.size(),
                 std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
  QString text = plan.empty() ? QStringLiteral("Nothing matches these thresholds.")
      : QStringLiteral("Disables %1 frames on %2 tracks").arg(plan.frames).arg(plan.disable.size());
  if (!plan.erase.empty()) text += QStringLiteral(" · deletes %1 automatic tracks").arg(plan.erase.size());
  if (plan.kept_linked) text += QStringLiteral(" · %1 linked or corrected automatic tracks disabled instead").arg(plan.kept_linked);
  if (plan.kept_corrected) text += QStringLiteral(" · %1 manual or corrected tracks left on").arg(plan.kept_corrected);
  if (plan.locked) text += QStringLiteral(" · %1 locked tracks skipped").arg(plan.locked);
  preview_->setText(text);
  if (confirm_) confirm_->setEnabled(!plan.empty());
}
bool run_camera_cleanup(QWidget* parent, core::EditorServices& editor, core::Uuid tracker) {
  CameraCleanupDialog dialog(parent, editor, tracker);
  if (dialog.exec() != QDialog::Accepted) return false;
  const auto result = editor.tracking.clean_up_camera_tracks(tracker, dialog.settings());
  if (!result.ok && !result.message.empty()) editor.tracking.status(result.message);
  return result.ok;
}
} // namespace vecto::ui::windows
