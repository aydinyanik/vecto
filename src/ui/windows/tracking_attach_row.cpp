#include "tracking_attach_row.hpp"
#include "attribute_tooltips.hpp"
#include "component_animation_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "property_layout.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include <QtCore/QScopedValueRollback>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
TrackingAttachRow::TrackingAttachRow(core::EditorServices& editor, std::function<void()> changed,
    std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)),
      gesture_(editor, [this](QString message) { if (failed_) failed_(std::move(message)); },
          [this](const core::ActionResult& result) {
            if (!result.ok && failed_) failed_(QString::fromStdString(result.message));
            refresh(tracker_, tracks_); if (changed_) changed_();
          }) {
  setObjectName(QStringLiteral("tracking.attach"));
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(3);
  for (int axis = 0; axis < 2; ++axis) {
    const auto name = axis ? QStringLiteral("tracking.attach.y") : QStringLiteral("tracking.attach.x");
    const auto label = axis ? QStringLiteral("Attach Y") : QStringLiteral("Attach X");
    auto* row = ui::make_numeric_field(label, 0, {.object_name = name, .minimum = -core::kTrackingAttachLimit,
        .maximum = core::kTrackingAttachLimit, .decimals = 2, .step = 1, .keyboard_tracking = false, .suffix = QStringLiteral(" px")}, this);
    row->setToolTip(attribute_tooltip(name));
    auto* field = row->editor();
    keys_[std::size_t(axis)] = component_key(editor_, label, [this, axis] { return addresses(axis); }, changed_, failed_, row, field);
    row->setLeadingWidget(keys_[std::size_t(axis)]);
    fields_[std::size_t(axis)] = row;
    layout->addWidget(row);
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, axis](double value) {
      if (refreshing_ || tracks_.empty() || !gesture_.begin("Edit Attach Offset")) return;
      edit(axis, value);
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  }
  pair_property_rows(layout, fields_[0], fields_[1]);
}
std::vector<core::AnimationPropertyAddress> TrackingAttachRow::addresses(int axis) const {
  std::vector<core::AnimationPropertyAddress> result;
  result.reserve(tracks_.size());
  for (const auto id : tracks_) result.push_back({tracker_, core::tracking_attach_address(id, axis)});
  return result;
}
void TrackingAttachRow::edit(int axis, double value) {
  std::vector<core::TrackingCommands::AttachEdit> edits;
  edits.reserve(tracks_.size());
  for (const auto id : tracks_) edits.push_back({id, axis, value});
  gesture_.check(editor_.tracking.edit_attach(tracker_, edits));
}
void TrackingAttachRow::refresh(core::Uuid tracker, std::vector<core::Uuid> tracks) {
  const QScopedValueRollback guard(refreshing_, true);
  // An open scrub keeps the tracks it started on.
  if (!gesture_) { tracker_ = tracker; tracks_ = std::move(tracks); }
  const bool editable = !tracks_.empty();
  for (int axis = 0; axis < 2; ++axis) {
    auto* row = fields_[std::size_t(axis)];
    row->setEnabled(editable);
    if (editable && !gesture_) show_component_numeric_mixed(*row->editor(), editor_.session.displayed_document(), addresses(axis));
    else if (!editable) set_numeric_mixed(*row->editor(), false, 0);
    keys_[std::size_t(axis)]->refresh();
  }
}
} // namespace vecto::ui::windows
