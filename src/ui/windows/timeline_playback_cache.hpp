#pragma once
#include "playback_cache_preferences.hpp"
#include "menu_button.hpp"
#include "motion_path_ui_event_trace.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/editor_types.hpp"
#include "fx_bake_jobs.hpp"
#include <QtCore/QTimer>
#include <QtGui/QActionGroup>
#include <QtGui/QPainter>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
QToolButton* playback_cache_button(core::EditorServices& editor, QWidget* parent);
// HQ toggle: cache at Final quality (on) or at Interactive playback quality (off).
QPushButton* playback_quality_button(QWidget* parent);
// The cache stopped filling because its RAM budget is used up.
bool playback_cache_ram_full(const core::EditorServices& editor);
// Color of resident cached frames in the coverage strip, for the widget's theme.
QColor cached_frame_color(const QWidget& widget);
// Trims the preview range to the run of frames currently cached in memory
// around the playhead (or from the range start) and plays the preview range.
bool can_trim_preview_range_to_cache(const core::EditorServices& editor);
core::ActionResult trim_preview_range_to_cache(core::EditorServices& editor);
class TimelinePlaybackCoverage final {
 public:
  void paint(QPainter& painter, const core::EditorServices& editor, QRect rect, QWidget& widget,
             std::pair<std::uint64_t,std::uint64_t> particle_replay = {});
  QString description() const;
 private:
  std::uint64_t revision_{};
  std::int32_t first_{}, last_{};
  std::string identity_;
  std::vector<core::PlaybackCoverageRun> runs_;
  QString description_, status_description_;
  std::uint64_t baker_generation_{};
  std::string baker_effect_;
  std::vector<std::pair<std::int64_t, FxBakeFrameState>> baker_states_;
  QString baker_description_;
};
}
