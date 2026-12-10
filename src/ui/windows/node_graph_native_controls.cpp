#include "node_graph_native_controls.hpp"
#include "node_graph_native_row.hpp"
#include "attribute_help.hpp"
#include "collapsible_attribute_section.hpp"
#include "node_graph_surface_sections.hpp"
#include "vecto/core/graph_particles.hpp"
#include "vecto/core/graph_shader.hpp"
#include <algorithm>
#include <QtWidgets/QLabel>
#include <QtWidgets/QToolButton>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
NodeGraphNativeControls::NodeGraphNativeControls(core::EditorServices& editor, const core::PropertyGraphNode& node,
    Addresses addresses, std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent,
    const core::NativeGraphNodeType* schema) : QWidget(parent) {
  setObjectName("nodeGraphNativeControls");
  // Node cards never fill rows, labels or fold groups (src/ui/AGENTS.md, Node cards).
  setStyleSheet("QWidget#nodeGraphNativeControls,QWidget#nodeGraphPrimitiveRow,QWidget#attributeSection,"
               "QWidget#nodeGraphSectionBody,QLabel,QCheckBox{background:transparent;}");
  auto* body = new QVBoxLayout(this); body->setContentsMargins(0, 0, 0, 0); body->setSpacing(6);
  const auto owned_schema = schema ? std::shared_ptr<const core::NativeGraphNodeType>{}
                                   : core::graph_native_type(node);
  const auto* type = schema ? schema : owned_schema.get();
  if (!type) return;
  // A Material node with several results lists its output sockets first, on the right, as
  // Blender's nodes do (graph_shader_outputs); each row's right edge holds its socket.
  for (const auto& output : core::graph_shader_outputs(node.kind)) {
    auto* row = new QLabel(QString::fromUtf8(output.label.data(), qsizetype(output.label.size())), this);
    row->setObjectName(QStringLiteral("nodeGraphShaderOutput"));
    row->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    row->setMinimumHeight(30); body->addWidget(row);
    output_rows_.emplace_back(std::string(output.id), row);
  }
  for (std::size_t port = 0; port < core::graph_native_input_count(node); ++port) {
    auto* row = new QLabel(native_input_label(node, port), this);
    row->setMinimumHeight(30); body->addWidget(row); geometry_rows_.push_back(row);
  }
  for (const auto& spec : type->properties) {
    auto* row = new NodeGraphNativeRow(editor, node, spec, type->label, addresses, changed, failed, this);
    row->starting = [this](NodeGraphNativeRow* active) {
      for (auto* other : rows_) if (other != active) other->finish();
    };
    rows_.push_back(row);
  }
  if (node.kind == core::PropertyGraphNodeKind::shader_output) addSurfaceSections(*body);
  else for (auto* row : rows_) body->addWidget(row);
  if (node.kind == core::PropertyGraphNodeKind::trim_curve || node.kind == core::PropertyGraphNodeKind::blend_geometry ||
      node.kind == core::PropertyGraphNodeKind::field || node.kind == core::PropertyGraphNodeKind::curve_map) {
    profiles_ = new NodeGraphProfileControls(editor, node, addresses, changed, failed, this); body->addWidget(profiles_);
  }
  refresh(node);
}

// The Surface Output's main inputs first, the rest in folded sections, as on its card.
void NodeGraphNativeControls::addSurfaceSections(QVBoxLayout& body) {
  std::vector<bool> placed(rows_.size());
  for (const auto& section : node_graph_surface_sections()) {
    QVBoxLayout* column = &body;
    if (!section.title.empty()) {
      const auto title = QString::fromUtf8(section.title.data(), qsizetype(section.title.size()));
      auto* content = new QWidget(this);
      content->setObjectName(QStringLiteral("nodeGraphSectionBody"));
      column = new QVBoxLayout(content);
      column->setContentsMargins(0, 0, 0, 0);
      column->setSpacing(6);
      auto* group = new CollapsibleAttributeSection(title, content, this);
      group->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
      group->setDefaultExpanded(false);
      auto* header = group->findChild<QToolButton*>("attributeSectionHeader");
      // Card titles keep their casing, as on painted cards; the inspector's headers are capitals.
      header->setText(title);
      bind_attribute_help(header, QString::fromUtf8(section.help.data(), qsizetype(section.help.size())));
      // A fold moves the sockets below it.
      connect(header, &QToolButton::toggled, this, [this] {
        layout()->activate();
        if (geometryChanged) geometryChanged();
      });
      body.addWidget(group);
      sections_.push_back(group);
    }
    for (const auto property : section.properties) {
      for (std::size_t index = 0; index < rows_.size(); ++index) {
        if (placed[index] || rows_[index]->spec().id != property) continue;
        placed[index] = true;
        column->addWidget(rows_[index]);
      }
    }
  }
  for (std::size_t index = 0; index < rows_.size(); ++index) {
    if (!placed[index]) body.addWidget(rows_[index]);
  }
}

