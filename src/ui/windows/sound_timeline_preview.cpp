#include "sound_timeline_preview.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

SoundTimelinePreview::SoundTimelinePreview(core::EditorServices& editor, QWidget* parent)
  : QWidget(parent), editor_(editor), document_(editor.session.document().id()), board_(editor.session.active_artboard_id()), audition_(editor) {
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(3);
  toggle_ = new QCheckBox("Preview timeline audio"); toggle_->setObjectName("SoundPreviewAudio");
  toggle_->setToolTip("Hear the original WAV during timeline playback, with short previews when scrubbing. Uses Audio Offset and Loop; band/gain/F-curve affect motion only. This toggle is not saved or keyed.");
  status_ = new QLabel; status_->setWordWrap(true); status_->setTextFormat(Qt::PlainText);
  status_->setObjectName("SoundPreviewStatus"); status_->hide();
  layout->addWidget(toggle_); layout->addWidget(status_);
  connect(toggle_, &QCheckBox::toggled, this, [this](bool checked) {
    if (!checked) { output_.stop(); status_->hide(); }
    else synchronize();
  });
  connect(&timer_, &QTimer::timeout, this, [this] { synchronize(); }); timer_.start(20);
}

void SoundTimelinePreview::refresh(std::span<const core::Uuid> selected) {
  check_context();
  for (const auto& owner : selected) {
    const auto* value = editor_.session.displayed_document().find_sound(owner);
    if (value && !value->sound_audio.source.locator.empty()) {
      owner_ = owner; break;
    }
  }
  if (!has_source()) toggle_->setChecked(false);
  toggle_->setEnabled(has_source());
  synchronize();
}

bool SoundTimelinePreview::has_source() const {
  const auto* value = owner_ ? editor_.session.displayed_document().find_sound(*owner_) : nullptr;
  return value && !value->sound_audio.source.locator.empty();
}

void SoundTimelinePreview::check_context() {
  if (document_ != editor_.session.document().id() || board_ != editor_.session.active_artboard_id()) {
    toggle_->setChecked(false); owner_.reset();
    document_ = editor_.session.document().id(); board_ = editor_.session.active_artboard_id();
  }
}

void SoundTimelinePreview::synchronize() {
  check_context();
  if (!toggle_->isChecked()) { audition_.idle(); return; }
  const auto* effector = owner_ ? editor_.session.displayed_document().find_sound(*owner_) : nullptr;
  if (!effector) { toggle_->setChecked(false); owner_.reset(); return; }
  const auto data = editor_.frame.sound_audio(effector->sound_audio.source);
  if (!data || data->pcm.empty() || !effector->enabled) {
    output_.stop(); audition_.idle(); status_->setText("Preview waiting for an enabled Sound with a loaded WAV."); status_->show(); return;
  }
  output_.follow(data, effector->sound_audio,
      double(editor_.timeline.current_frame()) / editor_.timeline.active_timeline().fps, editor_.timeline.playing());
  audition_.apply(output_);
  std::string error;
  if (!output_.start(error)) {
    toggle_->setChecked(false); status_->setText(QString::fromStdString(error)); status_->show(); return;
  }
  status_->setText("Monitoring " + QFileInfo(QString::fromStdString(effector->sound_audio.source.locator)).fileName());
  status_->show();
}

}  // namespace vecto::ui::windows
