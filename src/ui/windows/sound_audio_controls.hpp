#pragma once
#include "file_browser_dialog.hpp"
#include "sound_audio_plot.hpp"
#include "sound_timeline_preview.hpp"
#include "sound_beat_controls.hpp"
#include "sound_signal_inspection.hpp"
#include "vecto/core/editor_types.hpp"
#include <QFileSystemWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <unordered_map>
#include <unordered_set>

namespace vecto::ui::windows {
class ReferencePathField;
// Persistent inspector child: refresh/reparenting never destroys an in-flight job.
class SoundAudioControls final : public QWidget {
 public:
  SoundAudioControls(core::EditorServices& editor, std::function<void()> changed,
                     std::function<void(QString)> failed, QWidget* parent = nullptr, std::function<void()> preview = {});
  void load_file(const QString& path);
  SoundTimelinePreview* preview_controls() const noexcept;
  SoundBeatControls* beat_controls() const noexcept;
  SoundSignalInspection* inspection_controls() const noexcept;
  [[nodiscard]] bool busy() const;
  void refresh();
 private:
  static std::string identity(const core::SoundAudioSource& source);
  std::vector<core::Uuid> selected() const;
  void start(core::SoundAudioSource source, bool manual, std::vector<core::Uuid> owners = {});
  // Poll quickly only while a job is in flight; idle ticks just detect document/session changes.
  static constexpr int kBusyPollMs = 25, kIdlePollMs = 250;
  void retune_timer();
  void poll();
  core::EditorServices& editor_;
  ReferencePathField* path_{};
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QLabel* info_{}; QPushButton* load_{}; QPushButton* update_{}; QPushButton* cancel_{}; SoundAudioPlot* plot_{};
  SoundSignalInspection* inspection_{};
  SoundTimelinePreview* preview_{};
  SoundBeatControls* beats_{};
  QTimer timer_; QFileSystemWatcher watcher_; core::SoundAudioJob job_;
  std::unordered_map<std::string, QString> health_;
  std::unordered_set<std::string> attempted_;
  core::Uuid document_, job_document_;
  core::SoundAudioSource pending_;
  std::vector<core::Uuid> owners_, selection_;
  std::uint64_t revision_{}, scanned_revision_{}, scanned_session_{};
  bool busy_{}, cancelled_{}, manual_{}, scan_current_{};
};
} // namespace vecto::ui::windows
