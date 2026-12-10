#include "about_snake.hpp"

#include "ui_theme_colors.hpp"
#include "vecto_wordmark.hpp"

#include <QtCore/QElapsedTimer>
#include <QtCore/QRandomGenerator>
#include <QtCore/QTimer>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QTransform>

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <vector>

namespace vecto::ui::windows {
namespace {

constexpr int kCell = 10;
constexpr int kColumns = 70;
constexpr int kRows = 17;
constexpr qreal kWordmarkWidth = 230.0;
constexpr int kStartLength = 5;
constexpr int kGrowth = 2;
constexpr int kStartStepMs = 110;
constexpr int kFastestStepMs = 60;
constexpr int kStartClicks = 3;
constexpr qint64 kClickGapMs = 600;

struct Cell {
  int x{};
  int y{};
  friend bool operator==(Cell, Cell) = default;
};

QPointF center(Cell cell) { return {(cell.x + 0.5) * kCell, (cell.y + 0.5) * kCell}; }

QPointF unit(QPointF vector) {
  const qreal length = std::hypot(vector.x(), vector.y());
  return length > 1e-6 ? vector / length : QPointF(1.0, 0.0);
}

int session_best = 0;

// Snake on a cell grid whose wall is the Vecto wordmark. Drawn as one smooth,
// wiggling curve that eats anchor points. Only ticks while a game runs.
class SnakeField final : public QWidget {
 public:
  explicit SnakeField(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("aboutSnakeField"));
    setFixedSize(kColumns * kCell, kRows * kCell);
    setFocusPolicy(Qt::ClickFocus);
    frame_.setTimerType(Qt::PreciseTimer);
    frame_.setInterval(16);
    connect(&frame_, &QTimer::timeout, this, [this] { tick(); });
    const auto& outline = vecto_wordmark_outline();
    const auto bounds = outline.boundingRect();
    const qreal scale = kWordmarkWidth / bounds.width();
    QTransform transform;
    transform.translate((width() - kWordmarkWidth) / 2.0,
                        (height() - bounds.height() * scale) / 2.0);
    transform.scale(scale, scale);
    transform.translate(-bounds.left(), -bounds.top());
    wordmark_ = transform.map(outline);
    // A one-pixel inset forgives grazing the letters.
    for (int y = 0; y < kRows; ++y)
      for (int x = 0; x < kColumns; ++x)
        wall_[index({x, y})] =
            wordmark_.intersects(QRectF(x * kCell, y * kCell, kCell, kCell).adjusted(1, 1, -1, -1));
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(theme_color(QColor("#3A3A3A")), 1.0));
    painter.setBrush(theme_color(QColor("#191A18")));
    const qreal radius = ui_corner_radius(5.5, this);
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    if (state_ != State::idle) paint_grid(painter);
    painter.fillPath(wordmark_, theme_color(QColor("#8A8A8A")));
    if (state_ == State::idle) return;
    paint_anchor(painter);
    paint_snake(painter);
    paint_text(painter);
  }

  void mousePressEvent(QMouseEvent* event) override {
    // QWidget forwards double clicks here too, so fast clicks all count.
    event->accept();
    if (state_ == State::over) {
      start();
      return;
    }
    if (state_ != State::idle) return;
    if (!wordmark_.boundingRect().adjusted(-6, -6, 6, 6).contains(event->position())) return;
    clicks_ = click_clock_.isValid() && click_clock_.elapsed() < kClickGapMs ? clicks_ + 1 : 1;
    click_clock_.start();
    if (clicks_ >= kStartClicks) start();
  }

  void keyPressEvent(QKeyEvent* event) override {
    if (state_ == State::over && event->key() == Qt::Key_Space) return start();
    if (state_ != State::playing) return QWidget::keyPressEvent(event);
    Cell turn;
    switch (event->key()) {
      case Qt::Key_Left: case Qt::Key_A: turn = {-1, 0}; break;
      case Qt::Key_Right: case Qt::Key_D: turn = {1, 0}; break;
      case Qt::Key_Up: case Qt::Key_W: turn = {0, -1}; break;
      case Qt::Key_Down: case Qt::Key_S: turn = {0, 1}; break;
      default: return QWidget::keyPressEvent(event);
    }
    const Cell last = turns_.empty() ? direction_ : turns_.back();
    if (turns_.size() < 2 && turn != last && turn != Cell{-last.x, -last.y}) turns_.push_back(turn);
  }

