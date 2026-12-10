// Connection drags: the cards under a dragged wire react to it (folded sections open, Field
// tabs show), and the view pans while the cursor is near or past its edges.
#include "node_graph_canvas.hpp"

namespace vecto::ui::windows {
namespace {
// Viewport pixels from an edge where panning starts, and the pan speed per step.
constexpr double kWirePanMargin = 28;
constexpr double kWirePanMinimum = 3;
constexpr double kWirePanMaximum = 36;
constexpr int kWirePanInterval = 16;

double edge_speed(double position, double extent) {
  const double before = kWirePanMargin - position;
  const double after = position - (extent - kWirePanMargin);
  const double depth = std::max(before, after);
  if (depth <= 0) return 0;
  const double speed = std::min(kWirePanMinimum + depth * 0.35, kWirePanMaximum);
  return before > after ? -speed : speed;
}
}  // namespace

void NodeGraphCanvas::wireHover() {
  for (auto& [id, card] : cards_) card.hoverConnection(cursor_);
  // A Field wire shows the Fields tab of the card under it (MAT-012).
  const auto* from = wire_->source && !wire_->origin ? nodeCard(wire_->source->node) : nullptr;
  const bool field = from && from->outputType(wire_->source->socket) == QStringLiteral("Field");
  springFieldCard(field ? fieldCardAt(cursor_, wire_->source->node) : nullptr);
}

QPointF NodeGraphCanvas::wirePanVelocity() const {
  const QSizeF extent = viewport()->size();
  return {edge_speed(last_.x(), extent.width()), edge_speed(last_.y(), extent.height())};
}

void NodeGraphCanvas::updateWirePan() {
  const bool pan = wire_ && !wirePanVelocity().isNull();
  if (!pan) {
    if (wire_pan_) wire_pan_->stop();
    return;
  }
  if (!wire_pan_) {
    wire_pan_ = new QTimer(this);
    wire_pan_->setInterval(kWirePanInterval);
    connect(wire_pan_, &QTimer::timeout, this, [this] { stepWirePan(); });
  }
  if (!wire_pan_->isActive()) wire_pan_->start();
}

void NodeGraphCanvas::stepWirePan() {
  const auto velocity = wire_ && (QApplication::mouseButtons() & Qt::LeftButton) ? wirePanVelocity() : QPointF{};
  if (velocity.isNull()) {
    wire_pan_->stop();
    return;
  }
  horizontalScrollBar()->setValue(horizontalScrollBar()->value() + qRound(velocity.x()));
  verticalScrollBar()->setValue(verticalScrollBar()->value() + qRound(velocity.y()));
  // The cursor stays put on screen, so the wire's end moves through the graph.
  cursor_ = mapToScene(last_.toPoint());
  wireHover();
  repaintCanvas();
}
}  // namespace vecto::ui::windows
