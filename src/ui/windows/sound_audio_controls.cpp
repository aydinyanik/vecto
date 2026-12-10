#include "sound_audio_controls.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/reference_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "reference_path_field.hpp"

namespace vecto::ui::windows {

SoundAudioControls::SoundAudioControls(core::EditorServices& editor, std::function<void()> changed,
                   std::function<void(QString)> failed, QWidget* parent, std::function<void()> preview)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)), document_(editor.session.document().id()) {
  setObjectName("SoundAudioControls");
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0);
  path_ = new ReferencePathField; layout->addWidget(path_);
  path_->browse = [this] { load_->click(); };
  path_->commit = [this](const QString& input) {
    QString message; bool relative{};
    const auto locator = ReferencePathField::resolve(input, editor_.references.document_path(), message, relative);
    if (locator.empty()) { path_->error(message); return; }
    start({locator, {}, relative}, true, selected());
  };
  info_ = new QLabel; info_->setWordWrap(true); info_->setTextFormat(Qt::PlainText);
  info_->setObjectName("SoundAudioStatus"); layout->addWidget(info_);
  auto* buttons = new QHBoxLayout;
  load_ = new QPushButton("Load / Relink WAV"); update_ = new QPushButton("Update WAV"); cancel_ = new QPushButton("Cancel");
  load_->setObjectName("SoundLoadWav"); update_->setObjectName("SoundUpdateWav"); cancel_->setObjectName("SoundCancelWav");
  buttons->addWidget(load_); buttons->addWidget(update_); buttons->addWidget(cancel_); layout->addLayout(buttons);
  plot_ = new SoundAudioPlot; layout->addWidget(plot_);
  preview_ = new SoundTimelinePreview(editor_, this);
  inspection_ = new SoundSignalInspection(editor_, this);
  beats_ = new SoundBeatControls(editor_, changed_, failed_, [this] { load_->click(); },
      [this] { update_->click(); }, [this] { cancel_->click(); }, this, preview ? std::move(preview) : changed_);
  connect(load_, &QPushButton::clicked, this, [this] {
    const auto path = run_file_browser(this, {.mode = FileBrowserMode::open, .title = QStringLiteral("Load linked Sound WAV"),
                                                   .filters = QStringLiteral("WAV audio (*.wav)")});
    if (!path.isEmpty()) load_file(path);
  });
  connect(update_, &QPushButton::clicked, this, [this] {
    const auto owners = selected();
    if (!owners.empty()) start(editor_.session.displayed_document().find_sound(owners.front())->sound_audio.source, true, owners);
  });
  connect(cancel_, &QPushButton::clicked, this, [this] { cancelled_ = true; job_.cancel(); });
  connect(&watcher_, &QFileSystemWatcher::fileChanged, this, [this](const QString& path) {
    std::unordered_set<std::string> fingerprints;
    const auto changed_source = [&](const auto& effector) {
      const auto& source = effector.sound_audio.source;
      if (QString::fromStdString(source.locator) == path) {
        health_[source.locator] = "WAV changed or missing — Update WAV to accept changes, or Relink";
        attempted_.insert(identity(source)); fingerprints.insert(core::sound_audio_key(source));
      }
    };
    for (const auto& effector : editor_.session.document().effectors()) changed_source(effector);
    for (const auto& field : editor_.session.document().fields()) changed_source(field);
    for (const auto& key : fingerprints) editor_.fields.publish_sound_audio(key, {});
    if (busy_ && QString::fromStdString(pending_.locator) == path) { cancelled_ = true; job_.cancel(); }
    scan_current_ = false; refresh(); changed_();
  });
  connect(&timer_, &QTimer::timeout, this, [this] { poll(); retune_timer(); }); timer_.start(kIdlePollMs); refresh();
}

void SoundAudioControls::load_file(const QString& path) { start({path.toStdString(), {}}, true, selected()); }

