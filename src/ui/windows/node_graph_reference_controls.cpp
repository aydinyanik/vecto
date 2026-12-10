#include "node_graph_reference_controls.hpp"
#include "attribute_tooltips.hpp"
#include <QtGui/QPainter>
#include <QtWidgets/QStyleOption>

namespace vecto::ui::windows {
namespace {
class ReferenceMode final : public QComboBox {
 public:
  using QComboBox::QComboBox;
  void paint(QPainter& p) {
    QStyleOptionComboBox o; initStyleOption(&o); o.state &= ~(QStyle::State_MouseOver | QStyle::State_HasFocus);
    style()->drawComplexControl(QStyle::CC_ComboBox, &o, &p, this);
    style()->drawControl(QStyle::CE_ComboBoxLabel, &o, &p, this);
    p.drawPixmap(dropdown_chevron_rect(*this).topLeft(), dropdown_chevron_pixmap(*this));
  }
};
class ReferencePath final : public QLineEdit {
 public:
  using QLineEdit::QLineEdit;
  void paint(QPainter& p) {
    QStyleOptionFrame o; initStyleOption(&o); o.state &= ~(QStyle::State_MouseOver | QStyle::State_HasFocus);
    style()->drawPrimitive(QStyle::PE_PanelLineEdit, &o, &p, this);
    auto rect = style()->subElementRect(QStyle::SE_LineEditContents, &o, this).adjusted(2, 0, -2, 0);
    p.setPen(palette().color(QPalette::Text)); p.drawText(rect, Qt::AlignVCenter, fontMetrics().elidedText(text(), Qt::ElideRight, rect.width()));
  }
};
}
void paint_node_graph_reference_picker(QPainter& p, QWidget& picker) {
  picker.layout()->setGeometry(picker.rect());
  for (auto* child : picker.findChildren<QWidget*>(QString{}, Qt::FindDirectChildrenOnly)) {
    if (child->isHidden()) continue;
    p.save(); p.translate(child->pos()); p.setFont(child->font());
    if (auto* label = qobject_cast<QLabel*>(child)) {
      QStyleOption background; background.initFrom(label);
      label->style()->drawPrimitive(QStyle::PE_Widget, &background, &p, label);
      QStyleOptionFrame o; o.initFrom(label); o.rect = label->rect(); o.frameShape = QFrame::StyledPanel;
      label->style()->drawControl(QStyle::CE_ShapedFrame, &o, &p, label);
      p.setPen(label->palette().color(QPalette::WindowText)); p.drawText(label->contentsRect(), label->alignment(), label->text());
    } else if (auto* button = qobject_cast<QToolButton*>(child)) {
      QStyleOptionToolButton o; o.initFrom(button); o.rect = button->rect(); o.icon = button->icon(); o.iconSize = button->iconSize();
      o.toolButtonStyle = button->toolButtonStyle(); o.state &= ~(QStyle::State_MouseOver | QStyle::State_HasFocus);
      button->style()->drawComplexControl(QStyle::CC_ToolButton, &o, &p, button);
    }
    p.restore();
  }
}
double node_graph_reference_height(const core::GraphObjectReference& reference) {
  return reference.absolute ? 74 : 114;
}
double node_graph_fx_source_height() {
  return 74;
}
NodeGraphReferenceControls::NodeGraphReferenceControls(QWidget* parent) : QWidget(parent) {
  mode = new ReferenceMode(this); mode->addItems({"Owner-relative path", "Absolute object"});
  target = new ObjectReferencePicker({[this](auto id) {
    if (source_) {
      if (sourceChanged) sourceChanged(id);
      return;
    }
    auto ref = reference_; ref.absolute = true; ref.target = id.value_or(core::Uuid{}); if (changed) changed(ref);
  }, [this](const auto& id) { return referenceName ? referenceName(id) : QString{}; },
      [this](QPoint point) { return sample ? sample(point) : object_reference_at_canvas(this, point); }, {}, {}}, this);
  target->setLabels("Object", "None", "Pick an object on the canvas or in the Object Manager, or drop one here",
                    "Clear object reference");
  path = new ReferencePath(this);
  mode->setToolTip(attribute_tooltip(QStringLiteral("NodeGraphReferenceMode")));
  target->setToolTip(attribute_tooltip(QStringLiteral("NodeGraphReferenceObject")));
  path->setToolTip(attribute_tooltip(QStringLiteral("NodeGraphReferencePath")));
  const std::pair<QWidget*, const char*> fields[] = {{mode, "nodeGraphReferenceMode"}, {target, "nodeGraphTarget"},
      {path, "nodeGraphRelativePath"}};
  for (auto [field, name] : fields) { field->setObjectName(name); field->setAccessibleName(name); }
  connect(mode, &QComboBox::activated, this, [this](int index) {
    auto ref = reference_; ref.absolute = index == 1; if (changed) changed(ref);
  });
  connect(path, &QLineEdit::editingFinished, this, [this] {
    const auto parsed = core::parse_graph_reference_path(path->text().toStdString());
    if (!parsed) { path->setText(QString::fromStdString(core::graph_reference_path(reference_))); return; }
    auto ref = reference_; ref.path = *parsed; if (changed) changed(ref);
  });
  resize(196, 114); refresh({});
}
void NodeGraphReferenceControls::resizeEvent(QResizeEvent*) {
  // An FX source has no Mode: the picker moves up to the top.
  const int top = source_ ? 0 : 40;
  mode->setGeometry(0, 0, width(), 34); target->setGeometry(0, top, width(), 34);
  path->setGeometry(0, top + 40, width(), 34);
}
void NodeGraphReferenceControls::setSource(bool source) {
  if (source_ == source) return;
  source_ = source;
  mode->setVisible(!source);
  // In an FX source the line under the picker only names what the FX reads.
  path->setReadOnly(source);
  path->setFocusPolicy(source ? Qt::NoFocus : Qt::StrongFocus);
  path->setObjectName(source ? "nodeGraphFxSourceResolved" : "nodeGraphRelativePath");
  path->setAccessibleName(path->objectName());
  path->setToolTip(attribute_tooltip(source ? QStringLiteral("NodeGraphFxSourceResolved") : QStringLiteral("NodeGraphReferencePath")));
  if (!source) {
    target->setLabels("Object", "None", "Pick an object on the canvas or in the Object Manager, or drop one here",
                      "Clear object reference");
    target->setToolTip(attribute_tooltip(QStringLiteral("NodeGraphReferenceObject")));
  }
  resizeEvent(nullptr);
}
void NodeGraphReferenceControls::refreshSource(const QString& label, const std::optional<core::Uuid>& source,
                                               const QString& resolved) {
  setSource(true);
  target->setLabels(label, "None", "Pick an object on the canvas or in the Object Manager, or drop one here",
                    "Clear source");
  target->setReference(source);
  path->setVisible(true);
  path->setText(resolved);
}
void NodeGraphReferenceControls::refresh(const core::GraphObjectReference& reference) {
  setSource(false);
  const bool changed_reference = reference_ != reference;
  reference_ = reference; const QSignalBlocker block(mode);
  mode->setCurrentIndex(reference.absolute ? 1 : 0); path->setVisible(!reference.absolute);
  if (changed_reference || !path->hasFocus() || !path->isModified())
    path->setText(QString::fromStdString(core::graph_reference_path(reference)));
  // A relative reference names no object; the picker offers to pick one.
  const bool named = reference.absolute && !reference.target.empty();
  target->setReference(named ? std::optional{reference.target} : std::nullopt);
}
void NodeGraphReferenceControls::paintControl(QPainter& p) {
  resizeEvent(nullptr);
  if (!source_) {
    p.save(); p.setFont(mode->font()); static_cast<ReferenceMode*>(mode)->paint(p); p.restore();
  }
  p.save(); p.translate(target->pos()); p.setFont(target->font());
  paint_node_graph_reference_picker(p, *target); p.restore();
  if (source_ || !reference_.absolute) {
    p.save(); p.translate(path->pos()); p.setFont(path->font());
    static_cast<ReferencePath*>(path)->paint(p); p.restore();
  }
}
}
