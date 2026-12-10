#include "sound_beat_map_controls.hpp"
#include "vecto/core/field_commands.hpp"

namespace vecto::ui::windows {

SoundBeatMapControls::SoundBeatMapControls(core::EditorServices& editor, std::function<void()> changed,
    std::function<void()> preview, std::function<void(QString)> failed,
    std::function<void()> selected, QWidget* parent)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)),
      failed_(std::move(failed)), selected_(std::move(selected)) {
  setObjectName("SoundBeatMapControls");
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0);
  auto* create = new QHBoxLayout; layout->addLayout(create);
  from_bpm_ = button(create, "From BPM", "SoundMapFromBpm", [this] { apply({.operation=core::SoundBeatMapOperation::from_bpm}); });
  from_estimate_ = button(create, "From Detected Grid", "SoundMapFromEstimate", [this] {
    if (data_) apply({.operation=core::SoundBeatMapOperation::replace, .times=data_->beat_analysis.beats, .source_time=true, .reset_phase=true});
  });
  auto* navigation = new QHBoxLayout; layout->addLayout(navigation);
  previous_ = button(navigation, "‹", "SoundMapPrevious", [this] { if (index_) select(index_ - 1); });
  label_ = new QLabel; label_->setObjectName("SoundMapSelection"); navigation->addWidget(label_, 1);
  next_ = button(navigation, "›", "SoundMapNext", [this] { select(index_ + 1); });
  add_ = button(navigation, "+", "SoundMapAdd", [this] {
    const auto result = editor_.fields.edit_sound_beat_map({.operation=core::SoundBeatMapOperation::insert, .index=index_ + 1, .interpolate=true});
    if (result.ok) { ++index_; changed_(); } else failed_(QString::fromStdString(result.message));
  });
  remove_ = button(navigation, "−", "SoundMapRemove", [this] { apply({.operation=core::SoundBeatMapOperation::remove, .index=index_}); });
  previous_->setAccessibleName(QStringLiteral("Previous beat marker"));
  next_->setAccessibleName(QStringLiteral("Next beat marker"));
  add_->setAccessibleName(QStringLiteral("Insert beat marker"));
  remove_->setAccessibleName(QStringLiteral("Remove beat marker"));
  previous_->setToolTip("Previous beat marker"); next_->setToolTip("Next beat marker");
  add_->setToolTip("Insert a quarter-note marker after the selection; later beat ordinals shift");
  remove_->setToolTip("Remove the selected marker; remove its animation track first if keyed");
  number_ = ui::make_numeric_field("Marker Time", 0, {.accessible_name="Beat marker scene time",
      .minimum=-core::kSoundBeatTimeLimit, .maximum=core::kSoundBeatTimeLimit, .decimals=6, .step=.01,
      .keyboard_tracking=false, .suffix=" s"}, this);
  number_->setObjectName("SoundMapMarkerTime"); layout->addWidget(number_);
  auto* field = number_->editor();
  field->setToolTip("Absolute scene seconds. Reset evenly spaces this marker between its neighbors; endpoints extrapolate.");
  field->setEditingCanceledCallback([this] { finish(true); });
  field->setResetCallback([this] { if (active()) finish(true); apply({.index=index_, .interpolate=true}); });
  connect(field, &QDoubleSpinBox::valueChanged, this, [this](double value) { stream(value); });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { finish(false); });
  key_ = component_key(editor_, "Beat marker time", [this] { return addresses(); }, changed_, failed_, number_, field);
  number_->setLeadingWidget(key_);
}

