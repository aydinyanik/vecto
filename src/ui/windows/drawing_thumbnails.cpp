#include "drawing_thumbnails.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "../../application/object_intent_edit.hpp"
#include "vecto/color/processor.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <QtGui/QImage>
#include <algorithm>
#include <array>
#include <cstdint>
#include <atomic>
#include <unordered_set>
#include <cmath>
#include <limits>
#include <type_traits>

namespace vecto::ui::windows {
namespace {
constexpr std::size_t kByteBudget = 32U * 1024U * 1024U;
std::atomic<DrawingThumbnails::Rasterizer> rasterizer{};

// Whether nothing `reads(node)` covers changed since `then`, judged by the document's
// change log, which names every node an edit touched (keyframes and paint pixels too).
// A restore (undo/redo), another document, a log that no longer reaches back or an
// edit naming no nodes (artboard settings, swatches) counts as a change.
template <class Reads>
bool unchanged_since(const core::Document& document, const std::array<std::uint64_t, 3>& then,
                     const std::array<std::uint64_t, 3>& now, Reads reads) {
  if (then[1] != now[1] || then[2] != now[2]) return false;
  const auto changes = document.changes_since(then[0]);
  if (!changes || changes->unattributed) return false;
  return std::ranges::none_of(changes->nodes, reads);
}

// Whether `node` is `root` or inside it; a node that no longer exists might have been.
bool within(const core::Document& document, const core::Uuid& node, const core::Uuid& root) {
  if (!document.contains_node(node)) return true;
  for (std::optional<core::Uuid> at = node; at; at = document.parent_of(*at))
    if (*at == root) return true;
  return false;
}

// Artboard `board` and every artboard it shows through Artboard Instances, transitively.
std::unordered_set<core::Uuid> shown_artboards(const core::Document& document, const core::Uuid& board) {
  std::unordered_set<core::Uuid> boards{board};
  std::vector<core::Uuid> pending{board};
  while (!pending.empty()) {
    const auto* artboard = document.find_artboard(pending.back());
    pending.pop_back();
    if (!artboard) continue;
    std::vector<core::Uuid> nodes(artboard->children.begin(), artboard->children.end());
    while (!nodes.empty()) {
      const auto node = nodes.back();
      nodes.pop_back();
      if (const auto* group = document.find_group(node); group && group->composition &&
          boards.insert(group->composition->source).second)
        pending.push_back(group->composition->source);
      if (const auto* children = document.children_of(node)) nodes.insert(nodes.end(), children->begin(), children->end());
    }
  }
  return boards;
}

core::EvaluatedArtboard paper_for(const core::ArtboardIntent& board) {
  core::EvaluatedArtboard result;
  result.id = board.id;
  result.width = board.width;
  result.height = board.height;
  result.transform = board.transform;
  result.color = {255, 255, 255, 255};  // thumbnails read best on paper
  const auto matrix = core::affine_from(board.transform);
  result.world_quad = {core::transform_point(matrix, {0, 0}), core::transform_point(matrix, {board.width, 0}),
                       core::transform_point(matrix, {board.width, board.height}),
                       core::transform_point(matrix, {0, board.height})};
  double x0 = result.world_quad[0].x, y0 = result.world_quad[0].y, x1 = x0, y1 = y0;
  for (const auto& p : result.world_quad) {
    x0 = std::min(x0, p.x); y0 = std::min(y0, p.y); x1 = std::max(x1, p.x); y1 = std::max(y1, p.y);
  }
  result.world_bounds = {x0, y0, x1 - x0, y1 - y0};
  return result;
}

// The drawing's own artwork, padded and widened to the artboard's aspect so a
// small motif stays legible in a narrow cel; kept on the paper when it fits.
// An empty drawing shows the whole artboard.
core::Rect content_frame(core::Rect paper, const std::vector<core::DrawItem>& items) {
  double x0 = std::numeric_limits<double>::max(), y0 = x0, x1 = -x0, y1 = -x0;
  const auto add = [&](core::Point p) {
    x0 = std::min(x0, p.x); y0 = std::min(y0, p.y); x1 = std::max(x1, p.x); y1 = std::max(y1, p.y);
  };
  for (const auto& item : items) {
    if (item.paint_raster && !item.raster_warp) {
      // Painted pixels, sampled every 4th pixel: tile bounds alone are up to
      // a tile coarser than the artwork. Worker-thread only.
      const auto& raster = *item.paint_raster;
      int px0 = std::numeric_limits<int>::max(), py0 = px0, px1 = std::numeric_limits<int>::min(), py1 = px1;
      for (const auto& [key, tile] : raster.tiles)
        for (int y = 0; y < core::kPaintTileSize; y += 4)
          for (int x = 0; x < core::kPaintTileSize; x += 4)
            if (!tile->transparent(std::size_t(y) * core::kPaintTileSize + std::size_t(x))) {
              const int gx = key.x * core::kPaintTileSize + x, gy = key.y * core::kPaintTileSize + y;
              px0 = std::min(px0, gx); py0 = std::min(py0, gy); px1 = std::max(px1, gx + 4); py1 = std::max(py1, gy + 4);
            }
      if (px0 > px1) continue;
      for (const auto corner : {core::Point{double(px0), double(py0)}, core::Point{double(px1), double(py0)},
                                core::Point{double(px0), double(py1)}, core::Point{double(px1), double(py1)}})
        add(core::transform_point(item.world_matrix, {corner.x / raster.density, corner.y / raster.density}));
      continue;
    }
    const auto& v = item.visual_bounds;
    if (!std::isfinite(v.x) || !std::isfinite(v.y) || v.width <= 0 || v.height <= 0) continue;
    add({v.x, v.y}); add({v.x + v.width, v.y + v.height});
  }
  if (x0 > x1 || paper.width <= 0 || paper.height <= 0) return paper;
  const double aspect = paper.width / paper.height, pad = 0.08 * std::max(x1 - x0, y1 - y0);
  double width = std::max(x1 - x0 + 2 * pad, paper.width / 16), height = std::max(y1 - y0 + 2 * pad, paper.height / 16);
  if (width / height < aspect) width = height * aspect; else height = width / aspect;
  core::Rect frame{(x0 + x1 - width) / 2, (y0 + y1 - height) / 2, width, height};
  const auto keep = [](double& start, double size, double lo, double span) {
    if (size <= span) start = std::clamp(start, lo, lo + span - size);
  };
  keep(frame.x, frame.width, paper.x, paper.width);
  keep(frame.y, frame.height, paper.y, paper.height);
  return frame;
}

// Items framed by `frame` on `paper`, as sRGB thumbnail pixels.
QImage rasterize_image(const core::EvaluatedArtboard& paper, core::Rect frame, std::vector<core::DrawItem> items, int height) {
  const int width = std::clamp(int(std::lround(height * paper.world_bounds.width / paper.world_bounds.height)), 8, 4 * height);
  const auto rasterize = rasterizer.load();
  if (!rasterize) return {};
  auto pixels = rasterize(paper, frame, std::move(items), width, height);
  if (pixels.empty()) return {};
  color::Processor(color::Direction::working_to_srgb).apply(pixels, true);
  QImage image(width, height, QImage::Format_RGBA8888_Premultiplied);
  for (int y = 0; y < height; ++y) {
    auto* row = image.scanLine(y);
    for (int x = 0; x < width; ++x) {
      const auto& pixel = pixels[std::size_t(y) * std::size_t(width) + std::size_t(x)];
      const float alpha = std::clamp(pixel[3], 0.F, 1.F);
      for (int c = 0; c < 4; ++c)
        row[x * 4 + c] = uchar(std::lround((c == 3 ? alpha : std::clamp(pixel[c], 0.F, alpha)) * 255.F));
    }
  }
  return image;
}

QImage render(const core::Document& document, const core::Uuid& drawing, int height) {
  const auto* board = document.owning_artboard(drawing);
  if (!board || board->width <= 0 || board->height <= 0) return {};
  const auto paper = paper_for(*board);
  core::RectangleEvaluator evaluator;
  std::vector<core::DrawItem> items;
  if (!evaluator.capture_collapse_branch(document, drawing, items).ok) items.clear();
  const auto frame = content_frame(paper.world_bounds, items);  // before the items move
  return rasterize_image(paper, frame, std::move(items), height);
}

// The whole artboard as Final quality shows it at `frame` (a storyboard shot),
// optionally without one FX (a preview that draws that FX itself over the frame).
QImage render_frame(const core::Document& document, const core::Uuid& id, double frame, int height,
                    const std::optional<core::Uuid>& without_effect) {
  const auto* board = document.find_artboard(id);
  if (!board || board->width <= 0 || board->height <= 0) return {};
  const auto paper = paper_for(*board);
  core::RectangleEvaluator evaluator;
  evaluator.set_quality(core::EvaluationQuality::final);
  const auto evaluated = evaluator.evaluate_frame(document, frame, id);
  if (!evaluated.scene) return {};
  const auto view = evaluated.scene->items.view();
  std::vector<core::DrawItem> items(view.begin(), view.end());
  if (without_effect) {
    const auto excluded = [&](const core::EvaluatedEffect& effect) { return effect.effect == *without_effect; };
    for (auto& item : items) {
      // Only items carrying the FX copy their (shared) style program.
      const bool carries = std::ranges::any_of(item.style_program.view(), [&](const auto& style) {
        return std::ranges::any_of(style.effects, excluded);
      });
      if (!carries) continue;
      for (auto& style : item.style_program.edit()) std::erase_if(style.effects, excluded);
    }
  }
  return rasterize_image(paper, paper.world_bounds, std::move(items), height);
}

}  // namespace

void DrawingThumbnails::set_rasterizer(Rasterizer value) noexcept { rasterizer.store(value); }

DrawingThumbnails::Rasterizer DrawingThumbnails::installed_rasterizer() noexcept { return rasterizer.load(); }

QImage DrawingThumbnails::render_frame_now(const core::Document& document, const core::Uuid& board, double frame,
                                           int height) {
  return render_frame(document, board, frame, height, std::nullopt);
}

DrawingThumbnails::DrawingThumbnails(core::EditorServices& editor, QObject* parent) : QObject(parent), editor_(editor) {
  pool_.setMaxThreadCount(1);
  pool_.setThreadPriority(QThread::LowPriority);
}

DrawingThumbnails::~DrawingThumbnails() {
  pool_.clear();
  pool_.waitForDone();
}

DrawingThumbnails::Stamp DrawingThumbnails::stamp() const noexcept {
  return {editor_.session.document().mutation_revision(), editor_.session.document_restore_generation(),
          editor_.session.document_session_generation()};
}

QPixmap DrawingThumbnails::thumbnail(const core::Uuid& drawing, int height) {
  const auto& document = editor_.session.document();
  const auto now = stamp();
  const auto key = drawing.text() + '|' + std::to_string(height);
  const auto found = entries_.find(key);
  bool fresh = false;
  if (found != entries_.end()) {
    auto& entry = found->second;
    entry.used = ++use_;
    if (entry.validated != now && entry.source &&
        unchanged_since(document, entry.validated, now,
                        [&](const core::Uuid& node) { return within(document, node, drawing); })) {
      entry.validated = now;
      if (snapshot_ && snapshot_stamp_ == now) entry.source = snapshot_;  // release older snapshots
    }
    fresh = entry.validated == now;
  }
  // Mid-stroke edits wait for the transaction to finish (pen-up).
  if (!fresh && !pending_.contains(key) && !editor_.session.transaction_active() && document.contains_node(drawing)) {
    if (!snapshot_ || snapshot_stamp_ != now) {
      snapshot_ = std::make_shared<const core::Document>(document);
      snapshot_stamp_ = now;
    }
    pending_.insert(key);
    // The destructor waits for running jobs, so `this` outlives every job.
    pool_.start([this, key, drawing, height, source = snapshot_, now] {
      auto image = render(*source, drawing, height);
      QMetaObject::invokeMethod(this, [this, key, image = std::move(image), source, now] {
        finished(key, image, source, now);
      }, Qt::QueuedConnection);
    });
  }
  return found == entries_.end() ? QPixmap{} : found->second.pixmap;
}

QPixmap DrawingThumbnails::frame_thumbnail(const core::Uuid& board, double frame, int height,
                                           const std::optional<core::Uuid>& without_effect, bool latest) {
  const auto& document = editor_.session.document();
  const auto now = stamp();
  const auto key = "frame|" + board.text() + '|' + std::to_string(std::lround(frame * 1000)) + '|' + std::to_string(height) +
      '|' + (without_effect ? without_effect->text() : std::string{});
  const auto found = entries_.find(key);
  bool fresh = false;
  if (found != entries_.end()) {
    auto& entry = found->second;
    entry.used = ++use_;
    if (entry.validated != now && entry.source) {
      // A shot's picture changes with anything on its artboard or the artboards it places.
      const auto shown = shown_artboards(document, board);
      const auto reads = [&](const core::Uuid& node) {
        if (shown.contains(node)) return true;
        if (document.find_artboard(node)) return false;
        const auto* owner = document.owning_artboard(node);
        return !owner || shown.contains(owner->id);
      };
      if (unchanged_since(document, entry.validated, now, reads)) {
        entry.validated = now;
        if (snapshot_ && snapshot_stamp_ == now) entry.source = snapshot_;
      }
    }
    fresh = entry.validated == now;
  }
  if (!fresh && !pending_.contains(key) && !editor_.session.transaction_active() && document.find_artboard(board)) {
    if (!snapshot_ || snapshot_stamp_ != now) {
      snapshot_ = std::make_shared<const core::Document>(document);
      snapshot_stamp_ = now;
    }
    FrameRequest request{key, board, frame, height, without_effect, snapshot_, now};
    if (latest && latest_running_) {
      latest_next_ = std::move(request);  // replaces any older waiting request
    } else {
      start_frame(std::move(request), latest);
    }
  }
  return found == entries_.end() ? QPixmap{} : found->second.pixmap;
}

void DrawingThumbnails::start_frame(FrameRequest request, bool latest) {
  pending_.insert(request.key);
  if (latest) latest_running_ = true;
  // The destructor waits for running jobs, so `this` outlives every job.
  pool_.start([this, request = std::move(request), latest] {
    auto image = render_frame(*request.source, request.board, request.frame, request.height, request.without_effect);
    QMetaObject::invokeMethod(this, [this, request, image = std::move(image), latest] {
      if (latest) latest_running_ = false;
      finished(request.key, image, request.source, request.stamp);
      // Then the newest scrub request, if the pointer moved on while this one rendered.
      if (latest && latest_next_) {
        auto next = std::move(*latest_next_);
        latest_next_.reset();
        if (!pending_.contains(next.key)) start_frame(std::move(next), true);
      }
    }, Qt::QueuedConnection);
  });
}

void DrawingThumbnails::finished(const std::string& key, QImage image, std::shared_ptr<const core::Document> source,
                                 Stamp stamp) {
  pending_.erase(key);
  // A failed render is remembered for this state too, so repaints never retry it.
  auto& entry = entries_[key];
  bytes_ -= std::size_t(entry.pixmap.width()) * std::size_t(entry.pixmap.height()) * 4;
  entry.pixmap = image.isNull() ? QPixmap{} : QPixmap::fromImage(std::move(image));
  bytes_ += std::size_t(entry.pixmap.width()) * std::size_t(entry.pixmap.height()) * 4;
  entry.validated = stamp;
  entry.source = std::move(source);
  entry.used = ++use_;
  evict();
  if (updated) updated();
}

void DrawingThumbnails::evict() {
  while (bytes_ > kByteBudget && entries_.size() > 1) {
    const auto victim = std::ranges::min_element(entries_, {}, [](const auto& entry) { return entry.second.used; });
    bytes_ -= std::size_t(victim->second.pixmap.width()) * std::size_t(victim->second.pixmap.height()) * 4;
    entries_.erase(victim);
  }
  if (snapshot_ && snapshot_.use_count() == 1 && pending_.empty()) snapshot_.reset();
}

}  // namespace vecto::ui::windows
