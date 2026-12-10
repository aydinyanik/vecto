#include "node_graph_card_editor.hpp"
#include <QtCore/QTimer>
#include "ui_theme_palette.hpp"
#include "ui_theme.hpp"
#include "../field_menu_command.hpp"
#include "../tablet_input.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include <QtGui/QMouseEvent>
#include <QtGui/QTabletEvent>
#include <QtGui/QDragEnterEvent>
#include <QtWidgets/QGraphicsScene>
#include <QtWidgets/QLineEdit>

namespace vecto::ui::windows {
namespace {
std::vector<QWidget*> tab_fields(QWidget* root) {
  std::vector<QWidget*> fields;
  for (auto* field = root->nextInFocusChain(); field != root; field = field->nextInFocusChain())
    if (root->isAncestorOf(field) && field->isVisibleTo(root) && field->isEnabled() && (field->focusPolicy() & Qt::TabFocus)) fields.push_back(field);
  return fields;
}
}
NodeGraphCardEditor::NodeGraphCardEditor(QGraphicsView& view, core::EditorServices& editor,
    std::function<void()> changed, std::function<void(QString)> failed)
  : QObject(&view), view_(view), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  QApplication::instance()->installEventFilter(this);
  // Capture before QWidgetWindow chooses a tablet target: an idle painted row
  // has no QWidget yet. The shared tablet bridge delivers its original press
  // through the viewport, where the row is materialized before hit testing.
  ui::TabletInput::enable_mouse_capture(*view_.viewport());
}
NodeGraphCardEditor::~NodeGraphCardEditor() { delete proxy_; }
bool NodeGraphCardEditor::pinned() const {
  const auto* widget = control();
  if (!widget) return false;
  const auto* focus = QApplication::focusWidget();
  const auto* grabber = view_.scene()->mouseGrabberItem();
  const auto* text = row_ ? qobject_cast<QLineEdit*>(row_->field()) : nullptr;
  // Pending text owns the editor even while Qt transfers embedded focus. The
  // ordinary editingFinished/Escape paths clear this flag when editing ends.
  if (text && text->isModified()) return true;
  if (const auto* picker = widget->findChild<QToolButton*>("SdfObjectReferenceSample"); picker && picker->isChecked()) return true;
  return (row_ && row_->editing()) || (profiles_ && profiles_->editing()) || widget->hasFocus() || (focus && widget->isAncestorOf(focus)) ||
      ui::field_menu_command_pending(widget) || QApplication::activePopupWidget() ||
      (proxy_ && (proxy_->hasFocus() || grabber == proxy_ || (grabber && proxy_->isAncestorOf(grabber)))) ||
      ui::TabletInput::buttons() != Qt::NoButton;
}
void NodeGraphCardEditor::applyTheme() {
  auto* widget = control();
  if (!widget) return;
  // The application owns the shared control sheet. Copying an already compiled
  // ancestor sheet would compile its theme selectors again for each engagement.
  widget->setPalette(view_.palette()); widget->setFont(view_.font());
  const auto* preview = theme_preview_root(&view_);
  // The proxy is a top-level QWidget, so a local preview's resolved product
  // rules cannot reach it through the canvas' QWidget ancestry.
   set_themed_style_sheet(*widget, (preview ? product_theme() : QString{}) +
       "QWidget#nodeGraphPrimitiveRow,QWidget#nodeGraphPrimitiveRow>.QWidget,QLabel,QCheckBox{background:transparent;}" +
        (outputs_ ? NodeGraphPropertyControls::styleRules() : QString{}) +
        (track_ ? TrackReferencePicker::styleRules() : QString{}));
  if (preview)
    set_theme_preview(*widget, effective_ui_theme(&view_), preview->property("_vectoPreviewPalette").value<UiThemePalette>());
  refresh_themed_widget(*widget);
}
bool NodeGraphCardEditor::activate(const Binding& binding, bool focus) {
  const auto property = binding.profile ? std::string{"@profiles"} : binding.spec.id;
  if (control() && (node_ != binding.node.id || property_ != property)) {
    if (focus && !ui::field_menu_command_pending(control()) && !QApplication::activePopupWidget() &&
        !(row_ && row_->editing()) && !(profiles_ && profiles_->editing()) && ui::TabletInput::buttons() == Qt::NoButton) {
      if (auto* focused = QApplication::focusWidget(); focused && control()->isAncestorOf(focused)) focused->clearFocus();
      proxy_->clearFocus();
    }
    if (pinned()) return false;
    clear();
  }
  if (!control()) {
    node_ = binding.node.id; property_ = property;
    QWidget* widget{};
    if (binding.reference) {
      references_ = new NodeGraphReferenceControls;
      references_->changed = binding.reference_changed;
      references_->sample = binding.reference_sample;
      references_->referenceName = binding.reference_name; widget = references_;
      source_state_ = binding.source_state;
      if (binding.source_changed) references_->sourceChanged = [this, apply = binding.source_changed](std::optional<core::Uuid> value) {
        // The edit rebuilds the card's rows; never delete the picker inside its own signal.
        QTimer::singleShot(0, this, [this, apply, value] {
          const auto result = apply(value);
          if (!result.ok) {
            if (failed_) failed_(QString::fromStdString(result.message));
          } else if (changed_) {
            changed_();
          }
        });
      };
      if (source_state_) refreshSource();
      else references_->refresh(binding.node.reference);
      if (!binding.help.isEmpty()) for (QWidget* field : {static_cast<QWidget*>(references_->mode), static_cast<QWidget*>(references_->target)})
        field->setToolTip(binding.help);
    } else if (binding.track_factory) {
      widget = binding.track_factory();
      track_ = static_cast<TrackReferencePicker*>(widget);
      if (!track_) return false;
      refreshNode(binding.node);
    } else if (binding.widget_factory) {
      widget = custom_ = binding.widget_factory();
      if (!custom_) return false;
    } else if (binding.outputs) {
      outputs_ = new NodeGraphPropertyControls(nullptr, true);
      outputs_->refresh(binding.property_specs, binding.node, binding.connected_outputs);
      outputs_->restoreView(binding.property_view);
      for (const auto& [socket, value] : binding.inspections) outputs_->setInspection(socket, value);
      outputs_->geometryChanged = [this, save = binding.save_property_view] { if (outputs_ && save) save(outputs_->viewState()); };
      widget = outputs_;
    } else if (binding.profile) {
      profiles_ = new NodeGraphProfileControls(editor_, binding.node, binding.addresses, changed_, failed_, nullptr);
      profiles_->restoreView(binding.profile_view); save_profile_view_ = binding.save_profile_view;
      widget = profiles_;
    } else {
      widget = row_ = new NodeGraphNativeRow(editor_, binding.node, binding.spec, binding.type_label,
          binding.addresses, changed_, failed_, nullptr, binding.schema_changed);
      row_->apply = binding.apply;
      row_->structure_text = binding.structure_text;
      if (!binding.help.isEmpty()) row_->field()->setToolTip(binding.help);
      // Combo minimumSizeHint includes its longest option. In a painted row the
      // shared control must elide within the row, not move its arrow past the hit area.
      row_->field()->setSizePolicy(QSizePolicy::Ignored, row_->field()->sizePolicy().verticalPolicy());
    }
    widget->setAttribute(Qt::WA_TranslucentBackground);
    proxy_ = view_.scene()->addWidget(widget); applyTheme();
    ui::TabletInput::enable_mouse_capture(*widget);
  }
  proxy_->setGeometry(binding.rect); proxy_->show();
  if (activeChanged) activeChanged(node_, property_);
  if (focus) {
    view_.setFocus(Qt::TabFocusReason); view_.scene()->setFocus(Qt::TabFocusReason);
    // Qt can leave a dismissed embedded combo popup as the active scene panel.
    // Explicit field activation must return keyboard ownership to this row.
    if (!QApplication::activePopupWidget()) view_.scene()->setActivePanel(proxy_->panel());
    proxy_->setFocus(Qt::TabFocusReason); (row_ ? row_->field() : control())->setFocus(Qt::TabFocusReason);
    if (compound()) if (const auto fields = tab_fields(control()); !fields.empty()) fields.front()->setFocus(Qt::TabFocusReason);
  }
  return true;
}
void NodeGraphCardEditor::refresh() { if (row_) row_->refresh(); if (profiles_) profiles_->refresh(); }
void NodeGraphCardEditor::refreshNode(const core::PropertyGraphNode& node) {
  if (row_) row_->refreshLabel(node);
  if (profiles_) profiles_->setNode(node);
  if (references_) {
    if (source_state_) refreshSource();
    else references_->refresh(node.reference);
  }
  if (track_) {
    const auto reference = core::graph_track_of(node);
    track_->setReference(reference && !reference->tracker.empty() ? reference : std::nullopt);
  }
}
void NodeGraphCardEditor::refreshSource() {
  const auto state = source_state_ ? source_state_() : std::nullopt;
  if (!references_ || !state) return;
  references_->referenceName = [name = state->name](const auto&) { return name; };
  references_->refreshSource(state->label, state->value, state->resolved);
}
void NodeGraphCardEditor::setInspection(std::string_view socket, const std::optional<core::GraphValue>& value) {
  if (outputs_) outputs_->setInspection(socket, value);
}
void NodeGraphCardEditor::setRect(QRectF rect) { if (proxy_) { proxy_->setVisible(!rect.isEmpty()); if (!rect.isEmpty()) proxy_->setGeometry(rect); } }
void NodeGraphCardEditor::clear(bool cancel) {
  if (activeChanged) activeChanged(node_, {});
  if (row_) row_->finish(cancel);
  if (profiles_) {
    if (save_profile_view_) save_profile_view_(profiles_->viewState());
    if (cancel) profiles_->cancel();
  }
  save_profile_view_ = {}; source_state_ = {};
  if (outputs_) outputs_->geometryChanged = {};
  delete proxy_; proxy_.clear(); row_.clear(); profiles_.clear(); references_.clear(); outputs_.clear(); track_.clear(); custom_.clear(); node_ = {}; property_.clear();
}
bool NodeGraphCardEditor::referenceDrag(QEvent* event) {
  const bool drop = event->type() == QEvent::Drop;
  if (!drop && event->type() != QEvent::DragEnter && event->type() != QEvent::DragMove) return false;
  auto* source = static_cast<QDropEvent*>(event);
  const auto scene = view_.mapToScene(source->position().toPoint());
  const auto binding = resolve ? resolve(scene) : std::nullopt;
  const bool field_reference = binding && node_graph_field_reference(binding->node.kind, binding->spec.id);
  if (!binding || (!binding->reference && !binding->track_factory && !field_reference) || !activate(*binding, true)) return false;
  // The picker shows in both reference modes; a drop makes the reference absolute.
  QWidget* target = track_ ? static_cast<QWidget*>(track_) : references_ ? references_->target :
      field_reference && row_ ? dynamic_cast<ObjectReferencePicker*>(row_->field()) : nullptr;
  if (!target) return false;
  const auto point = target->mapFrom(control(), proxy_->mapFromScene(scene).toPoint());
  if (!target->rect().contains(point)) return false;
  // The canvas also accepts hierarchy drops to create nodes. Give the shared
  // picker first refusal, including the first drag into an idle painted row.
  QDragEnterEvent enter(point, source->possibleActions(), source->mimeData(), source->buttons(), source->modifiers());
  QApplication::sendEvent(target, &enter);
  if (!enter.isAccepted()) return false;
  if (drop) {
    QDropEvent delivered(point, source->possibleActions(), source->mimeData(), source->buttons(), source->modifiers());
    QApplication::sendEvent(target, &delivered);
    if (!delivered.isAccepted()) return false;
    source->setDropAction(delivered.dropAction());
  } else source->setDropAction(enter.dropAction());
  source->accept(); return true;
}
bool NodeGraphCardEditor::eventFilter(QObject* watched, QEvent* event) {
  if (control() && !release_queued_ && (event->type() == QEvent::FocusOut || event->type() == QEvent::Hide ||
      (event->type() == QEvent::DynamicPropertyChange && watched == control()))) {
    release_queued_ = true;
    QTimer::singleShot(0, this, [this] {
      release_queued_ = false;
      if (!control() || pinned()) return;
      const auto at = view_.mapToScene(view_.viewport()->mapFromGlobal(ui::TabletInput::cursor_position()));
      if (!proxy_->sceneBoundingRect().contains(at)) clear();
    });
  }
  auto* widget = qobject_cast<QWidget*>(watched);
  const auto* focus = QApplication::focusWidget();
  const bool editor_focused = control() && (proxy_->hasFocus() ||
      (focus && (focus == control() || control()->isAncestorOf(focus))));
  if (editor_focused && event->type() == QEvent::KeyPress && (watched == &view_ ||
      (control() && widget && (widget == control() || control()->isAncestorOf(widget))))) {
    const auto* key = static_cast<QKeyEvent*>(event);
    if ((key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab) && tab && !QApplication::activePopupWidget()) {
      const bool backward = key->key() == Qt::Key_Backtab || key->modifiers().testFlag(Qt::ShiftModifier);
      if (compound()) {
        const auto fields = tab_fields(control()); const auto at = std::ranges::find(fields, control()->focusWidget());
        if (at != fields.end() && (backward ? at != fields.begin() : at + 1 != fields.end())) {
          (*(backward ? at - 1 : at + 1))->setFocus(); event->accept(); return true;
        }
      }
      if (tab(backward)) {
        if (backward && control() && compound()) if (const auto fields = tab_fields(control()); !fields.empty()) fields.back()->setFocus(Qt::BacktabFocusReason);
        event->accept(); return true;
      }
    }
  }
  if (watched == &view_) {
    if (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange || event->type() == QEvent::FontChange) {
      applyTheme(); if (presentationChanged) presentationChanged();
    }
    return false;
  }
  if (watched != view_.viewport()) return false;
  if (referenceDrag(event)) return true;
  std::optional<QPointF> point;
  if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonDblClick) {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() == Qt::MiddleButton || (mouse->button() == Qt::RightButton && mouse->modifiers().testFlag(Qt::ShiftModifier)) || QApplication::activePopupWidget()) return false;
    point = ui::TabletInput::parked_pointer(*mouse)
        ? view_.viewport()->mapFromGlobal(QPointF(ui::TabletInput::cursor_position())) : mouse->position();
  } else if (event->type() == QEvent::TabletPress || event->type() == QEvent::TabletMove) {
    const auto* tablet = static_cast<QTabletEvent*>(event);
    if (tablet->buttons().testFlag(Qt::MiddleButton)) return false;
    point = tablet->position();
  } else if (event->type() == QEvent::Leave) {
    if (!pinned()) clear();
  }
  if (point && resolve) {
    if (const auto binding = resolve(view_.mapToScene(point->toPoint()))) {
      const bool press = event->type() == QEvent::MouseButtonPress || event->type() == QEvent::TabletPress;
      if (press && control() && (node_ != binding->node.id || property_ != (binding->profile ? "@profiles" : binding->spec.id)) &&
          !ui::field_menu_command_pending(control()) && !QApplication::activePopupWidget() &&
          !(row_ && row_->editing()) && !(profiles_ && profiles_->editing())) {
        if (auto* focus = QApplication::focusWidget(); focus && control()->isAncestorOf(focus)) focus->clearFocus();
        clear();
      }
      activate(*binding);
    }
    else if (!pinned()) clear();
  }
  // Continue the original event once through QGraphicsView's hit test, now with
  // the proxy present. No synthetic second press or queued input is necessary.
  return false;
}
}
