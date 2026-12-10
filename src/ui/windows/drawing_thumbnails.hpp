#pragma once
#include "vecto/core/editor_types.hpp"
#include "vecto/core/evaluator.hpp"

#include <QtCore/QObject>
#include <QtCore/QThreadPool>
#include <QtGui/QImage>
#include <QtGui/QPixmap>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>

namespace vecto::ui::windows {

// Asynchronous, byte-bounded thumbnails of Drawing Layer drawings (cels). One
// image per distinct drawing and size bucket, framed by its artboard. Work runs
// on one low-priority background thread from a shared per-revision document
// snapshot; nothing renders while an edit transaction (a stroke) is open, and a
// changed drawing keeps showing its previous image until the new one arrives.
class DrawingThumbnails final : public QObject {
 public:
  DrawingThumbnails(core::EditorServices& editor, QObject* parent);
  ~DrawingThumbnails() override;

  std::function<void()> updated;  // A requested thumbnail finished.

  static constexpr int kSmall = 64, kMedium = 128, kLarge = 256;  // bucket heights in device pixels
  // The bucket for an image `device` pixels tall.
  static int bucket(double device) noexcept { return device <= kSmall ? kSmall : device <= kMedium ? kMedium : kLarge; }
  // Rasterizes evaluated items framed by an artboard into linear working-space
  // premultiplied pixels. Installed once by the application window, so widget
  // consumers without the renderer (UI tests) link without it; unset shows none.
  using Rasterizer = std::vector<std::array<float, 4>> (*)(const core::EvaluatedArtboard&, core::Rect,
                                                           std::vector<core::DrawItem>, int, int);
  static void set_rasterizer(Rasterizer rasterizer) noexcept;
  // The installed rasterizer, or null (one-shot artwork reads such as Mix from Canvas).
  [[nodiscard]] static Rasterizer installed_rasterizer() noexcept;
  // Artboard `board` at `frame` in its timeline, `height` pixels tall at Final quality on
  // white paper, rendered on the calling thread (the printed storyboard); null without a
  // rasterizer or artboard.
  [[nodiscard]] static QImage render_frame_now(const core::Document& document, const core::Uuid& board, double frame,
                                               int height);
  // Cached thumbnail for `drawing` at bucket height `height`, or null while it loads.
  QPixmap thumbnail(const core::Uuid& drawing, int height);
  // Cached thumbnail of artboard `board` at `frame` in its timeline (storyboard shots,
  // Stage 12b), or null while it loads. Kept while nothing on the artboard, or on an
  // artboard it places, has changed: objects, keyframes and painted pixels. `without_effect` leaves that FX
  // out (the Lens Designer draws its flare over the frame itself).
  // `latest` (hover scrubbing) keeps at most one such render running and drops the ones
  // asked for meanwhile except the newest, so a fast pointer never queues up work.
  QPixmap frame_thumbnail(const core::Uuid& board, double frame, int height,
                          const std::optional<core::Uuid>& without_effect = std::nullopt, bool latest = false);

 private:
  // The mutation revision, the restore generation (undo and redo repeat revisions) and the
  // document session; a cached image is kept while the change log shows nothing it reads changed.
  using Stamp = std::array<std::uint64_t, 3>;
  [[nodiscard]] Stamp stamp() const noexcept;
  struct Entry {
    QPixmap pixmap;
    std::shared_ptr<const core::Document> source;  // document the pixmap shows
    Stamp validated{};                             // document state last compared
    std::uint64_t used{};
  };
  void finished(const std::string& key, QImage image, std::shared_ptr<const core::Document> source, Stamp stamp);
  struct FrameRequest {
    std::string key;
    core::Uuid board;
    double frame{};
    int height{};
    std::optional<core::Uuid> without_effect;
    std::shared_ptr<const core::Document> source;
    Stamp stamp{};
  };
  void start_frame(FrameRequest request, bool latest);
  void evict();

  core::EditorServices& editor_;
  QThreadPool pool_;
  std::unordered_map<std::string, Entry> entries_;
  std::set<std::string> pending_;
  std::shared_ptr<const core::Document> snapshot_;
  Stamp snapshot_stamp_{};
  std::uint64_t use_{};
  std::size_t bytes_{};
  bool latest_running_{};                    // a `latest` render is on the worker
  std::optional<FrameRequest> latest_next_;  // the newest one asked for meanwhile
};

}  // namespace vecto::ui::windows
