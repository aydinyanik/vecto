#include "rasterize_attribute_controls.hpp"

#include "attribute_help.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {

RasterizeAttributeControls::RasterizeAttributeControls(core::EditorServices& editor, SelectionProvider selected,
                                                       std::function<void()> changed,
                                                       std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent),
      editor_(editor),
      selected_(std::move(selected)),
      changed_(std::move(changed)),
      failed_(std::move(failed)) {
  setObjectName(QStringLiteral("RasterizeAttributeControls"));
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  auto* row = new QHBoxLayout;
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(5);
  name_ = new QLineEdit(this);
  name_->setObjectName(QStringLiteral("rasterize_attribute.name"));
  name_->setAccessibleName(QStringLiteral("Attribute"));
  name_->setMaxLength(static_cast<int>(core::kGraphStringLimit));
  bind_attribute_help(name_, QStringLiteral("NodeGraphRasterizeAttributeName"));
  auto* caption = new QLabel(QStringLiteral("Attribute"), this);
  caption->setBuddy(name_);
  row->addWidget(caption);
  row->addWidget(name_, 1);
  layout->addLayout(row);
  connect(name_, &QLineEdit::editingFinished, this, [this] {
    if (!name_->isModified()) return;
    name_->setModified(false);
    set_name(name_->text().toStdString());
  });
  hide();
}

void RasterizeAttributeControls::setEffect(const core::EffectEntry* effect) {
  active_ = effect && effect->type == core::EffectType::rasterize_attribute;
  setVisible(active_);
  if (active_) refresh();
}

std::vector<RasterizeAttributeControls::Target> RasterizeAttributeControls::targets() const {
  std::vector<Target> result;
  const auto& document = editor_.session.displayed_document();
  for (const auto& target : selected_(core::EffectType::rasterize_attribute)) {
    const auto* graph = core::graph_effect_tag(document, target.definition, target.effect);
    const auto* node = graph ? core::graph_node(*graph, target.effect) : nullptr;
    if (!node || node->kind != core::PropertyGraphNodeKind::fx_rasterize) continue;
    if (std::ranges::any_of(result, [&](const Target& kept) { return kept.node == node->id; })) continue;
    result.push_back({core::NodeGraphRef{target.definition, graph->id}, node->id,
                      std::string(core::rasterize_attribute_name(*node))});
  }
  return result;
}

void RasterizeAttributeControls::set_name(const std::string& name) {
  const auto entries = targets();
  if (entries.empty()) return;
  if (!core::valid_graph_string(name)) {
    failed_(QStringLiteral("That attribute name is too long."));
    refresh();
    return;
  }
  const bool grouped = entries.size() > 1;
  if (grouped && !editor_.session.begin_transaction("Edit Rasterize Attribute").ok) return;
  core::ActionResult result{true, {}};
  for (const auto& target : entries) {
    if (target.name == name) continue;
    const auto* graph = core::node_graph(editor_.session.document(), target.graph);
    if (!graph) continue;
    auto replacement = *graph;
    auto* node = core::graph_node(replacement, target.node);
    if (!node) continue;
    node->string_values[0] = name;
    result = editor_.node_graphs.replace_node_graph(target.graph, std::move(replacement));
    if (!result.ok) break;
  }
  if (grouped) {
    if (result.ok) result = editor_.session.commit_transaction();
    else (void)editor_.session.cancel_transaction();
  }
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void RasterizeAttributeControls::refresh() {
  if (!active_ || name_->hasFocus()) return;
  const auto entries = targets();
  if (entries.empty()) return;
  const auto& first = entries.front().name;
  const bool mixed = std::ranges::any_of(entries, [&](const Target& target) { return target.name != first; });
  const QSignalBlocker blocker(name_);
  name_->setText(mixed ? QString() : QString::fromStdString(first));
  name_->setPlaceholderText(mixed ? QString(QChar(0x2014)) : QString());
  name_->setProperty("vectoMixed", mixed);
}

}  // namespace vecto::ui::windows
