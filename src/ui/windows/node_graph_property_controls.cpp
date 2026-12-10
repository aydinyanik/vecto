#include "node_graph_property_controls.hpp"
#include "ui_theme.hpp"
#include <QtGui/QPainter>
#include <QtWidgets/QStyleOptionToolButton>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
namespace {
bool initially_expanded(const std::vector<core::GraphWriteProperty>& specs, const std::string& name) {
  return std::ranges::all_of(specs, [&](const auto& s) { return s.group == name; }) || name == "Transform" ||
      name == "Shape" || name == "Text" || name == "Hit" || name == "Stroke" || name == "Field" || name == "Geometry";
}
}

QString NodeGraphPropertyControls::styleRules() {
  return "QWidget{background:transparent;}"
      "QToolButton#attributeSectionHeader:focus{background:rgba(255,255,255,12);}";
}
NodeGraphPropertyControls::NodeGraphPropertyControls(QWidget* parent, bool card_interior)
  : QWidget(parent) {
  setObjectName("nodeGraphPropertyControls");
  setStyleSheet(styleRules());
  auto* body = new QVBoxLayout(this); body->setContentsMargins(card_interior ? 12 : 0, 0, card_interior ? 12 : 0, 0); body->setSpacing(6);
  if (card_interior) setProperty("attributeDividerInset", 1);
}

