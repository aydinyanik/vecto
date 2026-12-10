#include "levels_range_editor.hpp"
#include "../system_cursor.hpp"

namespace vecto::ui::windows {

LevelsHandle::LevelsHandle(ui::ScrubbableDoubleSpinBox* field, QColor color, QWidget* parent)
  : QWidget(parent), field_(field), color_(color) {
  setFixedSize(22, 22); setFocusPolicy(Qt::StrongFocus); setCursor(system_cursor(Qt::SizeHorCursor));
  setObjectName(field->objectName() + QStringLiteral("Handle"));
  setAccessibleName(field->accessibleName());
  setToolTip(field->accessibleName());
}

void LevelsHandle::cancelGesture() { finish(true); }

void LevelsHandle::paintEvent(QPaintEvent*) {
  QPainter painter(this); painter.setRenderHint(QPainter::Antialiasing);
  QPen pen(hasFocus() ? QColor("#F09A52") : QColor("#A4AAA7"), hasFocus() ? 2 : 1);
  if (field_ && field_->property("vectoMixed").toBool()) pen.setStyle(Qt::DashLine);
  painter.setPen(pen); painter.setBrush(isEnabled() ? color_ : QColor("#505452"));
  painter.drawPolygon(QPolygonF{{11, 2}, {19, 17}, {3, 17}});
}

void LevelsHandle::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton || !field_) return;
  setFocus(Qt::MouseFocusReason); start_ = event->globalPosition().x();
  dragging_ = true; if (begin) begin(); grabMouse(); event->accept();
}

void LevelsHandle::mouseMoveEvent(QMouseEvent* event) {
  if (!dragging_ || !moveBy) return;
  const double scale = event->modifiers().testFlag(Qt::AltModifier) ? .1 :
      event->modifiers().testFlag(Qt::ShiftModifier) ? 10 : 1;
  moveBy((event->globalPosition().x() - start_) * scale); event->accept();
}

void LevelsHandle::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton) { finish(false); event->accept(); }
}

void LevelsHandle::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape) { finish(true); event->accept(); return; }
  if (!field_ || dragging_) return;
  if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right) {
    const double step = field_->singleStep() * (event->modifiers().testFlag(Qt::AltModifier) ? .1 :
        event->modifiers().testFlag(Qt::ShiftModifier) ? 10 : 1);
    field_->setValue(field_->value() + (event->key() == Qt::Key_Left ? -step : step));
    Q_EMIT field_->editingFinished(); event->accept();
  } else QWidget::keyPressEvent(event);
}

void LevelsHandle::focusOutEvent(QFocusEvent* event) { finish(true); QWidget::focusOutEvent(event); update(); }

void LevelsHandle::focusInEvent(QFocusEvent* event) { QWidget::focusInEvent(event); update(); }

void LevelsHandle::hideEvent(QHideEvent* event) { finish(true); QWidget::hideEvent(event); }

void LevelsHandle::finish(bool cancel) {
  if (!dragging_) return;
  dragging_ = false; releaseMouse();
  if (field_) { if (cancel) field_->cancelEditing(); else Q_EMIT field_->editingFinished(); }
}

LevelsRangeEditor::LevelsRangeEditor(std::vector<ui::ScrubbableDoubleSpinBox*> fields, bool input, QWidget* parent)
  : QWidget(parent), fields_(std::move(fields)), input_(input) {
  setObjectName(input ? "EffectLevelsInputRange" : "EffectLevelsOutputRange");
  setMinimumHeight(input ? 176 : 48);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  const std::array<QColor, 3> colors{QColor("#161A18"), QColor("#909693"), QColor("#F0F3F1")};
  for (std::size_t i = 0; i < fields_.size(); ++i) {
    auto* handle = new LevelsHandle(fields_[i], colors[i == fields_.size()-1 ? 2 : i], this);
    handle->begin = [this, i] { initial_ = fraction(i); };
    handle->moveBy = [this, i](double pixels) { edit(i, initial_ + pixels / plotRect().width()); };
    handles_.push_back(handle);
    connect(fields_[i], &QDoubleSpinBox::valueChanged, this, [this] { refresh(); });
  }
}

const std::vector<LevelsHandle*>& LevelsRangeEditor::handles() const { return handles_; }

QRectF LevelsRangeEditor::plotRect() const { return QRectF(12, 4, std::max(1, width()-24), height()-30); }

void LevelsRangeEditor::setHistogram(HistogramPresentation view) { histogram_ = std::move(view); update(); }

void LevelsRangeEditor::refresh() {
  const auto plot = plotRect();
  for (std::size_t i = 0; i < handles_.size(); ++i) {
    handles_[i]->move(qRound(plot.left() + fraction(i)*plot.width())-11, qRound(plot.bottom())+2);
    handles_[i]->update();
  }
  update();
}

void LevelsRangeEditor::cancelGesture() { for (auto* handle : handles_) handle->cancelGesture(); }

void LevelsRangeEditor::resizeEvent(QResizeEvent* event) { QWidget::resizeEvent(event); refresh(); }

void LevelsRangeEditor::paintEvent(QPaintEvent*) {
  QPainter painter(this); const auto plot = plotRect();
  painter.fillRect(plot, QColor("#202623"));
  if (input_) {
    paint_histogram(painter, plot.adjusted(0, 0, 0, -12), histogram_);
    painter.setPen(QColor("#39413C"));
    for (int i = 1; i < 4; ++i) {
      const double x = plot.left() + plot.width()*i/4;
      painter.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()-12));
    }
    for (std::size_t i = 0; i < fields_.size(); ++i) {
      painter.setPen(QPen(QColor("#758379"), 1, i == 1 ? Qt::DashLine : Qt::SolidLine));
      const double x = plot.left() + fraction(i)*plot.width();
      painter.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()-12));
    }
  }
  const QRectF ramp(plot.left(), input_ ? plot.bottom()-10 : plot.top(), plot.width(), input_ ? 10 : plot.height());
  QLinearGradient gradient(ramp.topLeft(), ramp.topRight());
  gradient.setColorAt(0, Qt::black); gradient.setColorAt(1, Qt::white);
  painter.fillRect(ramp, gradient);
  painter.setPen(QColor("#59635C")); painter.drawRect(plot);
}

double LevelsRangeEditor::fraction(std::size_t i) const {
  if (!input_ || i != 1) return fields_[i]->value()/100;
  const double black = fields_[0]->value()/100, white = fields_[2]->value()/100;
  return black + (white-black)*std::pow(.5, fields_[1]->value());
}

void LevelsRangeEditor::edit(std::size_t i, double position) {
  double value = std::clamp(position, 0.0, 1.0)*100;
  if (input_) {
    const double black = fields_[0]->value()/100, white = fields_[2]->value()/100;
    if (i == 0) value = std::clamp(position, 0.0, std::max(0.0, white-1e-6))*100;
    else if (i == 2) value = std::clamp(position, std::min(1.0, black+1e-6), 1.0)*100;
    else value = std::log(std::clamp((position-black)/std::max(1e-6, white-black), 1e-6, 1.0-1e-6))/std::log(.5);
  }
  auto* field = fields_[i]; const double before = field->value();
  const bool mixed = field->property("vectoMixed").toBool();
  field->setValue(value);
  if (mixed && before == field->value()) Q_EMIT field->valueChanged(field->value());
}

}  // namespace vecto::ui::windows
