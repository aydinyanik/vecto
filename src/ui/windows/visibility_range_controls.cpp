#include "visibility_range_controls.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

VisibilityRangeControls::VisibilityRangeControls(core::EditorServices& editor, std::function<void()> changed,
    std::function<void(QString)> failed, QWidget* parent)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName("visibilityRegionControls");
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0,4,0,0); layout->setSpacing(4);
  status_ = new QLabel(this); status_->setWordWrap(true); layout->addWidget(status_);
  const std::array<QString,3> names{"Start", "End", "Duration"};
  for (std::size_t i = 0; i < numbers_.size(); ++i) {
    auto* line = new QWidget(this); auto* row = new QHBoxLayout(line); row->setContentsMargins(0,0,0,0);
    if (i < 2) {
      auto* check = bounds_[i] = new MixedStateCheckBox({},line);
      check->setObjectName(QStringLiteral("visibilityRegion") + names[i] + "Enabled");
      check->setAccessibleName(names[i] + " boundary enabled"); check->setTristate(true);
      check->setToolTip("Disable this boundary to let the visible region continue without an endpoint.");
      bind_check_default(check, false);
      bind_authored_key(editor_, {.animatable=false}, changed_, failed_, check, line);
      connect(check, &QCheckBox::checkStateChanged, this, [this,i](Qt::CheckState state) {
        if (refreshing_ || state == Qt::PartiallyChecked) return;
        core::VisibilityRegionEdit edit;
        const auto preview = editor_.timeline.preview_timeline();
        if (i == 0) { edit.open_start = state == Qt::Unchecked; if (!edit.open_start) edit.start = preview.playback_start; }
        else { edit.open_end = state == Qt::Unchecked; if (!edit.open_end) edit.end = double(preview.playback_end)+1; }
        report(editor_.timeline.edit_visibility_region(targets_, frame_, edit)); changed_(); refresh();
      });
      row->addWidget(check);
    }
    auto* field_row = ui::make_numeric_field(names[i] + " (frames)", i == 2 ? 1 : 0, {
        .object_name=QStringLiteral("visibilityRegion") + names[i],
        .accessible_name="Visible region " + names[i].toLower(),
        .minimum=i == 2 ? core::kAnimationKeyFrameGap : -1e9, .maximum=i == 2 ? 2e9 : 1e9,
        .decimals=6, .step=1, .keyboard_tracking=false}, line);
    auto* field = numbers_[i] = field_row->editor();
    // The factory applies the range before six decimals; restore the sub-0.01 minimum.
    if (i == 2) field->setMinimum(core::kAnimationKeyFrameGap);
    field->setToolTip(i == 0 ? "First visible scene frame. This edits visibility keys only."
        : i == 1 ? "First hidden scene frame (exclusive end)."
        : "Visible duration in scene frames. Animation continues through hidden gaps.");
    bind_authored_key(editor_, {.animatable=false}, changed_, failed_, field, field_row);
    field->setEditingCanceledCallback([this] { finish(true); });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { finish(false); });
    connect(field, &QDoubleSpinBox::valueChanged, this, [this,i](double value) {
      if (refreshing_ || !gesture_.begin("Visibility Region")) return;
      core::VisibilityRegionEdit edit;
      if (i == 0) edit.start = value;
      else if (i == 1) edit.end = value;
      else edit.duration = value;
      if (gesture_.check(editor_.timeline.edit_visibility_region(targets_, frame_, edit, true))) changed_();
    });
    row->addWidget(field_row,1); layout->addWidget(line);
  }
  auto* actions = new QHBoxLayout;
  for (int i = 0; i < 3; ++i) {
    auto* button = actions_[static_cast<std::size_t>(i)] = new QPushButton(
        i == 0 ? "Show Range" : i == 1 ? "Hide Range" : "Close Gap", this);
    button->setObjectName(i == 0 ? "visibilityShowRange" : i == 1 ? "visibilityHideRange" : "visibilityCloseGap");
    button->setToolTip(i == 2 ? "Show the selected gap, joining its neighboring visible regions."
        : "Apply to the timeline preview range. Visibility outside the range is preserved.");
    connect(button, &QPushButton::clicked, this, [this,i] { range_action(i); }); actions->addWidget(button);
  }
  layout->addLayout(actions); refresh();
}

