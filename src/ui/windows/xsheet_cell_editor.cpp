#include "xsheet_cell_editor.hpp"
#include "drawing_cel_label.hpp"
#include "xsheet_cell_field.hpp"
#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QWheelEvent>
#include <QtWidgets/QApplication>
#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::ui::windows {
void forward_key(QObject* target, const QKeyEvent& event) {
  QKeyEvent forwarded(event.type(), event.key(), event.modifiers(), event.text(), event.isAutoRepeat(), event.count());
  QApplication::sendEvent(target, &forwarded);
}

XsheetCellEditor::XsheetCellEditor(core::EditorServices& editor, Host host, QWidget* viewport)
    : QObject(viewport), editor_(editor), host_(std::move(host)) {
  field_ = new XsheetCellField(viewport);
  field_->hide();
  field_->installEventFilter(this);
  field_->lineEdit()->installEventFilter(this);
  // Letters, including tool shortcuts such as A, are cell text while the field has focus.
  field_->setProperty("vectoTextEntry", true);
  field_->lineEdit()->setProperty("vectoTextEntry", true);
  connect(field_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) { scrub_to(int(value)); });
  connect(field_, &QDoubleSpinBox::editingFinished, this, [this] { finish_scrub(true); });
  field_->setStepFinishedCallback([this] { finish_scrub(true); });
  field_->setEditingCanceledCallback([this] { finish_scrub(false); });
}

void XsheetCellEditor::place(std::optional<Target> target, QRect rect, bool visible) {
  if (scrub_) return;
  if (!target || !visible) {
    // Hiding the focused field would hand focus to the next widget outside the sheet.
    if (field_->isAncestorOf(QApplication::focusWidget()) || field_->hasFocus()) host_.focus_sheet();
    field_->hide();
  } else {
    field_->setGeometry(rect);
    field_->show();
  }
  target_ = target;
  if (target_ && !field_->typingActive()) sync();
}

bool XsheetCellEditor::visible() const { return field_->isVisible(); }

bool XsheetCellEditor::typing() const { return field_->typingActive(); }

bool XsheetCellEditor::busy() const { return field_->typingActive() || scrub_.has_value(); }

void XsheetCellEditor::cancel() {
  if (field_->typingActive()) field_->cancelEditing();
}

void XsheetCellEditor::focus() { field_->setFocus(Qt::OtherFocusReason); }

void XsheetCellEditor::type(const QKeyEvent& event) {
  focus();
  forward_key(field_->lineEdit(), event);
}

void XsheetCellEditor::sync() {
  const auto* layer = target_ ? drawing_layer(editor_.session.document(), target_->layer) : nullptr;
  if (!layer) return;
  std::optional<int> number;
  const auto drawing = core::exposed_drawing(*core::drawing_sheet_for_edit(editor_.session.document(), target_->layer), target_->frame);
  if (const auto found = std::ranges::find(layer->children, drawing); !drawing.text().empty() && found != layer->children.end())
    number = int(found - layer->children.begin()) + 1;
  QStringList phonemes;
  if (const auto& chart = layer->drawing_sheet->mouth_chart)
    for (const auto& phoneme : chart->phonemes) phonemes.push_back(QString::fromStdString(phoneme.label));
  const auto id = layer->id;
  field_->show_cell(int(layer->children.size()), number, std::move(phonemes), [this, id](int n) {
    const auto* group = drawing_layer(editor_.session.document(), id);
    if (!group || n < 1 || std::size_t(n) > group->children.size()) return QString::number(n);
    return drawing_cel_label(*group, group->children[std::size_t(n - 1)], true, true);
  });
}