void NodeGraphPropertyControls::refresh(std::vector<core::GraphWriteProperty> specs, const core::PropertyGraphNode& node,
             const std::set<std::string>& connected_outputs) {
  const bool write = node.kind == core::PropertyGraphNodeKind::write_property;
  for (std::size_t port = 0; port < node.input_properties.size(); ++port)
    if (core::graph_input(node, port) && std::ranges::find(specs, node.input_properties[port], &core::GraphWriteProperty::id) == specs.end()) {
      // A connected single-component write (Position X) shows beside its grouped Vec2D socket.
      if (auto component = write ? core::graph_socket_property(specs, node.input_properties[port]) : std::nullopt) {
        specs.push_back(std::move(*component)); continue;
      }
      core::GraphWriteProperty missing{node.input_properties[port], "Unavailable · " + node.input_properties[port]};
      missing.group = "Unavailable"; specs.push_back(std::move(missing));
    }
  if (specs_ != specs) {
    std::map<std::string, bool> expanded;
    for (const auto& [name, group] : groups_) expanded[name] = group.section->expanded();
    temporary_.clear(); groups_.clear(); rows_.clear();
    while (auto* item = layout()->takeAt(0)) { delete item->widget(); delete item; }
    specs_ = std::move(specs);
    // Main fields are always first, irrespective of catalog registration order.
    for (const auto& name : {"Transform", "Shape", "Text"}) createGroup(name, expanded);
    for (const auto& spec : specs_) {
      createGroup(spec.group, expanded);
      const auto& group = groups_.at(spec.group);
      const auto make = [&](QWidget* parent, QVBoxLayout* target, const QString& prefix) {
        auto* label = new QLabel(parent); label->setMinimumHeight(28);
        label->setObjectName(prefix + QString::fromStdString(spec.id));
        label->setText(QString::fromStdString(spec.label));
        label->setToolTip(QString::fromStdString(spec.id) + "\n" + QString::fromUtf8(core::graph_property_type(spec).data())); target->addWidget(label); return label;
      };
      auto* linked = make(group.links, group.linked_rows, "nodeGraphLinkedProperty."); linked->hide();
      rows_[spec.id] = {make(group.rows->parentWidget(), group.rows, "nodeGraphProperty."), linked, false};
    }
    refresh_themed_widget(*this);
  }
  for (const auto& spec : specs_) {
    auto& row = rows_.at(spec.id);
    row.connected = write ? core::graph_input(node, core::graph_property_port(node, spec.id)).has_value() : connected_outputs.contains(spec.id);
    const auto alignment = (write ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignVCenter;
    row.normal->setAlignment(alignment); row.linked->setAlignment(alignment);
  }
  updateLinks(); relayout();
}

std::optional<QRectF> NodeGraphPropertyControls::socketRect(std::string_view id) const {
  const auto at = rows_.find(std::string(id)); if (at == rows_.end()) return {};
  const auto* row = at->second.linked->isVisibleTo(this) ? at->second.linked : at->second.normal;
  if (!row->isVisibleTo(this)) return {};
  return QRectF(row->mapTo(this, QPoint{}), row->size());
}

void NodeGraphPropertyControls::setInspection(std::string_view id, const std::optional<core::GraphValue>& value) {
  const auto at = rows_.find(std::string(id)); if (at == rows_.end()) return;
  const auto spec = std::ranges::find(specs_, id, &core::GraphWriteProperty::id);
  const auto type = spec == specs_.end() ? QString{} : "\n" + QString::fromUtf8(core::graph_property_type(*spec).data());
  const auto text = QString::fromUtf8(id.data(), id.size()) + type + (value ? "\n" + QString::fromStdString(core::graph_value_text(*value)) : "\nUnavailable");
  at->second.normal->setToolTip(text); at->second.linked->setToolTip(text);
}

void NodeGraphPropertyControls::hoverConnection(std::optional<QPointF> point) {
  for (auto i = temporary_.begin(); i != temporary_.end();) {
    auto* group = i->data();
    if (!group || !point || !bounds(*group).contains(*point)) {
      if (group) group->setExpanded(false); i = temporary_.erase(i);
    } else ++i;
  }
  if (point) for (const auto& [name, group] : groups_)
    if (!group.section->expanded() && bounds(*group.section).contains(*point)) {
      group.section->setExpanded(true); temporary_.push_back(group.section); break;
    }
  updateLinks(); relayout();
}

bool NodeGraphPropertyControls::event(QEvent* event) {
  const bool handled = QWidget::event(event);
  if (event->type() == QEvent::LayoutRequest && !pending_) {
    pending_ = true; QTimer::singleShot(0, this, [this] { pending_ = false; updateLinks(); relayout(); });
  }
  return handled;
}

void NodeGraphPropertyControls::createGroup(const std::string& name, const std::map<std::string, bool>& expanded) {
  if (groups_.contains(name) || std::ranges::none_of(specs_, [&](const auto& s) { return s.group == name; })) return;
  auto* contents = new QWidget(this); auto* rows = new QVBoxLayout(contents);
  rows->setContentsMargins(0, 0, 0, 0); rows->setSpacing(2);
  auto* group = new CollapsibleAttributeSection(QString::fromStdString(name), contents, this);
  group->setObjectName("nodeGraphGroup." + QString::fromStdString(name));
  // A node's only group (a tag property node) opens; it is the node's whole content.
  group->setExpanded(expanded.contains(name) ? expanded.at(name) : initially_expanded(specs_, name));
  auto* linked = new QWidget(group); auto* linked_rows = new QVBoxLayout(linked);
  linked_rows->setContentsMargins(0, 0, 0, 0); linked_rows->setSpacing(2); linked->hide();
  // Keep connected folded rows below their own header, before the section's stretch.
  static_cast<QVBoxLayout*>(group->layout())->insertWidget(3, linked, 0, Qt::AlignTop);
  // Layouts show new children of a visible card only on a queued event; show
  // the section now so socket positions are valid as soon as refresh returns.
  layout()->addWidget(group); group->show(); groups_[name] = {group, linked, rows, linked_rows};
  connect(group->findChild<QToolButton*>("attributeSectionHeader"), &QToolButton::toggled, this,
      [this] { updateLinks(); relayout(); });
}

QRectF NodeGraphPropertyControls::bounds(const QWidget& group) const { return QRectF(group.mapTo(this, QPoint{}), group.size()).adjusted(-20, 0, 20, 0); }

void NodeGraphPropertyControls::updateLinks() {
  for (auto& [id, row] : rows_) row.linked->setVisible(row.connected && !row.normal->isVisibleTo(this));
  for (const auto& [name, group] : groups_) {
    bool linked{};
    for (int row = 0; row < group.linked_rows->count(); ++row)
      linked |= !group.linked_rows->itemAt(row)->widget()->isHidden();
    group.links->setVisible(linked);
  }
}

void NodeGraphPropertyControls::relayout() { layout()->activate(); updateGeometry(); if (geometryChanged) geometryChanged(); }

NodeGraphPropertyView NodeGraphPropertyControls::viewState() const {
  NodeGraphPropertyView view;
  for (const auto& [name, group] : groups_) {
    view.expanded[name] = group.section->expanded();
    if (std::ranges::any_of(temporary_, [&](const auto& section) { return section.data() == group.section; })) view.temporary.insert(name);
  }
  return view;
}
void NodeGraphPropertyControls::restoreView(const NodeGraphPropertyView& view) {
  temporary_.clear();
  for (const auto& [name, group] : groups_) {
    const auto at = view.expanded.find(name);
    group.section->setExpanded(at != view.expanded.end() ? at->second : initially_expanded(specs_, name));
    if (view.temporary.contains(name)) temporary_.push_back(group.section);
  }
  updateLinks(); relayout();
}
void NodeGraphPropertyControls::paintControl(QPainter& painter) {
  for (auto* widget : findChildren<QWidget*>()) {
    if (!widget->isVisibleTo(this)) continue;
    // The live divider extends through the host's margins with a queued overlay.
    // Paint that same shared style synchronously from its layout placeholder.
    if (property("attributeDividerInset").isValid() && widget->objectName() == "attributeSectionDivider") {
      if (widget->parentWidget() == this) continue;
      painter.save(); painter.translate(1, widget->mapTo(this, QPoint{}).y());
      QStyleOption option; option.initFrom(widget); option.rect = {0, 0, width() - 2, 2};
      widget->style()->drawPrimitive(QStyle::PE_Widget, &option, &painter, widget); painter.restore(); continue;
    }
    painter.save(); painter.translate(widget->mapTo(this, QPoint{})); painter.setFont(widget->font());
    if (widget->testAttribute(Qt::WA_StyledBackground)) {
      QStyleOption background; background.initFrom(widget);
      widget->style()->drawPrimitive(QStyle::PE_Widget, &background, &painter, widget);
    }
    if (auto* button = qobject_cast<QToolButton*>(widget)) {
      QStyleOptionToolButton option; option.initFrom(button); option.rect = button->rect();
      option.text = button->text(); option.icon = button->icon(); option.iconSize = button->iconSize();
      option.toolButtonStyle = button->toolButtonStyle(); option.arrowType = button->arrowType();
      if (button->isChecked()) option.state |= QStyle::State_On;
      option.state &= ~(QStyle::State_MouseOver | QStyle::State_HasFocus);
      button->style()->drawComplexControl(QStyle::CC_ToolButton, &option, &painter, button);
    } else if (auto* label = qobject_cast<QLabel*>(widget)) {
      painter.setPen(label->palette().color(QPalette::WindowText)); painter.drawText(label->contentsRect(), label->alignment(), label->text());
    } else if (auto* frame = qobject_cast<QFrame*>(widget); frame && frame->frameShape() == QFrame::HLine) {
      QStyleOptionFrame option; option.initFrom(frame); option.rect = frame->rect(); option.frameShape = frame->frameShape();
      option.lineWidth = frame->lineWidth(); option.midLineWidth = frame->midLineWidth(); option.state |= QStyle::State_Sunken;
      frame->style()->drawControl(QStyle::CE_ShapedFrame, &option, &painter, frame);
    }
    painter.restore();
  }
}

}  // namespace vecto::ui::windows
