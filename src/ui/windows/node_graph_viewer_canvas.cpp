#include "node_graph_viewer_canvas.hpp"

namespace vecto::ui::windows {

NodeGraphViewerCanvas::NodeGraphViewerCanvas(QWidget* parent)
  : QWidget(parent) {
  setObjectName("nodeGraphViewerCanvas"); setAccessibleName("Rendered node output · fit · owner-local space");
  native_geometry_ = NativeCanvasGeometry::install(*this, presenter_);
  setAttribute(Qt::WA_NativeWindow); setAttribute(Qt::WA_PaintOnScreen);
  setAttribute(Qt::WA_NoSystemBackground); setMinimumSize(160, 100);
  overlay_.transparency_background = renderer::TransparencyBackground::checkerboard_dark;
  overlay_.show_overlays = false; overlay_.snap_preferences.show_grid = false;
  present_timer_.setSingleShot(true);
  present_timer_.setInterval(0);
  connect(&present_timer_, &QTimer::timeout, this, [this] { present(); });
  resize_settle_timer_.setSingleShot(true);
  resize_settle_timer_.setInterval(120);
  connect(&resize_settle_timer_, &QTimer::timeout, this, [this] { present(false); });
}

NodeGraphViewerCanvas::~NodeGraphViewerCanvas() { (void)presenter_.shutdown(); }

void NodeGraphViewerCanvas::setValue(const std::optional<core::GraphValue>& value) {
  scene_ = value ? core::graph_viewer_scene(*value, owner_) : core::EvaluatedScene{};
  scene_.generation = ++generation_; scene_.document_generation = generation_; update();
}

QPaintEngine* NodeGraphViewerCanvas::paintEngine() const { return nullptr; }

void NodeGraphViewerCanvas::paintEvent(QPaintEvent*) {
  if (!present_timer_.isActive()) present_timer_.start();
}

void NodeGraphViewerCanvas::resizeEvent(QResizeEvent*) { update(); }

void NodeGraphViewerCanvas::hideEvent(QHideEvent*) {
  present_timer_.stop(); resize_settle_timer_.stop();
  (void)presenter_.shutdown(); presented_extent_ = {};
  (void)presenter_.submit({}, {}, width(), height(), devicePixelRatioF(), std::nullopt);
}

void NodeGraphViewerCanvas::present(bool interactive) {
  if (!isVisible() || !windowHandle() || !windowHandle()->isExposed()) return;
  NativeCanvasGeometry::synchronize(*this);
  const application::PhysicalSize size{std::uint32_t(std::max(1, qRound(width() * devicePixelRatioF()))),
      std::uint32_t(std::max(1, qRound(height() * devicePixelRatioF())))};
  const auto fail = [this] { if (failed) failed(QString::fromStdString(presenter_.last_error())); };
  if (presenter_.healthy() && (size != presented_extent_ || !interactive)) {
    if (!presenter_.commit_resize(size, interactive)) { fail(); return; }
    if (interactive) resize_settle_timer_.start();
  }
  if (!presenter_.submit(scene_, {}, width(), height(), devicePixelRatioF(), overlay_)) { fail(); return; }
  if (!presenter_.healthy() && !presenter_.initialize(native_canvas_target(*this), size, 1)) { fail(); return; }
  presented_extent_ = size;
}

}  // namespace vecto::ui::windows
