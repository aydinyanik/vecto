#include "tracking_surface_row.hpp"
#include "attribute_tooltips.hpp"
#include "ui_icons.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include <QtCore/QScopedValueRollback>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
TrackingSurfaceRow::TrackingSurfaceRow(core::EditorServices& editor, std::function<void()> changed,
    std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("tracking.surface-row"));
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(3);
  auto* top = new QHBoxLayout; top->setContentsMargins(0, 0, 0, 0); top->setSpacing(6);
  model_ = new QComboBox(this); model_->setObjectName(QStringLiteral("tracking.surface.model"));
  model_->addItems({QStringLiteral("Translation"), QStringLiteral("Similarity"), QStringLiteral("Affine"), QStringLiteral("Perspective")});
  model_->setToolTip(attribute_tooltip(model_->objectName())); model_->setAccessibleName(QStringLiteral("Surface motion model"));
  top->addWidget(model_, 1);
  grid_ = new QToolButton(this); grid_->setObjectName(QStringLiteral("tracking.surface.grid"));
  set_icon_button(grid_, u"grid-2x2", attribute_tooltip(grid_->objectName()), {17, 17});
  grid_->setAccessibleName(QStringLiteral("Surface grid")); grid_->setCheckable(true); grid_->setFixedSize(26, 26);
  top->addWidget(grid_);
  layout->addLayout(top);
  auto* shapes = new QHBoxLayout; shapes->setContentsMargins(0, 0, 0, 0); shapes->setSpacing(6);
  const auto picker = [&](bool exclusion) {
    auto* field = new ObjectReferencePicker({[this, exclusion](std::optional<core::Uuid> shape) { from_shape(shape, exclusion); },
        [this](const core::Uuid& id) { return QString::fromStdString(std::string(editor_.session.displayed_document().name_of(id))); },
        {}, {}, {}}, this);
    field->setObjectName(exclusion ? QStringLiteral("tracking.surface.exclusion") : QStringLiteral("tracking.surface.region"));
    field->setToolTip(attribute_tooltip(field->objectName()));
    field->setClearWhenEmpty(true);
    shapes->addWidget(field, 1);
    return field;
  };
  region_ = picker(false); exclusion_ = picker(true);
  layout->addLayout(shapes);
  connect(model_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (refreshing_ || index < 0 || surfaces_.empty()) return;
    std::vector<core::TrackingCommands::SurfaceEdit> edits;
    for (const auto id : surfaces_) edits.push_back({id, std::nullopt, std::nullopt, static_cast<core::SurfaceMotionModel>(index)});
    report(editor_.tracking.edit_surfaces(tracker_, edits, "Set Surface Motion Model"));
  });
  connect(grid_, &QToolButton::toggled, this, [this](bool on) {
    if (refreshing_) return;
    editor_.tracking.surface_grid = on;
    if (changed_) changed_();
  });
  hide();
}
void TrackingSurfaceRow::report(const core::ActionResult& result) {
  if (!result.ok && failed_ && !result.message.empty()) failed_(QString::fromStdString(result.message));
  refresh(tracker_, surfaces_);
  if (changed_) changed_();
}
void TrackingSurfaceRow::from_shape(std::optional<core::Uuid> shape, bool exclusion) {
  if (refreshing_ || surfaces_.empty()) return;
  if (shape) { report(editor_.tracking.surface_region_from_shape(tracker_, surfaces_, *shape, exclusion)); return; }
  // Clear: the default region, or no exclusion.
  std::vector<core::TrackingCommands::SurfaceEdit> edits;
  for (const auto id : surfaces_) {
    core::TrackingCommands::SurfaceEdit edit{id, std::nullopt, std::nullopt, std::nullopt};
    (exclusion ? edit.exclusion : edit.region) = exclusion ? std::vector<core::Point>{} : core::default_surface_region();
    edits.push_back(std::move(edit));
  }
  report(editor_.tracking.edit_surfaces(tracker_, edits, exclusion ? "Clear Exclusion" : "Reset Tracking Region"));
}
void TrackingSurfaceRow::refresh(core::Uuid tracker, const std::vector<core::Uuid>& tracks) {
  const QScopedValueRollback guard(refreshing_, true);
  tracker_ = tracker;
  const auto* intent = editor_.session.document().motion_tracking.find(tracker);
  std::vector<core::Uuid> surfaces;
  std::vector<const core::PointTrackIntent*> records;
  for (const auto id : tracks)
    if (const auto* point = intent ? intent->points.find(id) : nullptr; point && point->is_surface()) { surfaces.push_back(id); records.push_back(point); }
  surfaces_ = std::move(surfaces);
  setVisible(!surfaces_.empty());
  if (surfaces_.empty()) return;
  const auto& first = *records.front()->surface;
  bool mixed_model{}, custom_region{}, any_exclusion{}, locked{true};
  for (const auto* record : records) {
    mixed_model |= record->surface->model != first.model;
    custom_region |= record->surface->region != core::default_surface_region();
    any_exclusion |= !record->surface->exclusion.empty();
    locked = locked && record->locked;
  }
  const QSignalBlocker model_block(model_), grid_block(grid_);
  model_->setCurrentIndex(mixed_model ? -1 : static_cast<int>(first.model));
  grid_->setChecked(editor_.tracking.surface_grid);
  region_->setLabels(QStringLiteral("Tracking Region"), custom_region ? QStringLiteral("Custom region") : QStringLiteral("Default region"),
      QStringLiteral("Pick a shape whose outline becomes the tracking region, or drop it here"),
      QStringLiteral("Reset the region to the corner quad plus a margin"));
  exclusion_->setLabels(QStringLiteral("Exclusion"), any_exclusion ? QStringLiteral("Custom exclusion") : QStringLiteral("No exclusion"),
      QStringLiteral("Pick a shape whose outline is cut out of the region (reflections, moving parts), or drop it here"),
      QStringLiteral("Remove the exclusion"));
  for (QWidget* widget : {static_cast<QWidget*>(model_), static_cast<QWidget*>(region_), static_cast<QWidget*>(exclusion_)})
    widget->setEnabled(!locked);
}
} // namespace vecto::ui::windows