void NodeGraphNativeControls::springSection(std::optional<QPointF> point) {
  CollapsibleAttributeSection* hovered{};
  if (point) {
    for (auto* section : sections_) {
      if (QRectF(section->mapTo(this, QPoint{}), section->size()).contains(*point)) {
        hovered = section;
        break;
      }
    }
  }
  if (hovered == sprung_) return;
  // Sections the user opened stay open; only the one opened by the drag folds again.
  if (sprung_) sprung_->setExpanded(false);
  sprung_ = hovered && !hovered->expanded() ? hovered : nullptr;
  if (sprung_) sprung_->setExpanded(true);
}

void NodeGraphNativeControls::setInputLabelsVisible(bool visible) {
  for (auto* row : geometry_rows_) row->setVisible(visible);
  for (auto& [socket, row] : output_rows_) row->setVisible(visible);
}

std::optional<QRectF> NodeGraphNativeControls::outputRect(std::string_view socket) const {
  const auto found = std::ranges::find(output_rows_, socket, &std::pair<std::string, QWidget*>::first);
  if (found == output_rows_.end() || found->second->isHidden()) return {};
  return QRectF(found->second->mapTo(this, QPoint{}), found->second->size());
}

void NodeGraphNativeControls::refresh(const core::PropertyGraphNode& node) {
  bool resized{};
  if (visibility_values_ != node.native_values) {
    visibility_values_ = node.native_values;
    const auto visible = core::graph_native_visible_properties(node);
    for (std::size_t port = 0; port < rows_.size(); ++port) {
      auto* row = rows_[port];
      const bool show = port >= visible.size() || visible[port];
      resized |= row->isHidden() == show; row->setVisible(show);
      const bool relabel = (node.kind == core::PropertyGraphNodeKind::bounds && row->spec().id == core::kGraphBoundsTop) ||
          (node.kind == core::PropertyGraphNodeKind::field && row->spec().id == core::kFieldSizeX);
      if (relabel) {
        const QString label = QString::fromStdString(native_property_label(node, row->spec()));
        row->number()->setFieldLabel(label);
        const auto owner = node.kind == core::PropertyGraphNodeKind::bounds ? QStringLiteral("Bounds") : QStringLiteral("Field");
        row->field()->setAccessibleName(owner + " · " + label);
      }
    }
    if (profiles_) profiles_->setNode(node);
  }
  refresh();
  if (resized) { layout()->activate(); if (geometryChanged) geometryChanged(); }
}

std::optional<QRectF> NodeGraphNativeControls::inputRect(std::size_t port, bool wired) const {
  const QWidget* row{};
  if (port < geometry_rows_.size()) row = geometry_rows_[port];
  else if (port - geometry_rows_.size() < rows_.size()) row = rows_[port - geometry_rows_.size()];
  if (!row || row->isHidden()) return {};
  for (const auto* section : sections_) {
    if (section->expanded() || !section->isAncestorOf(row)) continue;
    // A folded section hides its sockets; a wired one keeps its wire, drawn to the header.
    if (!wired) return {};
    const auto* header = section->findChild<QToolButton*>("attributeSectionHeader");
    return QRectF(QPointF(section->mapTo(this, QPoint{}).x(), header->mapTo(this, QPoint{}).y()),
                  QSizeF(section->width(), header->height()));
  }
  return QRectF(row->mapTo(this, QPoint{}), row->size());
}
void NodeGraphNativeControls::refresh() {
  for (auto* row : rows_) row->refresh();
  if (profiles_) profiles_->refresh();
}
}
