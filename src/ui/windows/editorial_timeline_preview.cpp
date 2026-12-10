#include "editorial_timeline_preview.hpp"
#include "mix_clip_light.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

EditorialTimelinePreview::EditorialTimelinePreview(core::EditorServices& editor, QAbstractButton* toggle, std::function<void(QString)> error,
                                                   MixClipLight* light)
  : QObject(toggle), editor_(editor), toggle_(toggle), error_(std::move(error)), audition_(editor), light_(light) {
  toggle_->setObjectName("timelineEditorialAudio"); toggle_->setCheckable(true); toggle_->setChecked(true);
  toggle_->setVisible(false); // Shown only while the artboard has playable clips or a diagnostic.
  connect(toggle_, &QAbstractButton::toggled, this, [this](bool enabled) { if (!enabled) output_.stop(); else synchronize(); });
  connect(&timer_, &QTimer::timeout, this, [this] { synchronize(); }); timer_.start(20);
}

EditorialTimelinePreview::~EditorialTimelinePreview() { stop_.request_stop(); output_.stop(); }

void EditorialTimelinePreview::synchronize() {
  const auto& document=editor_.session.document();
  const bool same_context=session_==editor_.session.document_session_generation() && board_==editor_.session.active_artboard_id();
  bool current=same_context && revision_==document.mutation_revision();
  if (!current && same_context && snapshot_ && core::editorial_audio_inputs_match(*snapshot_,document)) {
    revision_=document.mutation_revision(); current=true;
  }
  if (job_.valid() && job_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
    // A finished job of this context is newer than the playing mix even if more edits
    // followed it, so it is published (follow crossfades) and the next revision is prepared.
    const bool ours=job_session_==editor_.session.document_session_generation() && job_board_==editor_.session.active_artboard_id();
    bool failed=false;
    try { auto ready=job_.get(); if(ours) mix_=std::move(ready); }
    catch(const std::exception& error) { if(ours) { toggle_->setToolTip(QString::fromUtf8(error.what())); failed=true; } }
    if(ours) {
      const bool clips=mix_ && mix_->has_clips();
      toggle_->setEnabled(clips); toggle_->setVisible(clips || failed);
      if(mix_) toggle_->setToolTip(mix_->complete() ?
          "Editorial audio: 48 kHz stereo; graph controls sampled and held at the artboard frame rate" :
          "Editorial audio: unresolved sources are silent in preview; relink before final export");
    }
  }
  if (!current) {
    // A different document or artboard stops playback; an edit keeps the running mix
    // audible until its replacement is ready.
    if (!same_context) { stop_.request_stop(); output_.stop(); mix_.reset(); toggle_->setEnabled(false); snapshot_.reset(); }
    // One worker; when it is busy the latest revision is prepared after it finishes.
    if (!job_.valid()) {
      session_=editor_.session.document_session_generation(); board_=editor_.session.active_artboard_id(); revision_=document.mutation_revision();
      const bool has_audio=std::ranges::any_of(document.raster.images(),[](const auto& image) { return core::has_audio_stream(image); });
      if(has_audio) {
        if (!mix_) toggle_->setToolTip("Preparing editorial audio controls…");
        stop_=std::stop_source{};
        snapshot_=std::make_shared<const core::Document>(document);
        job_session_=session_; job_board_=board_;
        const double seconds=double(editor_.timeline.current_frame())/editor_.timeline.active_timeline().fps;
        // The worker owns its lazy document indexes independently of UI checks.
        job_=std::async(std::launch::async,[snapshot=*snapshot_,board=board_,seconds,previous=mix_,stop=stop_.get_token()] {
          return core::prepare_editorial_audio(snapshot,board,seconds,previous,stop);
        });
      } else { mix_.reset(); toggle_->setToolTip("Editorial audio: no audio clips on this artboard"); toggle_->setVisible(false); }
    }
  }
  if (light_) light_->setVisible(toggle_->isVisible());
  if (!toggle_->isChecked() || !mix_ || !mix_->has_clips()) { output_.stop(); audition_.idle(); if (light_) light_->set_idle(); return; }
  output_.follow(mix_,double(editor_.timeline.current_frame())/editor_.timeline.active_timeline().fps,editor_.timeline.playing());
  audition_.apply(output_);
  std::string error;
  if (!output_.start(error)) { toggle_->setChecked(false); if(error_) error_(QString::fromStdString(error)); return; }
  report_stream();
  if (light_) light_->update_status(output_.output_status());
}

// Streamed sources report read failures and late reads (faded, never clicks) once each.
void EditorialTimelinePreview::report_stream() {
  const auto status = output_.stream_status();
  if (status.error != stream_error_) {
    stream_error_ = status.error;
    if (!stream_error_.empty() && error_) error_(QString::fromStdString("Editorial audio: " + stream_error_));
  }
  if (status.underruns < underruns_) underruns_ = status.underruns;
  if (status.underruns > underruns_) {
    underruns_ = status.underruns;
    // Only an audible fade during playback is worth reporting; paused refreshes are silent.
    if (error_ && editor_.timeline.playing()) error_(QStringLiteral("Editorial audio could not read the source in time (%1 short fades)").arg(underruns_));
  }
}

}  // namespace vecto::ui::windows
