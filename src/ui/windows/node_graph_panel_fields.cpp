#include "node_graph_panel_fields.hpp"
#include "node_graph_panel.hpp"
#include "motion_path_ui_event_trace.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
void NodeGraphPanelFields::refresh(NodeGraphPanel& panel) {
  MotionPathUiStageScope stage("node_cards.fields");
  auto& editor_ = panel.editor_;
  auto& current_ = panel.current_;
  auto* canvas_ = panel.canvas_;
  auto* viewer_ = panel.viewer_;
  auto& inspection_cache_ = panel.inspection_cache_;
  const auto parameterAddresses = [&](const core::Uuid& id, std::string_view field) { return panel.parameterAddresses(id, field); };
  panel.refreshing_ = true;
  if (editor_.node_graphs.graph_viewport_preview()) panel.updateViewportPreview();
  const auto* graph = current_ ? core::node_graph(editor_.session.document(), *current_) : nullptr;
  if (graph) {
    const auto owner = core::graph_authored_ref(editor_.session.document(), *current_).owner;
    std::optional<bool> owner_editable;
    const NodeGraphCardSamples samples{core::node_graph(editor_.session.displayed_document(), *current_), owner, &owner_editable};
    QString address_key = QString::fromStdString(owner.text() + graph->id.text());
    address_key += QString::number(editor_.session.document_session_generation()) + "/" + QString::number(editor_.session.document_restore_generation());
    address_key += QString::fromStdString(editor_.session.active_artboard_id().text());
    for (const auto& id : current_->path) address_key += QString::fromStdString(id.text());
    for (const auto& id : canvas_->selectedNodes()) address_key += QString::fromStdString(id.text());
    for (const auto& node : (samples.graph ? samples.graph : graph)->nodes) {
      address_key += QString::fromStdString(node.id.text() + node.settings_source.text() + node.native_type) + QString::number(int(node.kind));
      for (std::size_t port = 0; port < core::graph_input_count(node); ++port)
        if (const auto input = core::graph_input(node, port)) address_key += QString::number(port) + QString::fromStdString(input->text());
      for (const auto& property : node.input_properties) address_key += "/" + QString::fromStdString(property);
    }
    for (const auto& node : graph->nodes) if (auto* card = canvas_->nodeCard(node.id); card && card->painted)
      card->painted->refreshValues(editor_, [&](std::string_view field) { return panel.cardAddresses(node.id, field); }, address_key, samples);
  }
  if (canvas_->nativeEditor()) canvas_->nativeEditor()->refresh();
  stage.next("node_cards.proxy_fields");
  if (graph) for (const auto& node : graph->nodes) if (auto* card = canvas_->nodeWidget(node.id)) {
    card->refreshReference(editor_.session.displayed_document(), current_->owner);
    if (card->refreshNoise) card->refreshNoise();
    if (card->refreshVector) card->refreshVector();
    if (!core::graph_is_native(node.kind) && node.kind != core::PropertyGraphNodeKind::output_geometry) card->setInspection({});
    for (std::size_t port = 0; port < card->fields().size(); ++port) if (auto* row = card->fields()[port]) {
      const auto addresses = panel.valueAddresses(node.id, port); auto* field = row->editor();
      field->setEnabled(!addresses.empty() && std::ranges::all_of(addresses, [&](const auto& a) { return core::animation_component_editable(editor_.session.document(), a); }));
      show_component_numeric_mixed(*field, editor_.session.displayed_document(), addresses); card->animation[port]->refresh();
    }
    for (std::size_t port = 0; port < card->booleans.size(); ++port) if (auto* field = card->booleans[port]) {
      const auto addresses = parameterAddresses(node.id, "boolean." + std::to_string(port));
      std::optional<bool> first; bool mixed{};
      for (const auto& address : addresses) if (const auto value = core::animation_base_value(editor_.session.displayed_document(), address.owner, address.property)) {
        const bool v = std::get<bool>(*value); mixed |= first && *first != v; if (!first) first = v;
      }
      const QSignalBlocker block(field); field->setCheckState(mixed ? Qt::PartiallyChecked : first.value_or(false) ? Qt::Checked : Qt::Unchecked);
      field->setEnabled(!addresses.empty() && std::ranges::all_of(addresses, [&](const auto& a) { return core::animation_component_editable(editor_.session.document(), a); }));
      card->booleanAnimation[port]->refresh();
    }
    const auto refreshMode = [&](QComboBox* field, AnimationKeyButton* key, const char* property) {
      if (!field) return;
      const auto addresses = parameterAddresses(node.id, property);
      std::optional<std::string> first; bool mixed{};
      for (const auto& address : addresses) if (const auto value = core::animation_base_value(editor_.session.displayed_document(), address.owner, address.property)) {
        auto v = std::get<std::string>(*value);
        if (field == card->directionField && v != "write_property") v = "read_animated";
        mixed |= first && *first != v; if (!first) first = v;
      }
      const QSignalBlocker block(field); field->setCurrentIndex(mixed || !first ? -1 : field->findData(QString::fromStdString(*first)));
      field->setEnabled(!addresses.empty() && std::ranges::all_of(addresses, [&](const auto& a) { return core::animation_component_editable(editor_.session.document(), a); }));
      key->refresh();
    };
    refreshMode(card->enumField, card->enumAnimation, "enum");
    refreshMode(card->modeField, card->modeAnimation, "mode");
    refreshMode(card->directionField, card->directionAnimation, "mode");
    for (std::size_t port = 0; port < card->strings.size(); ++port) if (auto* field = card->strings[port]) {
      const auto addresses = parameterAddresses(node.id, "string." + std::to_string(port));
      std::optional<std::string> first; bool mixed{};
      for (const auto& address : addresses) if (const auto value = core::graph_parameter_base(editor_.session.displayed_document(), address.owner, address.property)) {
        const auto& v = std::get<std::string>(*value); mixed |= first && *first != v; if (!first) first = v;
      }
      const auto shown = mixed || !first ? QString{} : QString::fromStdString(*first);
      const QSignalBlocker block(field);
      if (!field->hasFocus() || !field->isModified() || field->property("vectoGraphShownText").toString() != shown || field->property("vectoMixed").toBool() != mixed)
        field->setText(shown);
      field->setProperty("vectoGraphShownText", shown); field->setProperty("vectoMixed", mixed);
      field->setPlaceholderText(mixed ? QStringLiteral("—") : QString{});
      field->setEnabled(!addresses.empty() && std::ranges::all_of(addresses, [&](const auto& a) { return core::animation_component_editable(editor_.session.document(), a); }));
      card->stringAnimation[port]->refresh();
    }
  }
  panel.enabled_key_->refresh();
  std::vector<core::GraphDiagnostic> diagnostics;
  std::vector<core::GraphNodeRef> inspected;
  // An instance tag opens its source graph, but inspects the selected instance.
  auto shown = current_; const auto selected = editor_.session.selection().primary;
  if (const auto* object = graph && selected && *selected != current_->owner ? editor_.session.document().object_of(*selected) : nullptr)
    if (const auto at = std::ranges::find_if(object->node_graphs, [&](const auto& tag) { return tag.enabled && tag.instance_owner == current_->owner && tag.instance_tag == current_->tag; }); at != object->node_graphs.end()) shown = core::NodeGraphRef{*selected, at->id, current_->path};
  // An FX Graph's value nodes evaluate once for each object carrying its Style: inspect the
  // selected object, else the first one (docs/features/fx-graph.md, section 15). Its image
  // nodes have no CPU values; without a driven parameter nothing is evaluated.
  const bool fx = graph && panel.fxGraph();
  if (fx) {
    std::optional<core::NodeGraphRef> object;
    core::visit_driven_fx_graphs(editor_.session.document(), [&](const core::Uuid& owner,
        const core::StyleDefinitionIntent& definition, const core::EffectEntry& effect) {
      if (definition.id != current_->owner || effect.id != current_->tag) return;
      if (!object || (selected && owner == *selected)) object = core::NodeGraphRef{owner, effect.id};
    });
    shown = object;
  }
  const auto inspectable = [&](const core::Uuid& id) {
    const auto* node = fx ? core::graph_node(*graph, id) : nullptr;
    return !fx || (node && core::fx_graph_value_node(node->kind));
  };
  if (graph && shown) for (const auto& id : canvas_->selectedNodes()) {
    if (!inspectable(id)) continue;
    if (const auto* card = canvas_->nodeCard(id)) for (const auto& socket : card->outputSockets()) inspected.push_back({*shown, id, socket});
  }
  // Wired settings govern native field visibility even on unselected cards.
  if (graph && shown) for (const auto& node : graph->nodes) if (core::graph_is_native(node.kind))
    for (std::size_t port = core::graph_native_input_count(node); port < core::graph_input_count(node); ++port)
      if (const auto source = core::graph_input(node, port)) inspected.push_back({*shown, *source, std::string(core::graph_input_output(node, port))});
  const auto& sampled = editor_.node_graphs.graph_evaluation();
  std::optional<core::GraphEvaluation> supplemental;
  if (graph && (viewer_->hasLoopPreview() || std::ranges::any_of(inspected, [&](const auto& request) {
        return std::ranges::none_of(sampled.order, [&](const auto& entry) {
          return entry.graph == request.graph && entry.node == request.node && entry.socket == request.socket;
        });
      }))) {
    auto pre_graph = editor_.session.document();
    core::apply_animation_samples(pre_graph, core::sample_animation_frame(pre_graph, editor_.timeline.current_frame(), true),
        pre_graph.mutation_revision(), {});
    supplemental = core::evaluate_node_graphs(pre_graph, editor_.timeline.current_frame(), &editor_.session.document(), &inspection_cache_, inspected,
        {}, {}, editor_.frame.image_resolver(), editor_.frame.sound_audio_resolver(), viewer_->iteration());
  } else inspection_cache_ = {};
  const auto& evaluation = supplemental ? *supplemental : sampled;
  viewer_->refresh(shown, current_ ? core::node_graph(editor_.session.displayed_document(), *current_) : nullptr, evaluation);
  if (graph) for (const auto& node : graph->nodes)
    if (!shown || std::ranges::none_of(evaluation.order, [&](const auto& entry) { return entry.graph == *shown && entry.node == node.id; }))
      if (auto* card = canvas_->nodeCard(node.id)) card->setInspection({});
  if (graph && shown) for (const auto& node : graph->nodes) if (auto* card = canvas_->nodeCard(node.id); card && (card->painted || (card->widget && card->widget->refreshPrimitive))) {
    auto effective = card->node();
    for (std::size_t index = 0; index < effective.native_values.size(); ++index) {
      const auto port = index + core::graph_native_input_count(effective);
      if (const auto source = core::graph_input(effective, port)) {
        const auto value = std::ranges::find_if(evaluation.order, [&](const auto& entry) {
          return entry.graph == *shown && entry.node == *source && entry.socket == core::graph_input_output(effective, port);
        });
        if (value != evaluation.order.end() && value->value) std::visit([&](const auto& v) {
          if constexpr (std::is_constructible_v<core::AnimationValue, decltype(v)>)
            if (core::AnimationValue{v}.index() == effective.native_values[index].index()) effective.native_values[index] = v;
        }, *value->value);
      }
    }
    if (card->painted) card->painted->effectiveInputs(effective);
    else card->widget->refreshPrimitive(effective);
  }
  if (graph && shown) for (const auto& diagnostic : evaluation.diagnostics)
    if (diagnostic.graph == *shown) diagnostics.push_back(diagnostic);
  for (const auto& entry : evaluation.order) {
    // An FX node's parameter writes share its id: only value nodes show a value.
    if (!shown || entry.graph != *shown || !inspectable(entry.node)) continue;
    if (auto* card = canvas_->nodeCard(entry.node)) card->setInspection(entry.value, entry.socket);
    if (canvas_->nativeEditor() && canvas_->nativeEditor()->node() == entry.node)
      canvas_->nativeEditor()->setInspection(entry.socket, entry.value);
  }
  canvas_->setDiagnostics(std::move(diagnostics)); panel.refreshing_ = false;
}
}
