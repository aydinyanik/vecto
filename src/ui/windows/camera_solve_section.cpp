#include "inspector_refresh.hpp"
#include "camera_solve_section.hpp"
#include "matte_model_install.hpp"
#include "attribute_tooltips.hpp"
#include "camera_cleanup_dialog.hpp"
#include "camera_solve_errors_dialog.hpp"
#include "camera_scene_section.hpp"
#include "collapsible_attribute_section.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "ui_icons.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/camera_solver.hpp"
#include "vecto/core/dense_cloud_settings.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_progress.hpp"
#include <QtCore/QPointer>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
CameraSolveSection::CameraSolveSection(core::EditorServices& editor, std::function<void()> changed, std::function<void(QString)> failed,
                                       QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)),
      gesture_(editor, [this](QString message) { if (failed_) failed_(std::move(message)); },
          [this](const core::ActionResult& result) {
            if (!result.ok && failed_ && !result.message.empty()) failed_(QString::fromStdString(result.message));
            refresh(tracker_); if (changed_) changed_();
          }) {
  setObjectName(QStringLiteral("tracking.solve"));
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(4);
  const auto group = add_attribute_group(layout, QStringLiteral("Camera Solve"), this);
  group.section->setObjectName(QStringLiteral("tracking.solve.section"));
  // Header: Camera Track (detect, track and solve the playback range) and Solve (the current tracks).
  auto* actions = new QWidget(this);
  auto* header = new QHBoxLayout(actions); header->setContentsMargins(0, 0, 0, 0); header->setSpacing(2);
  camera_ = new QToolButton(actions); camera_->setObjectName(QStringLiteral("tracking.camera-track"));
  set_icon_button(camera_, u"camera", attribute_tooltip(camera_->objectName()), {16, 16});
  camera_->setAccessibleName(QStringLiteral("Camera Track")); camera_->setFixedSize(22, 22);
  header->addWidget(camera_);
  connect(camera_, &QToolButton::clicked, this, [this] { report(editor_.tracking.camera_track(tracker_)); });
  solve_ = new QToolButton(actions); solve_->setObjectName(QStringLiteral("tracking.solve.run"));
  set_icon_button(solve_, u"repeat", attribute_tooltip(solve_->objectName()), {16, 16});
  solve_->setAccessibleName(QStringLiteral("Solve")); solve_->setFixedSize(22, 22);
  header->addWidget(solve_);
  // Repair (TRACK-003 T3a-2): Clean Up, Delete Automatic Tracks and the point cloud overlay.
  const auto tool = [&](QToolButton*& button, QStringView icon, const QString& name, const QString& label) {
    button = new QToolButton(actions); button->setObjectName(name);
    set_icon_button(button, icon, attribute_tooltip(name), {16, 16});
    button->setAccessibleName(label); button->setFixedSize(22, 22);
    header->addWidget(button);
  };
  tool(cleanup_, u"eraser", QStringLiteral("tracking.solve.cleanup"), QStringLiteral("Clean Up Tracks"));
  tool(delete_automatic_, u"trash-2", QStringLiteral("tracking.solve.delete-automatic"), QStringLiteral("Delete Automatic Tracks"));
  tool(cloud_, u"grip", QStringLiteral("tracking.solve.point-cloud"), QStringLiteral("Point Cloud"));
  cloud_->setCheckable(true);
  // Error inspector (TRACK-004 T4c): the Solve Errors curves, the residual lines and the residual heat.
  tool(errors_, u"activity", QStringLiteral("tracking.solve.errors"), QStringLiteral("Solve Errors"));
  tool(residuals_, u"move-diagonal", QStringLiteral("tracking.solve.residuals"), QStringLiteral("Residuals"));
  tool(heat_, u"grid-2x2", QStringLiteral("tracking.solve.residual-heat"), QStringLiteral("Residual Heat"));
  residuals_->setCheckable(true); heat_->setCheckable(true);
  // Dense Point Cloud (TRACK-005): reconstructs the surfaces the solved camera saw.
  tool(dense_, u"cloud", QStringLiteral("tracking.dense.run"), QStringLiteral("Dense Point Cloud"));
  group.section->setHeaderWidget(actions);
  connect(solve_, &QToolButton::clicked, this, [this] { report(editor_.tracking.solve_camera(tracker_)); });
  connect(cleanup_, &QToolButton::clicked, this, [this] { (void)run_camera_cleanup(this, editor_, tracker_); refresh(tracker_); if (changed_) changed_(); });
  connect(delete_automatic_, &QToolButton::clicked, this, [this] { report(editor_.tracking.delete_automatic_tracks(tracker_)); });
  // A view aid: the overlay's visibility is transient view state (never in the document).
  connect(cloud_, &QToolButton::toggled, this, [this](bool on) { editor_.tracking.show_point_cloud = on; if (changed_) changed_(); });
  connect(residuals_, &QToolButton::toggled, this, [this](bool on) { editor_.tracking.show_residuals = on; if (changed_) changed_(); });
  connect(heat_, &QToolButton::toggled, this, [this](bool on) { editor_.tracking.show_residual_heat = on; if (changed_) changed_(); });
  connect(errors_, &QToolButton::clicked, this, [this] { (void)open_solve_errors(window(), editor_, tracker_, changed_); });
  connect(dense_, &QToolButton::clicked, this, [this] {
    report(editor_.tracking.dense_point_cloud(tracker_));
  });
  auto* row = new QHBoxLayout; row->setContentsMargins(0, 0, 0, 0); row->setSpacing(6);
  mode_ = new QComboBox(this); mode_->setObjectName(QStringLiteral("tracking.solve.mode"));
  for (const auto mode : {core::CameraSolveMode::automatic, core::CameraSolveMode::rotation_only, core::CameraSolveMode::refine})
    mode_->addItem(QString::fromUtf8(core::camera_solve_mode_label(mode).data()), int(mode));
  mode_->setToolTip(attribute_tooltip(mode_->objectName())); mode_->setAccessibleName(QStringLiteral("Solve mode"));
  row->addWidget(mode_);
  connect(mode_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (refreshing_ || index < 0) return;
    const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
    if (!tracker) return;
    auto next = tracker->solve_settings; next.mode = core::CameraSolveMode(mode_->itemData(index).toInt());
    report(editor_.tracking.set_solve_settings(tracker_, next));
  });
  features_ = ui::make_numeric_field(QStringLiteral("Features"), core::kCameraSolveFeaturesDefault,
      {.object_name = QStringLiteral("tracking.solve.features"), .accessible_name = QStringLiteral("Automatic features per frame"),
       .minimum = double(core::kCameraSolveFeaturesMin), .maximum = double(core::kCameraSolveFeaturesMax), .decimals = 0, .step = 10,
       .keyboard_tracking = false}, this);
  features_->setToolTip(attribute_tooltip(QStringLiteral("tracking.solve.features")));
  row->addWidget(features_, 1);
  auto* field = features_->editor();
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (refreshing_) return;
    const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
    if (!tracker || !gesture_.begin("Edit Camera Solve Settings")) return;
    auto next = tracker->solve_settings; next.features = int(std::lround(value));
    gesture_.check(editor_.tracking.set_solve_settings(tracker_, next));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  field->setResetCallback([this] {
    const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
    if (!tracker) return;
    auto next = tracker->solve_settings; next.features = core::kCameraSolveFeaturesDefault;
    report(editor_.tracking.set_solve_settings(tracker_, next));
  });
  distortion_ = new MixedStateCheckBox(QStringLiteral("Distortion"), this, true);
  distortion_->setObjectName(QStringLiteral("tracking.solve.distortion"));
  distortion_->setToolTip(attribute_tooltip(distortion_->objectName()));
  bind_check_default(distortion_, true);
  row->addWidget(distortion_);
  connect(distortion_, &QCheckBox::clicked, this, [this](bool on) {
    if (refreshing_) return;
    const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
    if (!tracker) return;
    auto next = tracker->solve_settings; next.estimate_distortion = on;
    report(editor_.tracking.set_solve_settings(tracker_, next));
  });
  group.column->addLayout(row);

  // Auto Masks: an analysis input of the tracker stored with the solve settings, never animated. The
  // models are optional: choosing a mode without them offers the download first.
  auto* masks_row = new QHBoxLayout;
  masks_row->setContentsMargins(0, 0, 0, 0);
  masks_row->setSpacing(6);
  auto* masks_label = new QLabel(QStringLiteral("Auto Masks"), this);
  masks_label->setToolTip(attribute_tooltip(QStringLiteral("tracking.solve.auto-masks")));
  masks_row->addWidget(masks_label);
  auto_masks_ = new QComboBox(this);
  auto_masks_->setObjectName(QStringLiteral("tracking.solve.auto-masks"));
  for (const auto mode : {core::TrackingAutoMasks::off, core::TrackingAutoMasks::subjects, core::TrackingAutoMasks::sky,
                          core::TrackingAutoMasks::subjects_and_sky}) {
    auto_masks_->addItem(QString::fromUtf8(core::tracking_auto_masks_label(mode).data()), int(mode));
  }
  auto_masks_->setToolTip(attribute_tooltip(auto_masks_->objectName()));
  auto_masks_->setAccessibleName(QStringLiteral("Auto Masks"));
  masks_label->setBuddy(auto_masks_);
  masks_row->addWidget(auto_masks_, 1);
  connect(auto_masks_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (refreshing_ || index < 0) return;
    const auto mode = core::TrackingAutoMasks(auto_masks_->itemData(index).toInt());
    const auto apply = [this, mode] {
      const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
      if (!tracker) return;
      report(editor_.tracking.set_solve_settings(tracker_, tracker->solve_settings, mode));
    };
    if (mode == core::TrackingAutoMasks::off || tracking_mask_models_available()) {
      // Models installed since startup (another window, a manual copy) are picked up here.
      if (mode != core::TrackingAutoMasks::off) configure_tracking_mask_models_from_storage();
      apply();
      return;
    }
    install_tracking_mask_models_interactively(this, [guard = QPointer<CameraSolveSection>(this), apply](bool installed) {
      if (!guard) return;
      if (installed) apply();
      else guard->refresh(guard->tracker_);
    });
  });
  group.column->addLayout(masks_row);

  // Dense Point Cloud's job settings: stored on the tracker like the solve's Mode, never animated.
  auto* dense_row = new QHBoxLayout;
  dense_row->setContentsMargins(0, 0, 0, 0);
  dense_row->setSpacing(6);
  auto* density_label = new QLabel(QStringLiteral("Density"), this);
  density_label->setToolTip(attribute_tooltip(QStringLiteral("tracking.dense.density")));
  dense_row->addWidget(density_label);
  density_ = new QComboBox(this);
  density_->setObjectName(QStringLiteral("tracking.dense.density"));
  for (const auto density : {core::DenseCloudDensity::low, core::DenseCloudDensity::medium, core::DenseCloudDensity::high}) {
    density_->addItem(QString::fromUtf8(core::dense_cloud_density_label(density).data()), int(density));
  }
  density_->setToolTip(attribute_tooltip(density_->objectName()));
  density_->setAccessibleName(QStringLiteral("Dense point cloud density"));
  density_label->setBuddy(density_);
  dense_row->addWidget(density_);
  connect(density_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (refreshing_ || index < 0) return;
    const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
    if (!tracker) return;
    auto next = tracker->dense;
    next.density = core::DenseCloudDensity(density_->itemData(index).toInt());
    report(editor_.tracking.set_dense_cloud_settings(tracker_, next));
  });

  min_angle_ = ui::make_numeric_field(QStringLiteral("Min Angle"), core::DenseCloudSettings{}.min_angle,
      {.object_name = QStringLiteral("tracking.dense.min-angle"),
       .accessible_name = QStringLiteral("Dense point cloud minimum angle"),
       .minimum = core::kDenseCloudMinAngleLow,
       .maximum = core::kDenseCloudMinAngleHigh,
       .decimals = 1,
       .step = .5,
       .keyboard_tracking = false,
       .suffix = QStringLiteral("°")},
      this);
  min_angle_->setToolTip(attribute_tooltip(QStringLiteral("tracking.dense.min-angle")));
  dense_row->addWidget(min_angle_, 1);
  auto* angle = min_angle_->editor();
  connect(angle, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (refreshing_) return;
    const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
    if (!tracker || !gesture_.begin("Edit Dense Point Cloud Settings")) return;
    auto next = tracker->dense;
    next.min_angle = value;
    gesture_.check(editor_.tracking.set_dense_cloud_settings(tracker_, next));
  });
  connect(angle, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  angle->setEditingCanceledCallback([this] { gesture_.cancel(); });
  angle->setResetCallback([this] {
    const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
    if (!tracker) return;
    auto next = tracker->dense;
    next.min_angle = core::DenseCloudSettings{}.min_angle;
    report(editor_.tracking.set_dense_cloud_settings(tracker_, next));
  });
  group.column->addLayout(dense_row);

  outcome_ = new QLabel(this); outcome_->setObjectName(QStringLiteral("tracking.solve.outcome"));
  outcome_->setWordWrap(true); outcome_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  outcome_->setToolTip(attribute_tooltip(outcome_->objectName()));
  group.column->addWidget(outcome_);
  // The solved scene: alignment picks, known distance and cards (TRACK-003 T3b).
  scene_ = new CameraSceneSection(editor_, changed_, failed_, this);
  layout->addWidget(scene_);
}
void CameraSolveSection::report(const core::ActionResult& result) {
  if (!result.ok && failed_ && !result.message.empty()) failed_(QString::fromStdString(result.message));
  refresh(tracker_);
  if (changed_) changed_();
}
void CameraSolveSection::refresh(core::Uuid tracker_id) {
  tracker_ = tracker_id;
  const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
  const bool running = editor_.tracking.progress().running;
  const bool locked = !tracker || editor_.session.document().effective_lock(tracker_, core::LockScope::full_branch);
  bool ready = tracker && !running && !locked;
  {
    const QSignalBlocker mode_block(mode_), distortion_block(distortion_), field_block(features_->editor());
    const QSignalBlocker density_block(density_), angle_block(min_angle_->editor()), masks_block(auto_masks_);
    refreshing_ = true;
    if (tracker) {
      mode_->setCurrentIndex(mode_->findData(int(tracker->solve_settings.mode)));
      if (!InspectorRefresh::preserve_pending_input(features_->editor(), editor_)) features_->editor()->setValue(tracker->solve_settings.features);
      distortion_->setChecked(tracker->solve_settings.estimate_distortion);
      // A supplied lens is used as given: nothing about it is estimated.
      distortion_->setEnabled(ready && !tracker->lens.known);
      auto_masks_->setCurrentIndex(auto_masks_->findData(int(tracker->auto_masks)));
      density_->setCurrentIndex(density_->findData(int(tracker->dense.density)));
      if (!InspectorRefresh::preserve_pending_input(min_angle_->editor(), editor_)) {
        min_angle_->editor()->setValue(tracker->dense.min_angle);
      }
    }
    refreshing_ = false;
  }
  for (QWidget* control : {static_cast<QWidget*>(mode_), static_cast<QWidget*>(features_)}) control->setEnabled(ready);
  density_->setEnabled(ready);
  auto_masks_->setEnabled(ready);
  min_angle_->setEnabled(ready);
  if (tracker && tracker->lens.known) distortion_->setEnabled(false);
  const bool solver = core::camera_solver_available();
  const QString missing = QStringLiteral("Camera solving is not available in this build");
  solve_->setEnabled(ready && solver && tracker->frames && editor_.tracking.available());
  solve_->setToolTip(!solver ? missing : attribute_tooltip(solve_->objectName()));
  const auto* image = tracker ? editor_.session.document().raster.find_image(editor_.session.document().motion_tracking.footage(tracker_)) : nullptr;
  camera_->setEnabled(ready && solver && editor_.tracking.available() && image && image->video &&
                      (tracker->points.empty() || image->digest == tracker->source.digest));
  camera_->setToolTip(!editor_.tracking.available() ? QString::fromStdString(editor_.tracking.unavailable_reason()) : !solver ?
      missing : attribute_tooltip(camera_->objectName()));
  const bool solved = tracker && tracker->solve && !tracker->solve->cameras.empty();
  cleanup_->setEnabled(ready && solved);
  delete_automatic_->setEnabled(ready && tracker && std::ranges::any_of(tracker->points, [](const core::PointTrackIntent& p) { return p.automatic; }));
  {
    const QSignalBlocker cloud_block(cloud_), residuals_block(residuals_), heat_block(heat_);
    cloud_->setChecked(editor_.tracking.show_point_cloud);
    residuals_->setChecked(editor_.tracking.show_residuals);
    heat_->setChecked(editor_.tracking.show_residual_heat);
  }
  errors_->setEnabled(tracker != nullptr);
  // Dense Point Cloud measures depth: only a camera-and-depth solve can feed it.
  const bool depth = tracker && tracker->solve && tracker->solve->outcome == core::CameraSolveOutcome::camera_and_depth;
  dense_->setEnabled(ready && depth && editor_.tracking.available());
  dense_->setToolTip(!editor_.tracking.available() ? QString::fromStdString(editor_.tracking.unavailable_reason())
                                                   : attribute_tooltip(dense_->objectName()));
  cloud_->setEnabled(tracker && tracker->solve && tracker->solve->diagnostics.landmarks > 0);
  const auto status = tracker ? editor_.tracking.solve_status(tracker_) : std::string{};
  outcome_->setText(status.empty() ? QStringLiteral("Not solved yet — Camera Track detects, tracks and solves the playback range")
                                   : QString::fromStdString(status));
  outcome_->setEnabled(!status.empty());
  scene_->refresh(tracker_id);
}
} // namespace vecto::ui::windows
