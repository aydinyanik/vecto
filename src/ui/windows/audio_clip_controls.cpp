#include "audio_clip_controls.hpp"
#include "vecto/core/property_commands.hpp"
#include "mixed_value_widgets.hpp"

namespace vecto::ui::windows {

AudioClipControls::AudioClipControls(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
                  std::function<void(QString)> error)
  : editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)), error_(std::move(error)) {
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0,0,0,0);
  const auto& spec = *core::find_property_definition("clip.gain");
  auto* gain = ui::make_numeric_field("Audio Gain", 1, {.object_name="clip.gain", .minimum=spec.minimum,
      .maximum=spec.maximum, .decimals=spec.decimals, .step=spec.step, .scrub=.01}, this);
  gain_ = gain->editor();
  mute_ = new MixedStateCheckBox("Mute", this, false); mute_->setObjectName("clip.mute");
  (void)bindings_.leading(editor_, gain_, {.animatable=true,.property="clip.gain"}, changed_, error_, this);
  (void)bindings_.leading(editor_, mute_, {.animatable=true,.property="clip.mute"}, changed_, error_, this);
  connect(gain_, &QDoubleSpinBox::valueChanged, this, [this](double value) { submit("clip.gain", value, false); });
  connect(gain_, &QDoubleSpinBox::editingFinished, this, [this] { finish(); });
  gain_->setEditingCanceledCallback([this] { gesture_.cancel(); });
  connect(mute_, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state) {
    if (state != Qt::PartiallyChecked) submit("clip.mute", state == Qt::Checked, true);
  });
  layout->addWidget(gain); layout->addWidget(mute_);
}

void AudioClipControls::refresh() {
  if (gesture_ && editor_.session.transaction_active()) return;
  gesture_.release();
  refreshing_=true;
  constexpr std::array<std::string_view,1> prefixes{"clip."};
  const auto properties=editor_.properties.common_properties({},prefixes);
  const auto gain=std::ranges::find(properties,std::string("clip.gain"),&core::PropertyDescriptor::id);
  const auto mute=std::ranges::find(properties,std::string("clip.mute"),&core::PropertyDescriptor::id);
  setVisible(gain!=properties.end());
  if (gain!=properties.end()) set_numeric_mixed(*gain_,gain->mixed,
      gain->common_value ? std::optional{std::get<double>(*gain->common_value)} : std::nullopt);
  if (mute!=properties.end()) {
    const QSignalBlocker blocker(mute_);
    mute_->setCheckState(mute->mixed || !mute->common_value ? Qt::PartiallyChecked :
        std::get<bool>(*mute->common_value) ? Qt::Checked : Qt::Unchecked);
  }
  bindings_.refresh(); refreshing_=false;
}

void AudioClipControls::submit(std::string property, core::PropertyValue value, bool commit) {
  if (refreshing_ || (!gesture_ && editor_.session.transaction_active()) || !gesture_.begin("Edit Clip Audio") ||
      !gesture_.check(editor_.properties.stream_properties({{std::move(property),std::move(value)}}))) return;
  if (commit) finish(); else { refresh(); preview_(); }
}

void AudioClipControls::finish() { if (gesture_) gesture_.commit(); }

}  // namespace vecto::ui::windows