bool XsheetCellEditor::commit() {
  const auto entry = field_->typed_entry();
  if (!entry || !target_) {
    cancel();
    return true;
  }
  const auto* layer = drawing_layer(editor_.session.document(), target_->layer);
  if (!layer) {
    cancel();
    return false;
  }
  core::ActionResult result{false, "Type a drawing number, - for a blank, or a phoneme of the mouth chart"};
  bool numeric = false;
  const auto number = entry->toInt(&numeric);
  if (*entry == QStringLiteral("-")) {
    result = editor_.drawing_layers.expose_drawing_at(target_->layer, target_->frame, {});
  } else if (numeric) {
    result = number >= 1 && std::size_t(number) <= layer->children.size()
        ? editor_.drawing_layers.expose_drawing_at(target_->layer, target_->frame, layer->children[std::size_t(number - 1)])
        : core::ActionResult{false, "No drawing " + entry->toStdString() + " in this layer"};
  } else if (const auto& chart = layer->drawing_sheet->mouth_chart) {
    const auto found = std::ranges::find_if(chart->phonemes, [&](const core::MouthPhoneme& phoneme) {
      return QString::fromStdString(phoneme.label).compare(*entry, Qt::CaseInsensitive) == 0;
    });
    if (found != chart->phonemes.end())
      result = editor_.drawing_layers.place_mouth_phoneme(target_->layer, std::size_t(found - chart->phonemes.begin()), target_->frame);
  }
  host_.command(result);
  if (result.ok) {
    cancel();
    sync();
  }
  return result.ok;
}

// A scrub writes through one transaction, so the whole drag is one undo step.
void XsheetCellEditor::scrub_to(int number) {
  if (field_->typingActive() || !target_) return;
  const auto target = scrub_.value_or(*target_);
  const auto* layer = drawing_layer(editor_.session.document(), target.layer);
  if (!layer || number < 1 || std::size_t(number) > layer->children.size()) return;
  if (!scrub_) {
    const auto begun = editor_.session.begin_artboard_transaction("Scrub Drawing");
    if (!begun.ok) {
      host_.command(begun);
      return;
    }
    scrub_ = target;
    field_->reveal();
  }
  host_.command(editor_.drawing_layers.stream_drawing_at(target.layer, target.frame, layer->children[std::size_t(number - 1)]));
}

void XsheetCellEditor::finish_scrub(bool commit) {
  if (!std::exchange(scrub_, std::nullopt)) return;
  host_.command(commit ? editor_.session.commit_transaction() : editor_.session.cancel_transaction());
  sync();
}

// The first move past the drag distance decides: vertical selects, anything else scrubs.
bool XsheetCellEditor::mouse(QEvent* event) {
  if (event->type() == QEvent::Wheel) {
    host_.wheel(*static_cast<QWheelEvent*>(event));
    event->accept();
    return true;
  }
  const auto* pointer = static_cast<QMouseEvent*>(event);
  if (event->type() == QEvent::MouseButtonPress && pointer->button() == Qt::LeftButton) {
    press_ = pointer->globalPosition();
    drag_ = Drag::undecided;
    return false;
  }
  if (event->type() == QEvent::MouseButtonRelease) {
    const bool selecting = std::exchange(drag_, Drag::none) == Drag::select;
    if (selecting) host_.select_end();
    return selecting;
  }
  if (event->type() != QEvent::MouseMove) return false;
  if (drag_ == Drag::undecided && !field_->typingActive()) {
    const auto delta = pointer->globalPosition() - press_;
    if (delta.manhattanLength() >= QApplication::startDragDistance()) {
      drag_ = std::abs(delta.y()) > std::abs(delta.x()) ? Drag::select : Drag::scrub;
      if (drag_ == Drag::select) {
        field_->cancelEditing();
        host_.select_begin();
      }
    }
  }
  if (drag_ != Drag::select) return false;
  host_.select_to(field_->parentWidget()->mapFromGlobal(pointer->globalPosition()), pointer->modifiers());
  return true;
}

bool XsheetCellEditor::eventFilter(QObject* watched, QEvent* event) {
  if (watched != field_ && watched != field_->lineEdit()) return QObject::eventFilter(watched, event);
  switch (event->type()) {
    case QEvent::Wheel: case QEvent::MouseButtonPress: case QEvent::MouseMove: case QEvent::MouseButtonRelease:
      return mouse(event);
    case QEvent::KeyPress: return host_.key(*static_cast<QKeyEvent*>(event));
    case QEvent::FocusOut:
      if (field_->typed_entry()) commit();
      break;
    default: break;
  }
  return QObject::eventFilter(watched, event);
}

}  // namespace vecto::ui::windows