  void hideEvent(QHideEvent* event) override {
    frame_.stop();
    QWidget::hideEvent(event);
  }

  void changeEvent(QEvent* event) override {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange) update();
  }

 private:
  enum class State { idle, playing, over };

  static int index(Cell cell) { return cell.y * kColumns + cell.x; }
  static bool inside(Cell cell) { return cell.x >= 0 && cell.y >= 0 && cell.x < kColumns && cell.y < kRows; }
  [[nodiscard]] int step_ms() const { return std::max(kFastestStepMs, kStartStepMs - score_ * 3); }

  void start() {
    body_.clear();
    for (int i = 0; i < kStartLength; ++i) body_.push_back({2 + kStartLength - i, kRows - 3});
    previous_ = body_;
    direction_ = {1, 0};
    turns_.clear();
    grow_ = 0;
    score_ = 0;
    progress_ = 0;
    message_.clear();
    place_anchor();
    state_ = State::playing;
    clock_.start();
    frame_.start();
    setFocus();
    update();
  }

  void tick() {
    const qint64 elapsed = clock_.restart();
    progress_ += elapsed;
    phase_ += static_cast<qreal>(elapsed) * 0.01;
    while (state_ == State::playing && progress_ >= step_ms()) {
      progress_ -= step_ms();
      advance();
    }
    update();
  }

  void advance() {
    if (!turns_.empty()) {
      direction_ = turns_.front();
      turns_.pop_front();
    }
    const Cell head{body_.front().x + direction_.x, body_.front().y + direction_.y};
    const bool eating = head == anchor_;
    // The tail vacates its cell this step unless the snake is still growing.
    const bool tail_leaves = grow_ == 0 && !eating;
    const auto end = tail_leaves ? body_.end() - 1 : body_.end();
    if (!inside(head) || wall_[index(head)] || std::find(body_.begin(), end, head) != end)
      return finish(QStringLiteral("Path not closed."));
    previous_ = body_;
    body_.push_front(head);
    if (eating) {
      grow_ += kGrowth;
      session_best = std::max(session_best, ++score_);
    }
    if (grow_ > 0) --grow_;
    else body_.pop_back();
    if (eating && !place_anchor()) finish(QStringLiteral("Closed path. Flawless."));
  }

  void finish(const QString& message) {
    state_ = State::over;
    message_ = message;
    previous_ = body_;
    frame_.stop();
    update();
  }

  bool place_anchor() {
    std::vector<Cell> free;
    for (int y = 0; y < kRows; ++y)
      for (int x = 0; x < kColumns; ++x)
        if (const Cell cell{x, y}; !wall_[index(cell)] && std::find(body_.begin(), body_.end(), cell) == body_.end())
          free.push_back(cell);
    if (free.empty()) return false;
    anchor_ = free[static_cast<std::size_t>(QRandomGenerator::global()->bounded(static_cast<int>(free.size())))];
    return true;
  }

  void paint_grid(QPainter& painter) const {
    std::vector<QPointF> dots;
    dots.reserve(kColumns * kRows);
    for (int y = 0; y < kRows; ++y)
      for (int x = 0; x < kColumns; ++x)
        if (!wall_[index({x, y})]) dots.push_back(center({x, y}));
    painter.setPen(QPen(theme_color(QColor("#2E2F2C")), 1.5));
    painter.drawPoints(dots.data(), static_cast<int>(dots.size()));
  }

  // A smooth anchor point with its two handles, slowly turning.
  void paint_anchor(QPainter& painter) const {
    const QPointF at = center(anchor_);
    const QPointF handle = QPointF(std::cos(phase_ * 0.15), std::sin(phase_ * 0.15)) * 7.0;
    painter.setPen(QPen(theme_color(QColor("#8A8A8A")), 1.0));
    painter.drawLine(at - handle, at + handle);
    painter.setBrush(theme_color(QColor("#8A8A8A")));
    painter.drawEllipse(at - handle, 1.6, 1.6);
    painter.drawEllipse(at + handle, 1.6, 1.6);
    painter.setPen(QPen(theme_color(QColor("#D48643")), 1.2));
    painter.setBrush(theme_color(QColor("#F3F3F3")));
    painter.drawRect(QRectF(at.x() - 3.0, at.y() - 3.0, 6.0, 6.0));
  }

  void paint_snake(QPainter& painter) const {
    const qreal t = state_ == State::playing
                        ? std::clamp(static_cast<qreal>(progress_) / step_ms(), 0.0, 1.0) : 1.0;
    std::vector<QPointF> points;
    points.reserve(body_.size());
    for (std::size_t i = 0; i < body_.size(); ++i) {
      const QPointF from = center(i < previous_.size() ? previous_[i] : previous_.back());
      points.push_back(from + (center(body_[i]) - from) * t);
    }
    // Slither: a travelling sideways wave that fades out at the head and tail.
    const std::size_t count = points.size();
    std::vector<QPointF> curve = points;
    for (std::size_t i = 1; i + 1 < count; ++i) {
      const QPointF tangent = unit(points[i - 1] - points[i + 1]);
      const qreal fade = std::min({1.0, static_cast<qreal>(i) / 3.0, static_cast<qreal>(count - 1 - i) / 3.0});
      curve[i] += QPointF(-tangent.y(), tangent.x()) * (1.8 * fade * std::sin(phase_ - static_cast<qreal>(i) * 0.9));
    }
    // Catmull-Rom through the segments, as cubic Béziers.
    QPainterPath path(curve.front());
    for (std::size_t i = 0; i + 1 < count; ++i) {
      const QPointF p0 = curve[i == 0 ? 0 : i - 1];
      const QPointF p1 = curve[i];
      const QPointF p2 = curve[i + 1];
      const QPointF p3 = curve[std::min(i + 2, count - 1)];
      path.cubicTo(p1 + (p2 - p0) / 6.0, p2 - (p3 - p1) / 6.0, p2);
    }
    const QColor body = theme_color(QColor("#D48643"));
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(body, 7.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPath(path);
    const QPointF head = curve.front();
    const QPointF facing = unit(count > 1 ? curve[0] - curve[1] : QPointF(direction_.x, direction_.y));
    const QPointF side(-facing.y(), facing.x());
    painter.setPen(Qt::NoPen);
    painter.setBrush(theme_color(QColor("#E09A5D")));
    painter.drawEllipse(head, 5.0, 5.0);
    painter.setBrush(theme_color(QColor("#191A18")));
    const QPointF eyes = head + facing * 1.5;
    painter.drawEllipse(eyes + side * 2.2, 1.1, 1.1);
    painter.drawEllipse(eyes - side * 2.2, 1.1, 1.1);
  }

  void paint_text(QPainter& painter) const {
    QFont font = painter.font();
    font.setPixelSize(11);
    painter.setFont(font);
    painter.setPen(theme_color(QColor("#A7A7A7")));
    const QRectF bar = QRectF(rect()).adjusted(8, 4, -8, -4);
    painter.drawText(bar, Qt::AlignLeft | Qt::AlignTop, QStringLiteral("Anchors %1").arg(score_));
    painter.drawText(bar, Qt::AlignRight | Qt::AlignTop, QStringLiteral("Best %1").arg(session_best));
    if (state_ != State::over) return;
    const QRectF card(width() / 2.0 - 120.0, height() - 52.0, 240.0, 40.0);
    painter.setPen(QPen(theme_color(QColor("#3A3A3A")), 1.0));
    painter.setBrush(theme_color(QColor("#191A18")));
    painter.drawRoundedRect(card, ui_corner_radius(5.0, this), ui_corner_radius(5.0, this));
    font.setPixelSize(13);
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(theme_color(QColor("#D48643")));
    painter.drawText(card.adjusted(0, 4, 0, -18), Qt::AlignCenter, message_);
    font.setPixelSize(11);
    font.setBold(false);
    painter.setFont(font);
    painter.setPen(theme_color(QColor("#A7A7A7")));
    painter.drawText(card.adjusted(0, 20, 0, -3), Qt::AlignCenter, QStringLiteral("Space or click to try again"));
  }

  QPainterPath wordmark_;
  std::array<bool, kColumns * kRows> wall_{};
  std::deque<Cell> body_;
  std::deque<Cell> previous_;
  std::deque<Cell> turns_;
  Cell direction_{1, 0};
  Cell anchor_;
  QString message_;
  QTimer frame_;
  QElapsedTimer clock_;
  QElapsedTimer click_clock_;
  qint64 progress_{};
  qreal phase_{};
  int grow_{};
  int score_{};
  int clicks_{};
  State state_{State::idle};
};

}  // namespace

QWidget* create_about_snake(QWidget* parent) { return new SnakeField(parent); }

}  // namespace vecto::ui::windows
