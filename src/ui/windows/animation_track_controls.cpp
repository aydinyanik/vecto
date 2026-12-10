#include "animation_track_controls.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

AnimationTrackControls::AnimationTrackControls(core::EditorServices& editor, std::function<void()> changed,
    std::function<void()> preview, std::function<void(QString)> failed, QWidget* parent)
  : QScrollArea(parent), editor_(editor), changed_(std::move(changed)),
      preview_(std::move(preview)), failed_(std::move(failed)) {
  setObjectName("animationTrackAttributes");
  setFrameShape(QFrame::NoFrame); setWidgetResizable(true);
  auto* content = new QWidget(this);
  auto* layout = new QVBoxLayout(content);
  layout->setContentsMargins(8, 8, 8, 8); layout->setSpacing(6);
  auto* modes = new QFormLayout;
  modes->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  for (std::size_t i = 0; i < modes_.size(); ++i) {
    auto* combo = modes_[i] = new QComboBox(content);
    combo->setObjectName(i == 0 ? "animation.track.before" : "animation.track.after");
    combo->setAccessibleName(i == 0 ? "Before" : "After");
    combo->addItems({"Hold", "Continue", "Repeat", "Offset Repeat", "Oscillate"});
    combo->setPlaceholderText(QStringLiteral("—")); initialize_property(combo, 0);
    combo->setToolTip(i == 0 ? "Playback before the first keyframe. Continue and Offset Repeat require numeric tracks."
        : "Playback after the last keyframe. Hold also lets an authored elastic tail settle.");
    bind_authored_key(editor_, {.animatable = false}, changed_, failed_, combo, content);
    modes->addRow(i == 0 ? "Before" : "After", combo);
    connect(combo, &QComboBox::currentIndexChanged, this, [this, i](int index) {
      if (refreshing_ || index < 0) return;
      core::AnimationTrackEdit edit;
      (i == 0 ? edit.before : edit.after) = static_cast<core::AnimationExtrapolation>(index);
      report(editor_.timeline.edit_animation_tracks(targets_, edit)); changed_(); refresh();
    });
  }
  layout->addLayout(modes);
  const std::array<QString, 5> labels{"Before Repetitions", "After Repetitions", "Start (frames)", "Duration (frames)", "Offset (frames)"};
  const std::array<const char*, 5> names{"before_repetitions", "after_repetitions", "start", "duration", "offset"};
  for (std::size_t i = 0; i < numbers_.size(); ++i) {
    const bool count = i < 2;
    auto* row = ui::make_numeric_field(labels[i], i == 3 ? 1 : 0, {
        .object_name=QStringLiteral("animation.track.") + names[i],
        .minimum=count ? 0 : i == 3 ? core::kAnimationKeyFrameGap : -1e9, .maximum=count ? 1000000 : i == 3 ? 2e9 : 1e9,
        .decimals=count ? 0 : 6, .step=1, .fine=count ? 1 : .1, .keyboard_tracking=false}, content);
    auto* field = numbers_[i] = row->editor();
    // The factory applies the range before six decimals; restore the sub-0.01 minimum.
    if (i == 3) field->setMinimum(core::kAnimationKeyFrameGap);
    field->setToolTip(count ? "Additional cycles on this side. 0 means unlimited. Used by Repeat, Offset Repeat, and Oscillate."
        : i == 2 ? "Move the first key to this scene frame, shifting all keys together."
        : i == 3 ? "Retime all keys between the first and last, preserving the curve shape."
        : "Shift every key by this many frames. This relative edit resets to zero after applying.");
    bind_authored_key(editor_, {.animatable = false}, changed_, failed_, field, row);
    field->setEditingCanceledCallback([this] { finish(true); });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { finish(false); });
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, i](double value) {
      if (refreshing_ || !gesture_.begin("Animation Track Attributes")) return;
      core::AnimationTrackEdit edit;
      if (i == 0) edit.before_repetitions = static_cast<std::uint32_t>(std::llround(value));
      else if (i == 1) edit.after_repetitions = static_cast<std::uint32_t>(std::llround(value));
      else if (i == 2) edit.start = value;
      else if (i == 3) edit.duration = value;
      else edit.offset = value;
      if (gesture_.check(editor_.timeline.edit_animation_tracks(targets_, edit, true))) preview_();
    });
    layout->addWidget(row);
  }
  layout->addStretch(); setWidget(content); refresh();
}

void AnimationTrackControls::refresh() {
  if (gesture_) return;
  refreshing_ = true;
  targets_ = editor_.timeline.timeline_selection().tracks;
  std::erase_if(targets_, [this](const core::Uuid& id) { return !editor_.session.document().find_container_animation_track(id); });
  std::vector<const core::AnimationTrack*> tracks;
  for (const auto& id : targets_) tracks.push_back(editor_.session.document().find_container_animation_track(id));
  const bool editable = !tracks.empty() && std::ranges::all_of(tracks, [this](const auto* track) {
    return core::animation_component_editable(editor_.session.document(), {track->owner, track->property});
  });
  widget()->setEnabled(editable);
  if (tracks.empty()) { refreshing_ = false; return; }
  for (std::size_t i = 0; i < modes_.size(); ++i) {
    const auto mode = [i](const auto* track) { return i == 0 ? track->settings.before : track->settings.after; };
    const auto first = mode(tracks.front());
    const bool mixed = std::ranges::any_of(tracks, [&](const auto* track) { return mode(track) != first; });
    modes_[i]->setCurrentIndex(mixed ? -1 : static_cast<int>(first));
    modes_[i]->setProperty("vectoMixed", mixed);
    modes_[i]->setAccessibleDescription(mixed ? "Multiple playback modes" : "");
    auto* model = qobject_cast<QStandardItemModel*>(modes_[i]->model());
    for (int m = 0; model && m < modes_[i]->count(); ++m)
      model->item(m)->setEnabled(std::ranges::all_of(tracks, [m](const auto* track) {
        return core::animation_extrapolation_supported(track->value_type, static_cast<core::AnimationExtrapolation>(m));
      }));
    numbers_[i]->setEnabled(std::ranges::any_of(tracks, [&](const auto* track) {
      return mode(track) == core::AnimationExtrapolation::repeat || mode(track) == core::AnimationExtrapolation::offset_repeat ||
          mode(track) == core::AnimationExtrapolation::oscillate;
    }));
  }
  for (std::size_t i = 0; i < numbers_.size(); ++i) {
    const auto value = [i](const auto* track) -> double {
      if (i == 0) return track->settings.before_repetitions;
      if (i == 1) return track->settings.after_repetitions;
      if (i == 4 || track->keys.empty()) return 0;
      return i == 2 ? track->keys.front().frame : track->keys.back().frame - track->keys.front().frame;
    };
    const double first = value(tracks.front());
    const bool mixed = std::ranges::any_of(tracks, [&](const auto* track) { return value(track) != first; });
    set_numeric_mixed(*numbers_[i], mixed, mixed ? std::nullopt : std::optional{first});
    if (i >= 2) numbers_[i]->setEnabled(std::ranges::all_of(tracks, [i](const auto* track) {
      return track->keys.size() >= (i == 3 ? 2u : 1u);
    }));
  }
  refreshing_ = false;
}

void AnimationTrackControls::report(const core::ActionResult& result) { if (!result.ok && failed_) failed_(QString::fromStdString(result.message)); }

void AnimationTrackControls::finish(bool cancel) { if (cancel) gesture_.cancel(); else gesture_.commit(); }

}  // namespace vecto::ui::windows