SoundTimelinePreview* SoundAudioControls::preview_controls() const noexcept { return preview_; }

SoundBeatControls* SoundAudioControls::beat_controls() const noexcept { return beats_; }

SoundSignalInspection* SoundAudioControls::inspection_controls() const noexcept { return inspection_; }

bool SoundAudioControls::busy() const { return busy_; }

void SoundAudioControls::refresh() {
  const auto owners = selected();
  preview_->refresh(owners);
  const auto* effector = owners.empty() ? nullptr : editor_.session.displayed_document().find_sound(owners.front());
  path_->setEnabled(effector != nullptr); path_->pending(busy_);
  const auto data = effector ? editor_.frame.sound_audio(effector->sound_audio.source) : nullptr;
  const bool mixed = effector && std::ranges::any_of(owners, [&](const auto& id) {
    return editor_.session.displayed_document().find_sound(id)->sound_audio.source != effector->sound_audio.source;
  });
  QString text = busy_ ? "Analyzing WAV in background…" : !effector ? "Select a Sound Field or Effector" :
      mixed ? "Mixed WAV sources" : effector->sound_audio.source.locator.empty() ? "No WAV linked · choose Audio in Signal to use a recording" :
      QStringLiteral("Linked WAV");
  if (effector) {
    QString binding;
    for (const auto& owner : owners) binding += QString::fromStdString(owner.text()) + '\n';
    const auto& source = effector->sound_audio.source;
    path_->value(QString::fromStdString(core::stored_reference_path(source.locator, source.relative_path, editor_.references.document_path())),
        QString::fromStdString(source.locator), mixed, binding);
  }
  if (effector && !busy_) {
    if (const auto found = health_.find(effector->sound_audio.source.locator); found != health_.end()) text += "\n" + found->second;
    else if (data) text += QString("\n%1 s · %2 Hz · %3 · %4 analysis frames/s").arg(data->duration, 0, 'f', 2)
        .arg(data->sample_rate).arg(data->channels == 1 ? "mono" : "stereo").arg(double(data->sample_rate) / data->hop_samples, 0, 'f', 1);
    else if (!effector->sound_audio.source.locator.empty()) text += "\nPreparing linked source…";
  }
  info_->setText(text); load_->setEnabled(!busy_ && effector); update_->setEnabled(!busy_ && effector && !mixed && !effector->sound_audio.source.locator.empty());
  beats_->refresh(owners, busy_, text);
  cancel_->setVisible(busy_);
  plot_->refresh(data, effector ? effector->sound_audio : core::SoundAudioIntent{},
      double(editor_.timeline.current_frame()) / editor_.session.document().timeline(editor_.session.active_artboard_id()).fps,
      effector ? std::optional{effector->sound} : std::nullopt,
      effector ? std::span<const core::SoundBeatMarker>{effector->sound_beats} : std::span<const core::SoundBeatMarker>{});
  inspection_->refresh(effector, data, double(editor_.timeline.current_frame()) / editor_.session.document().timeline(editor_.session.active_artboard_id()).fps);
}

std::string SoundAudioControls::identity(const core::SoundAudioSource& source) { return source.locator + '\n' + source.fingerprint; }

std::vector<core::Uuid> SoundAudioControls::selected() const {
  std::vector<core::Uuid> result;
  const auto append = [&](const auto& id) {
    if (editor_.session.displayed_document().find_sound(id) && std::ranges::find(result, id) == result.end()) result.push_back(id);
  };
  if (editor_.session.selection().primary) append(*editor_.session.selection().primary);
  for (const auto& id : editor_.session.selection().ordered) append(id);
  return result;
}