void VisibilityRangeControls::refresh() {
  if (gesture_) return;
  refreshing_ = true;
  targets_ = editor_.properties.animation_property_targets(core::kNodeVisibility);
  std::erase_if(targets_, [this](const auto& owner) { return !editor_.session.document().visibility_of(owner); });
  frame_ = editor_.timeline.visibility_region_frame();
  setVisible(!targets_.empty());
  const bool editable = !targets_.empty() && std::ranges::all_of(targets_, [this](const auto& owner) {
    return core::visibility_regions_editable(editor_.session.document(), owner);
  });
  std::vector<core::VisibilityRegion> regions;
  for (const auto& owner : targets_) regions.push_back(core::visibility_region_at(editor_.session.document(),owner,frame_));
  const bool visible = !regions.empty() && std::ranges::all_of(regions, [](const auto& region) { return region.visible; });
  const bool hidden = !regions.empty() && std::ranges::all_of(regions, [](const auto& region) { return !region.visible; });
  status_->setText(!editable ? "Enable visibility and use Hold tracks to edit regions."
      : visible ? "Visible region" : hidden ? "Hidden gap" : "Mixed visible / hidden regions");
  status_->setToolTip("Region at the playhead, or the strip selected in the Dope Sheet. Hatched strips are hidden by an ancestor.");
  for (std::size_t i = 0; i < numbers_.size(); ++i) {
    const auto value = [i](const auto& region) -> std::optional<double> {
      if (i == 0) return region.start;
      if (i == 1) return region.end;
      return region.start && region.end ? std::optional{*region.end-*region.start} : std::nullopt;
    };
    const auto first = regions.empty() ? std::nullopt : value(regions.front());
    const bool mixed = std::ranges::any_of(regions, [&](const auto& region) { return value(region) != first; });
    const bool finite = !regions.empty() && std::ranges::all_of(regions, [&](const auto& region) { return value(region).has_value(); });
    set_numeric_mixed(*numbers_[i], mixed || !first, first);
    numbers_[i]->setEnabled(editable && visible && finite);
    if (i < 2) {
      bounds_[i]->setEnabled(editable && visible);
      const bool mixed_bound = std::ranges::any_of(regions, [&](const auto& region) { return value(region).has_value() != first.has_value(); });
      bounds_[i]->setCheckState(mixed_bound ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
    }
  }
  actions_[0]->setEnabled(editable); actions_[1]->setEnabled(editable);
  actions_[2]->setEnabled(editable && hidden);
  refreshing_ = false;
}

void VisibilityRangeControls::report(const core::ActionResult& result) { if (!result.ok && failed_) failed_(QString::fromStdString(result.message)); }

void VisibilityRangeControls::finish(bool cancel) { if (cancel) gesture_.cancel(); else gesture_.commit(); }

void VisibilityRangeControls::range_action(int action) {
  if (action < 2) {
    const auto range = editor_.timeline.preview_timeline();
    report(editor_.timeline.set_visibility_range(targets_, range.playback_start, double(range.playback_end)+1,
        action == 0 ? core::Visibility::on : core::Visibility::off));
  } else {
    // One undo step; the gesture's finish notifies and refreshes.
    if (gesture_ || !gesture_.begin("Close Visibility Gap")) return;
    core::ActionResult result{true, {}};
    for (const auto& owner : targets_) {
      const auto gap = core::visibility_region_at(editor_.session.document(), owner, frame_);
      result = editor_.timeline.set_visibility_range({owner},gap.start,gap.end,core::Visibility::on,true);
      if (!result.ok) break;
    }
    if (gesture_.check(result)) gesture_.commit();
    return;
  }
  changed_(); refresh();
}

}  // namespace vecto::ui::windows
