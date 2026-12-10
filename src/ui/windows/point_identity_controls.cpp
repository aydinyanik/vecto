#include "point_identity_controls.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/path_commands.hpp"

namespace vecto::ui::windows {

PointIdentityControls::PointIdentityControls(core::EditorServices& editor, std::function<void()> changed,
    std::function<void()> preview, std::function<void(QString)> failed,
    QWidget* parent)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)),
      preview_(std::move(preview)), failed_(std::move(failed)) {
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(4, 4, 4, 4);
  picker_ = new QComboBox(this);
  picker_->setObjectName(QStringLiteral("PointIdentityPicker"));
  picker_->setAccessibleName(QStringLiteral("Source points"));
  layout->addWidget(picker_);
  id_ = new ui::NumericField(QStringLiteral("Point ID"), 1.0, this);
  auto* spin = id_->editor();
  spin->setObjectName(QStringLiteral("PointIdentityValue"));
  spin->setRange(0, std::numeric_limits<std::uint32_t>::max());
  spin->setDecimals(0); spin->setSingleStep(1); spin->setScrubStep(1);
  spin->setScrubModifierSteps(1, 10);
  spin->setToolTip(QStringLiteral("Source-local correspondence ID. Must be unique; structural, not animated."));
  bind_authored_key(editor_, {.animatable = false, .property = "point.id"},
                    changed_, failed_, spin, this);
  layout->addWidget(id_);
  connect(picker_, &QComboBox::currentIndexChanged, this, [this] { select_point(); });
  connect(spin, &QDoubleSpinBox::valueChanged, this, [this](double value) { edit(value); });
  connect(spin, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  spin->setEditingCanceledCallback([this] { gesture_.cancel(); });
  hide();
}

void PointIdentityControls::refresh(bool node_tool_active) {
  const auto primary = editor_.session.inspected_selection().primary;
  const auto& selected = editor_.session.primary_path_component();
  if (!node_tool_active || !primary || !selected || selected->owner != *primary) {
    hide(); return;
  }
  if (gesture_) return;
  const auto& document = editor_.session.document();
  const auto generation = primary && document.find_point_generator(*primary)
      ? editor_.frame.scene().generation : 0;
  const QSignalBlocker blocker(picker_);
  if (primary != cached_primary_ || revision_ != document.mutation_revision() ||
      generation_ != generation) {
    const bool same_primary = primary == cached_primary_;
    cached_primary_ = primary; revision_ = document.mutation_revision(); generation_ = generation;
    std::vector<Row> rows;
    if (primary) {
      if (const auto* cloud = document.find_point_cloud(*primary)) {
        for (const auto& point : cloud->points)
          if (point.point_id) rows.push_back({point.id, *point.point_id, point.position});
      } else if (document.find_point_generator(*primary)) {
        const auto& sources = editor_.frame.scene().point_sources;
        if (const auto found = sources.find(*primary); found != sources.end())
          for (const auto& point : found->second->points)
            if (point.point_id) rows.push_back({{}, *point.point_id, point.position});
      } else if (const auto* path = document.find_path(*primary)) {
        for (const auto& contour : path->contours)
          for (const auto& point : contour.anchors)
            if (point.point_id) rows.push_back({point.id, *point.point_id, point.position});
      } else if (const auto* primitive = document.find_primitive(*primary)) {
        for (const auto& point : core::primitive_semantic_points(*primitive))
          rows.push_back({{}, point.point_id, point.position});
      }
    }
    // Unrelated edits bump the revision; keep the picker when its rows match.
    if (!same_primary || rows != rows_) {
      const auto previous = picker_->currentData().toString();
      picker_->clear(); rows_ = std::move(rows);
      for (const auto& row : rows_)
        picker_->addItem(QStringLiteral("ID %1 · (%2, %3)").arg(row.id)
            .arg(row.position.x, 0, 'g', 6).arg(row.position.y, 0, 'g', 6),
            QString::fromStdString(row.uuid.text().empty() ? std::to_string(row.id) : row.uuid.text()));
      const int previous_index = picker_->findData(previous);
      if (previous_index >= 0) picker_->setCurrentIndex(previous_index);
    }
  }
  const int index = picker_->findData(QString::fromStdString(selected->anchor.text()));
  setVisible(index >= 0);
  if (index >= 0) { picker_->setCurrentIndex(index); select_point(); }
}

void PointIdentityControls::select_point() {
  const int index = picker_->currentIndex();
  if (index < 0 || static_cast<std::size_t>(index) >= rows_.size()) return;
  const auto& row = rows_[index];
  const QSignalBlocker blocker(id_->editor());
  id_->editor()->setValue(row.id);
  id_->setEnabled(!row.uuid.text().empty() && std::ranges::any_of(
      editor_.session.inspected_selection().ordered, [&](const core::Uuid& owner) {
        return !editor_.session.document().effective_lock(owner, core::LockScope::transform) &&
            (editor_.session.document().find_point_cloud(owner) || editor_.session.document().find_path(owner));
      }));
}

void PointIdentityControls::edit(double value) {
  const int index = picker_->currentIndex();
  if (index < 0 || static_cast<std::size_t>(index) >= rows_.size()) return;
  if (!gesture_) {
    targets_.clear();
    const auto point_id = rows_[index].id;
    for (const auto& owner : editor_.session.inspected_selection().ordered) {
      if (editor_.session.document().effective_lock(owner, core::LockScope::transform)) continue;
      if (const auto* cloud = editor_.session.document().find_point_cloud(owner)) {
        for (const auto& point : cloud->points)
          if (point.point_id == point_id) targets_.push_back({owner, point.id});
      } else if (const auto* path = editor_.session.document().find_path(owner)) {
        for (const auto& contour : path->contours)
          for (const auto& point : contour.anchors)
            if (point.point_id == point_id) targets_.push_back({owner, point.id});
      }
    }
    if (targets_.empty()) return;
    if (!gesture_.begin("Change Point ID")) return;
  }
  for (const auto& [owner, point] : targets_)
    if (!gesture_.check(editor_.paths.stream_point_id(owner, point, static_cast<std::uint32_t>(value)))) return;
  preview_();
}

}  // namespace vecto::ui::windows
