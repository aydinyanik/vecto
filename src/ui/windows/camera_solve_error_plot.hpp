#pragma once
// The error curves of a camera solve (TRACK-004 T4c; motion-tracking.md 11.5): derived, read-only data of the
// accepted snapshot (core::SolveErrors), painted over the solved frames.
//   - Frame curve (top): each solved frame's RMS (filled, dots in the error band's colour) and its worst inlier
//     (faint), the high-error threshold (camera_solve_high_error, the Tracks list's and the point cloud's) as
//     a dashed line, frames with observations disabled since the solve ticked under the axis, the playhead.
//     Unsolved frames (no camera passed the registration gate) leave gaps, barred along the axis.
//   - Track curves (bottom): each selected track's observation errors over the same frames (at most
//     kSolveErrorPlotTracks); outliers hollow, observations disabled since the solve crossed out, edited since
//     the solve boxed.
// Clicking the frame curve reports that frame; clicking near a track's point reports the track and frame (a miss
// reports nothing).
// Interface chrome uses the shared theme colours; data marks use the canvas palette's error bands over a
// dark outline (readable in every theme), as on the canvas.
#include "vecto/core/camera_solve_errors.hpp"
#include <QtCore/QString>
#include <QtWidgets/QWidget>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vecto::ui::windows {
inline constexpr std::size_t kSolveErrorPlotTracks = 12;
class CameraSolveErrorPlot final : public QWidget {
 public:
  explicit CameraSolveErrorPlot(QWidget* parent = nullptr);
  struct Data final {
    std::shared_ptr<const core::SolveErrors> errors;
    std::shared_ptr<const core::SolveResidualMarks> disabled, edited; // observations disabled / edited since the solve
    std::vector<core::Uuid> tracks;              // the selected tracks (curves of the first kSolveErrorPlotTracks)
    std::vector<std::int32_t> frames;            // per camera: its timeline frame (-1: not shown)
    std::optional<std::size_t> current;          // the displayed solved frame (camera index)
    std::vector<std::string> names;              // per selected track (`tracks`): its name
  };
  void set_data(Data);
  [[nodiscard]] const Data& data() const noexcept { return data_; }
  // Clicked: a frame (track empty) or a track's point. Context: a right-click at that frame/track.
  std::function<void(std::size_t camera, std::optional<core::Uuid> track)> clicked, context;
  // The frame (and track point) under the pointer as one line of text, empty when none: the dialog's readout.
  std::function<void(const QString&)> hovered;
  // Plot geometry (checks): the frame curve's and the track curves' rectangles, x of a camera, y of an error.
  [[nodiscard]] QRectF frame_rect() const;
  [[nodiscard]] QRectF track_rect() const;
  [[nodiscard]] double camera_x(std::size_t camera) const;
  [[nodiscard]] double slot_x(double slot) const;     // x of a frame of the solved range (cameras and unsolved frames)
  [[nodiscard]] double frame_y(double error) const;
  [[nodiscard]] double track_y(double error) const;
  // The y scale's top (px of error) of each plot: spikes beyond it are clipped and marked.
  [[nodiscard]] double frame_top() const noexcept { return frame_top_; }
  [[nodiscard]] double track_top() const noexcept { return track_top_; }
  // What a press at `at` hits.
  struct Hit final { std::size_t camera{}; std::optional<core::Uuid> track; };
  [[nodiscard]] std::optional<Hit> hit(QPointF at) const;
  [[nodiscard]] QSize sizeHint() const override { return {560, 300}; }
  [[nodiscard]] QSize minimumSizeHint() const override { return {320, 200}; }
 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void contextMenuEvent(QContextMenuEvent*) override;
 private:
  void rescale();
  [[nodiscard]] std::vector<const core::SolvedTrack*> drawn_tracks() const;
  Data data_;
  double frame_top_{1}, track_top_{1};
};
} // namespace vecto::ui::windows