void SoundBeatMapControls::refresh(const std::vector<core::Uuid>& owners, std::shared_ptr<const core::SoundAudioData> data) {
  if (owners_ != owners || document_ != editor_.session.document().id()) { owners_ = owners; document_ = editor_.session.document().id(); index_ = 0; }
  data_ = std::move(data);
  const auto* sound = owners.empty() ? nullptr : editor_.session.displayed_document().find_sound(owners.front());
  const auto count = sound ? sound->sound_beats.size() : 0;
  if (count) index_ = std::min(index_, count - 1); else index_ = 0;
  bool compatible = count >= 2, editable = !owners.empty(), all_mapped = !owners.empty();
  double low = -core::kSoundBeatTimeLimit, high = core::kSoundBeatTimeLimit;
  bool mixed{};
  for (const auto& owner : owners) {
    const auto* other = editor_.session.displayed_document().find_sound(owner);
    all_mapped &= other && other->sound.timing == core::SoundRhythmTiming::beat_map;
    editable &= !editor_.session.document().effective_lock(owner, core::LockScope::full_branch) &&
        !editor_.session.document().effective_lock(owner, core::LockScope::hierarchy);
    if (!other || other->sound_beats.size() != count || count < 2) { compatible = false; continue; }
    mixed |= other->sound_beats[index_].time != sound->sound_beats[index_].time;
    if (index_) low = std::max(low, other->sound_beats[index_ - 1].time + core::kSoundBeatGap);
    if (index_ + 1 < count) high = std::min(high, other->sound_beats[index_ + 1].time - core::kSoundBeatGap);
  }
  editable &= active() || !editor_.session.transaction_active(); compatible &= low <= high;
  from_bpm_->setEnabled(editable && all_mapped && !active());
  from_estimate_->setEnabled(editable && all_mapped && !active() && data_ && data_->beat_analysis.beats.size() >= 2 && data_->beat_analysis.beats.size() <= core::kSoundBeatLimit);
  const auto initialization_tip = all_mapped ? QString{} : QStringLiteral("Choose Beat Map timing for all selected Sounds before initializing their maps.");
  from_bpm_->setToolTip(initialization_tip); from_estimate_->setToolTip(initialization_tip);
  previous_->setEnabled(compatible && index_ && !active()); next_->setEnabled(compatible && index_ + 1 < count && !active());
  add_->setEnabled(editable && compatible && !active() && count < core::kSoundBeatLimit);
  remove_->setEnabled(editable && compatible && !active() && count > 2);
  number_->setEnabled(editable && compatible);
  label_->setText(!count ? "Initialize a beat map" : compatible ? QString("Beat %1 / %2").arg(index_ + 1).arg(count) : "Incompatible marker selection");
  if (compatible && !active()) {
    auto* field = number_->editor(); const QSignalBlocker blocker(field);
    const auto& points = sound->sound_beats;
    const double reset = index_ == 0 ? points[1].time - (count > 2 ? points[2].time - points[1].time : points[1].time - points[0].time) :
        index_ + 1 == count ? points[index_ - 1].time + (count > 2 ? points[index_ - 1].time - points[index_ - 2].time : points.back().time - points[index_ - 1].time) :
        (points[index_ - 1].time + points[index_ + 1].time) * .5;
    field->setRange(low, high); field->setDefaultValue(std::clamp(reset, low, high));
    field->setProperty("vectoMixed", mixed); field->setSpecialValueText(mixed ? QStringLiteral("—") : QString{});
    field->setValue(mixed ? low : points[index_].time);
  }
  key_->refresh();
}

std::vector<core::AnimationPropertyAddress> SoundBeatMapControls::addresses() const {
  std::vector<core::AnimationPropertyAddress> result;
  std::optional<std::size_t> size;
  for (const auto& owner : owners_) {
    const core::SoundObjectIntent* sound = editor_.session.document().find_sound(owner);
    if (!sound) sound = editor_.session.document().find_field(owner);
    if (!sound || index_ >= sound->sound_beats.size() || (size && *size != sound->sound_beats.size())) return {};
    size = sound->sound_beats.size(); result.push_back({owner, core::sound_beat_property(sound->sound_beats[index_].id)});
  }
  return result;
}

std::size_t SoundBeatMapControls::index() const { return index_; }

bool SoundBeatMapControls::active() const { return static_cast<bool>(gesture_); }

void SoundBeatMapControls::select(std::size_t index) { if (active()) return; index_ = index; refresh(owners_, data_); selected_(); }

void SoundBeatMapControls::stream(double time, bool field_edit) {
  if (!number_->isEnabled()) return;
  if (!gesture_.begin("Edit Sound Beat Marker") ||
      !gesture_.check(editor_.fields.edit_sound_beat_map({.operation=core::SoundBeatMapOperation::move, .index=index_,
          .time=std::clamp(time, number_->editor()->minimum(), number_->editor()->maximum())}))) return;
  if (!field_edit && !owners_.empty()) {
    const QSignalBlocker blocker(number_->editor());
    number_->editor()->setProperty("vectoMixed", false); number_->editor()->setSpecialValueText({});
    number_->editor()->setValue(editor_.session.displayed_document().find_sound(owners_.front())->sound_beats[index_].time);
  }
  key_->refresh(); selected_(); preview_();
}

void SoundBeatMapControls::finish(bool cancel) { if (cancel) gesture_.cancel(); else gesture_.commit(); }

QPushButton* SoundBeatMapControls::button(QHBoxLayout* row, const QString& text, const char* name, std::function<void()> action) {
  auto* button = new QPushButton(text); button->setObjectName(name); row->addWidget(button);
  connect(button, &QPushButton::clicked, this, [action = std::move(action)] { action(); }); return button;
}

void SoundBeatMapControls::apply(const core::SoundBeatMapEdit& edit) {
  const auto result = editor_.fields.edit_sound_beat_map(edit);
  if (result.ok) changed_(); else failed_(QString::fromStdString(result.message));
}

}  // namespace vecto::ui::windows