void SoundAudioControls::start(core::SoundAudioSource source, bool manual, std::vector<core::Uuid> owners) {
  if (busy_ || source.locator.empty() || (manual && owners.empty())) return;
  if (editor_.session.transaction_active()) { if (manual) failed_("Finish the active edit before loading WAV"); return; }
  busy_ = true; cancelled_ = false; manual_ = manual; pending_ = source; owners_ = std::move(owners);
  job_document_ = editor_.session.document().id(); revision_ = editor_.session.document().mutation_revision(); selection_ = editor_.session.selection().ordered;
  attempted_.insert(identity(source)); job_.start(std::move(source), manual); retune_timer(); refresh();
}

void SoundAudioControls::retune_timer() {
  const int interval = busy_ ? kBusyPollMs : kIdlePollMs;
  if (timer_.interval() != interval) timer_.setInterval(interval);
}

void SoundAudioControls::poll() {
  if (document_ != editor_.session.document().id()) {
    document_ = editor_.session.document().id(); attempted_.clear(); health_.clear();
    if (!watcher_.files().empty()) watcher_.removePaths(watcher_.files());
    if (busy_) { cancelled_ = true; job_.cancel(); }
    scan_current_ = false;
  }
  if (editor_.session.transaction_active()) return;
  if (busy_) {
    scan_current_ = false;
    auto result = job_.take(); if (!result) return;
    busy_ = false;
    if (result->cancelled || cancelled_ || job_document_ != document_) { refresh(); return; }
    if (manual_ && (revision_ != editor_.session.document().mutation_revision() || selection_ != editor_.session.selection().ordered)) {
      failed_("WAV load cancelled because the document or selection changed"); refresh(); return;
    }
    const auto references = [&](const auto& e) { return e.sound_audio.source == pending_; };
    const bool referenced = std::ranges::any_of(editor_.session.document().effectors(), references) ||
        std::ranges::any_of(editor_.session.document().fields(), references);
    if (!manual_ && !referenced) { refresh(); return; }
    if (!result->error.empty()) {
      health_[pending_.locator] = QString::fromStdString(result->error);
      if (manual_) { path_->error(QString::fromStdString(result->error)); failed_(QString::fromStdString(result->error)); } refresh(); return;
    }
    try {
      if (manual_) {
        const auto action = editor_.fields.set_sound_audio_source(owners_, *result);
        if (!action.ok) { failed_(QString::fromStdString(action.message)); refresh(); return; }
      } else editor_.fields.publish_sound_audio(core::sound_audio_key(result->source), result->data);
      health_.erase(result->source.locator); attempted_.erase(identity(result->source));
      const auto path = QString::fromStdString(result->source.locator);
      if (!watcher_.files().contains(path)) watcher_.addPath(path);
      refresh(); changed_();
    } catch (const std::exception& error) { health_[pending_.locator] = QString::fromUtf8(error.what()); failed_(QString::fromUtf8(error.what())); refresh(); }
    return;
  }
  // An unchanged document without linked Sound sources needs no rescan on each tick. Linked sources are
  // rescanned because published audio can be dropped (e.g. publish_sound_audio(key, {})) without a revision change.
  const auto revision = editor_.session.document().mutation_revision();
  const auto session = editor_.session.document_session_generation();
  if (scan_current_ && scanned_revision_ == revision && scanned_session_ == session) return;
  scanned_revision_ = revision; scanned_session_ = session; scan_current_ = true;
  // Includes unselected Sound owners, so restored documents play without opening their inspector.
  for (const auto& effector : editor_.session.document().effectors()) {
    const auto& source = effector.sound_audio.source;
    if (effector.kind != core::EffectorKind::sound || source.locator.empty()) continue;
    scan_current_ = false;
    if (!editor_.frame.sound_audio(source) && !attempted_.contains(identity(source))) { start(source, false); break; }
  }
  if (!busy_) for (const auto& field : editor_.session.document().fields()) {
    const auto& source = field.sound_audio.source;
    if (source.locator.empty()) continue;
    scan_current_ = false;
    if (!editor_.frame.sound_audio(source) && !attempted_.contains(identity(source))) { start(source, false); break; }
  }
}

}  // namespace vecto::ui::windows
