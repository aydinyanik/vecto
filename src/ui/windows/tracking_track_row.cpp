#include "tracking_track_row.hpp"
#include "attribute_tooltips.hpp"
#include "component_animation_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include <QtCore/QScopedValueRollback>
#include <QtWidgets/QHBoxLayout>
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace vecto::ui::windows {
TrackingTrackRow::TrackingTrackRow(core::EditorServices& editor, std::function<void()> changed,
    std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)),
      gesture_(editor, [this](QString message) { if (failed_) failed_(std::move(message)); },
          [this](const core::ActionResult& result) {
            if (!result.ok && failed_) failed_(QString::fromStdString(result.message));
            refresh(tracker_, tracks_); if (changed_) changed_();
          }) {
  setObjectName(QStringLiteral("tracking.track-row"));
  auto* layout = new QHBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(8);
  enabled_ = new MixedStateCheckBox(QStringLiteral("Enabled"), this, true);
  enabled_->setObjectName(QStringLiteral("tracking.enabled"));
  enabled_->setToolTip(attribute_tooltip(enabled_->objectName()));
  // Keys (button, field menu) act on the unlocked tracks; a command that changed them names the
  // skipped locked ones in the status, as the checkbox does.
  enabled_key_ = component_key(editor_, QStringLiteral("Enabled"), [this] { return addresses(); }, [this] {
    std::size_t locked{};
    (void)addresses(&locked);
    if (locked && editor_.session.document().mutation_revision() != key_revision_) editor_.tracking.status(core::tracking_locked_text(locked));
    if (changed_) changed_();
  }, failed_, this, enabled_);
  enabled_key_->setBeforeCommand([this] { key_revision_ = editor_.session.document().mutation_revision(); });
  layout->addWidget(new ComponentKeyRow(enabled_, enabled_key_, this));
  bind_check_default(enabled_, true);
  connect(enabled_, &QCheckBox::clicked, this, [this](bool on) {
    if (refreshing_ || tracks_.empty()) return;
    const auto result = editor_.tracking.set_enabled(tracker_, tracks_, on);
    if (!result.ok && failed_) failed_(QString::fromStdString(result.message));
    refresh(tracker_, tracks_); if (changed_) changed_();
  });
  key_smooth_ = ui::make_numeric_field(QStringLiteral("Key Smooth"), 0, {.object_name = QStringLiteral("tracking.key-smooth"),
      .minimum = 0, .maximum = double(core::kTrackingKeySmoothMax), .decimals = 0, .step = 1, .keyboard_tracking = false,
      .suffix = QStringLiteral(" f")}, this);
  key_smooth_->setToolTip(attribute_tooltip(QStringLiteral("tracking.key-smooth")));
  layout->addWidget(key_smooth_, 1);
  auto* field = key_smooth_->editor();
  connect(field, &QDoubleSpinBox::valueChanged, this, [this](double value) {
    if (refreshing_ || tracks_.empty() || !gesture_.begin("Set Key Smooth")) return;
    gesture_.check(editor_.tracking.set_key_smooth(tracker_, tracks_, int(std::lround(value))));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
}
std::vector<core::AnimationPropertyAddress> TrackingTrackRow::addresses(std::size_t* locked) const {
  std::vector<core::AnimationPropertyAddress> result, skipped;
  result.reserve(tracks_.size());
  const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
  for (const auto id : tracks_) {
    const auto* point = tracker ? tracker->points.find(id) : nullptr;
    (point && point->locked ? skipped : result).push_back({tracker_, core::tracking_enabled_address(id)});
  }
  if (locked) *locked = skipped.size();
  return result.empty() ? skipped : result;
}
void TrackingTrackRow::refresh(core::Uuid tracker, std::vector<core::Uuid> tracks) {
  const QScopedValueRollback guard(refreshing_, true);
  // An open scrub keeps the tracks it started on.
  if (!gesture_) { tracker_ = tracker; tracks_ = std::move(tracks); }
  const bool editable = !tracks_.empty();
  enabled_->setEnabled(editable); key_smooth_->setEnabled(editable);
  // Enabled shows the value sampled at the playhead; Key Smooth is not animated.
  const auto* sampled = editor_.session.displayed_document().motion_tracking.find(tracker_);
  const auto* authored = editor_.session.document().motion_tracking.find(tracker_);
  int on{}, off{};
  std::optional<int> smooth; bool smooth_mixed{};
  // One walk over each tracker's records (a lookup per selected track would scan them).
  const std::unordered_set<core::Uuid> wanted(tracks_.begin(), tracks_.end());
  if (sampled) for (const auto& point : sampled->points) if (wanted.contains(point.id)) (point.enabled ? on : off) += 1;
  if (authored) for (const auto& point : authored->points) {
    if (!wanted.contains(point.id)) continue;
    if (smooth && *smooth != point.key_smooth) smooth_mixed = true;
    smooth = point.key_smooth;
  }
  enabled_->setCheckState(on && off ? Qt::PartiallyChecked : off ? Qt::Unchecked : Qt::Checked);
  if (!gesture_) set_numeric_mixed(*key_smooth_->editor(), smooth_mixed, smooth ? std::optional<double>(*smooth) : std::optional<double>(0.));
  enabled_key_->refresh();
}
} // namespace vecto::ui::windows
