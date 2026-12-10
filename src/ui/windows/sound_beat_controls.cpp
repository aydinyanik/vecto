#include "sound_beat_controls.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

SoundBeatControls::SoundBeatControls(core::EditorServices& editor, std::function<void()> changed,
    std::function<void(QString)> failed, std::function<void()> load,
    std::function<void()> update, std::function<void()> cancel, QWidget* parent, std::function<void()> preview)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName("SoundBeatControls");
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0);
  info_ = new QLabel; info_->setWordWrap(true); info_->setTextFormat(Qt::PlainText);
  info_->setObjectName("SoundBeatEstimate"); layout->addWidget(info_);
  auto* source = new QHBoxLayout; layout->addLayout(source);
  load_ = button(source, "Load WAV", "SoundBeatLoad", std::move(load));
  update_ = button(source, "Update", "SoundBeatUpdate", std::move(update));
  cancel_ = button(source, "Cancel", "SoundBeatCancel", std::move(cancel));
  use_ = button(source, "Use Suggestion", "SoundBeatUse", [this] {
    if (estimate_ && estimate_->beat_analysis.bpm > 0)
      apply({estimate_->beat_analysis.bpm, 1.0, estimate_->beat_analysis.first_beat_seconds, true});
  });
  use_->setToolTip("Use the estimated BPM and first beat. Listen and correct bar 1: the detector cannot determine the musical downbeat reliably.");
  auto* corrections = new QHBoxLayout; layout->addLayout(corrections);
  half_ = button(corrections, "½ BPM", "SoundBeatHalf", [this] { apply({{}, 0.5}); });
  half_->setAccessibleName(QStringLiteral("Halve sound tempo (BPM)"));
  double_ = button(corrections, "2× BPM", "SoundBeatDouble", [this] { apply({{}, 2.0}); });
  double_->setAccessibleName(QStringLiteral("Double sound tempo (BPM)"));
  tap_ = button(corrections, "Tap", "SoundBeatTap", [this] { tap(); });
  tap_->setToolTip("Tap quarter-note beats at least three times. A pause of more than 2.5 seconds starts a new tap sequence.");
  here_ = button(corrections, "Bar 1 Here", "SoundBeatHere", [this] {
    apply({{}, 1.0, editor_.timeline.current_frame() / editor_.timeline.active_timeline().fps, false});
  });
  here_->setToolTip("Align bar 1 to the current timeline playhead, preserving each selected Sound's tempo.");
  plot_ = new SoundAudioPlot; plot_->setObjectName("SoundBeatWaveform");
  plot_->setBeatView([this](double seconds) { apply({{}, 1.0, seconds, true}); }); layout->addWidget(plot_);
  map_ = new SoundBeatMapControls(editor_, changed_, preview ? std::move(preview) : changed_, failed_,
      [this] { refresh(owners_, busy_, source_status_); }, this);
  layout->addWidget(map_);
  plot_->setMarkerEditing([this](std::size_t index) { map_->select(index); },
      [this](double scene_time) { map_->stream(scene_time, false); }, [this](bool cancel) { map_->finish(cancel); });
  plot_key_ = component_key(editor_, "Beat marker time", [this] { return mapped_ ? map_->addresses() : std::vector<core::AnimationPropertyAddress>{}; },
      changed_, failed_, this, plot_);
  clock_.start();
}

