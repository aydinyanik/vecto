#include "fx_graph_controls.hpp"

#include "attribute_group_header.hpp"
#include "attribute_tooltips.hpp"
#include "node_graph_native_controls.hpp"
#include "node_graph_native_row.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>

namespace vecto::ui::windows {
namespace {

// A control's field: its name, value, range and scrub step.
core::NativeGraphProperty control_field(const core::GraphSocketDefinition& control) {
  const double step = control.type == core::GraphSocketType::integer ? 1.0 : 0.1;
  return {"socket." + control.id.text(), control.name, control.initial, control.choices, control.minimum,
          control.maximum, step};
}

// A mode token as the inspector names it: "color_dodge" reads "Color Dodge".
QString choice_label(QString token) {
  token.replace('_', ' ');
  bool capital = true;
  for (auto& c : token) {
    if (capital && c.isLetter()) c = c.toUpper();
    capital = c == ' ';
  }
  return token;
}

}  // namespace

FxGraphControls::FxGraphControls(core::EditorServices& editor, Targets targets, std::function<void()> changed,
                                 std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), targets_(std::move(targets)), changed_(std::move(changed)),
      failed_(std::move(failed)) {
  setObjectName(QStringLiteral("FxGraphControls"));
  body_ = new QVBoxLayout(this);
  body_->setContentsMargins(0, 0, 0, 0);
  body_->setSpacing(5);
  body_->addWidget(new AttributeGroupTitle(QStringLiteral("Controls"), this));
  hint_ = new QLabel(QStringLiteral("No controls. In the graph, drag + Control from the Input node onto an FX node "
                                    "and pick a parameter, or onto a value node's input, to show it here."),
                     this);
  hint_->setObjectName(QStringLiteral("FxGraphControlsHint"));
  hint_->setWordWrap(true);
  hint_->setToolTip(attribute_tooltip(QStringLiteral("FxGraphControls")));
  body_->addWidget(hint_);
}

std::vector<core::AnimationPropertyAddress> FxGraphControls::addresses(std::string_view field) const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto& document = editor_.session.document();
  const auto id = field.substr(field.find('.') + 1);
  const auto first = std::ranges::find(schema_, id, [](const auto& control) { return control.id.text(); });
  if (first == schema_.end()) return result;
  for (const auto& target : targets_()) {
    const auto* graph = core::node_graph(document, core::NodeGraphRef{target.definition, target.effect});
    const auto* input = graph ? core::fx_graph_input_node(*graph) : nullptr;
    if (!input) continue;
    // The first graph's control itself; in other graphs, the control with its name and type.
    const auto same = std::ranges::find_if(graph->group_inputs, [&](const core::GraphSocketDefinition& control) {
      return control.id == first->id || (control.name == first->name && control.type == first->type);
    });
    if (same == graph->group_inputs.end()) continue;
    result.push_back({target.definition,
                      core::graph_parameter_property(target.effect, input->id, "socket." + same->id.text())});
  }
  return result;
}

void FxGraphControls::refresh() {
  const auto targets = targets_();
  const auto* graph = targets.empty() ? nullptr
                                      : core::node_graph(editor_.session.document(),
                                                         core::NodeGraphRef{targets.front().definition, targets.front().effect});
  const auto controls = graph ? graph->group_inputs : std::vector<core::GraphSocketDefinition>{};
  if (!targets.empty() && targets.front() == built_ && controls == schema_) {
    if (controls_) controls_->refresh();
    return;
  }
  built_ = targets.empty() ? core::EffectSelection{} : targets.front();
  schema_ = controls;
  rebuild();
}

void FxGraphControls::rebuild() {
  if (controls_) {
    controls_->deleteLater();
    controls_ = nullptr;
  }
  hint_->setVisible(schema_.empty());
  if (schema_.empty()) return;
  const auto* graph = core::node_graph(editor_.session.document(), core::NodeGraphRef{built_.definition, built_.effect});
  const auto* input = graph ? core::fx_graph_input_node(*graph) : nullptr;
  if (!input) return;
  core::NativeGraphNodeType fields{"fx_graph", "Controls", {}};
  for (const auto& control : schema_) fields.properties.push_back(control_field(control));
  controls_ = new NodeGraphNativeControls(
      editor_, *input, [this](std::string_view field) { return addresses(field); }, changed_, failed_, this, &fields);
  controls_->setObjectName(QStringLiteral("FxGraphControlFields"));
  // Each field explains what a control is; the tooltip title names it.
  const auto help = attribute_tooltip(QStringLiteral("FxGraphControl"));
  for (auto* child : controls_->findChildren<QWidget*>())
    if (auto* row = dynamic_cast<NodeGraphNativeRow*>(child); row && row->field()) {
      row->field()->setToolTip(help);
      // Mode controls list the FX's mode tokens; show them by name.
      if (auto* combo = qobject_cast<QComboBox*>(row->field()))
        for (int i = 0; i < combo->count(); ++i) combo->setItemText(i, choice_label(combo->itemData(i).toString()));
    }
  body_->addWidget(controls_);
  controls_->refresh();
}

}  // namespace vecto::ui::windows