void SoundBeatControls::refresh(const std::vector<core::Uuid>& owners, bool busy, const QString& source_status) {
  busy_ = busy; source_status_ = source_status;
  if (document_ != editor_.session.document().id() || owners_ != owners) {
    document_ = editor_.session.document().id(); owners_ = owners; taps_.clear();
  }
  const auto* sound = owners.empty() ? nullptr : editor_.session.displayed_document().find_sound(owners.front());
  const auto data = sound ? editor_.frame.sound_audio(sound->sound_audio.source) : nullptr;
  const bool common_source = sound && std::ranges::all_of(owners, [&](const auto& id) {
    return editor_.session.displayed_document().find_sound(id)->sound_audio.source == sound->sound_audio.source;
  });
  const bool editable = sound && !editor_.session.transaction_active() && std::ranges::none_of(owners, [&](const auto& id) {
    return editor_.session.document().effective_lock(id, core::LockScope::full_branch);
  });
  estimate_ = common_source ? data : nullptr;
  const bool mapped = std::ranges::any_of(owners, [&](const auto& id) { return editor_.session.displayed_document().find_sound(id)->sound.timing == core::SoundRhythmTiming::beat_map; });
  mapped_ = mapped;
  const bool constant = std::ranges::any_of(owners, [&](const auto& id) { return editor_.session.displayed_document().find_sound(id)->sound.timing == core::SoundRhythmTiming::bpm; });
  map_->setVisible(mapped); map_->refresh(owners, estimate_);
  const core::SoundBeatAnalysis empty;
  const auto& estimate = estimate_ ? estimate_->beat_analysis : empty;
  QString text = "Beat analysis · load a WAV or use manual BPM / Tap";
  if (busy) text = "Analyzing WAV beats in background…";
  else if (!common_source && sound) text = "Mixed WAV sources · tempo corrections still apply to every selected Sound";
  else if (estimate.bpm > 0) text = QString("%1 BPM · %2% confidence · first beat %3 s\nSuggestion only — confirm bar 1 by ear")
      .arg(estimate.bpm, 0, 'f', 2).arg(int(std::lround(100 * estimate.confidence))).arg(estimate.first_beat_seconds, 0, 'f', 3);
  else if (data) text = "No reliable constant beat found · try Tap or manual BPM (silence, short clips and irregular timing may not analyze)";
  else if (sound && !sound->sound_audio.source.locator.empty()) text = source_status;
  info_->setText(text); load_->setEnabled(editable && !busy);
  update_->setVisible(sound && !sound->sound_audio.source.locator.empty() && common_source && !busy);
  update_->setEnabled(editable); cancel_->setVisible(busy);
  use_->setVisible(!busy && constant); use_->setEnabled(editable && !mapped && estimate.bpm > 0);
  for (auto* control : {half_, double_, tap_, here_}) control->setEnabled(editable);
  for (auto* control : {half_, double_, tap_}) { control->setVisible(constant); control->setEnabled(editable && !mapped); }
  if (mapped && !constant) info_->setText("Beat Map · local tempo follows marker spacing; phase stays continuous. Select or drag a marker to correct its scene time.");
  plot_->setVisible(bool(data) && common_source); plot_->setEnabled(editable || map_->active());
  plot_->refresh(data, sound ? sound->sound_audio : core::SoundAudioIntent{},
      editor_.timeline.current_frame() / editor_.timeline.active_timeline().fps,
      sound ? std::optional{sound->sound} : std::nullopt, sound ? std::span<const core::SoundBeatMarker>{sound->sound_beats} : std::span<const core::SoundBeatMarker>{});
  plot_->setMarkerSelection(map_->index()); plot_key_->refresh();
}

QPushButton* SoundBeatControls::button(QHBoxLayout* row, const QString& text, const char* name, std::function<void()> action) {
  auto* control = new QPushButton(text); control->setObjectName(name); row->addWidget(control);
  connect(control, &QPushButton::clicked, this, [action = std::move(action)] { action(); }); return control;
}

void SoundBeatControls::apply(const core::SoundBeatGridEdit& edit) {
  const auto result = editor_.fields.edit_sound_beat_grid(edit);
  if (result.ok) changed_(); else failed_(QString::fromStdString(result.message));
}

void SoundBeatControls::tap() {
  const double seconds = clock_.nsecsElapsed() * 1e-9;
  if (!taps_.empty() && seconds - taps_.back() > 2.5) taps_.clear();
  taps_.push_back(seconds); if (taps_.size() > 8) taps_.erase(taps_.begin());
  if (const auto bpm = core::sound_tap_tempo(taps_)) apply({*bpm});
  else info_->setText(QString("Tap quarter notes · %1 / 3 taps").arg(taps_.size()));
}

}  // namespace vecto::ui::windows
