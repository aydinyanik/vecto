#include "node_graph_node_attributes.hpp"
#include "data_cell_fields.hpp"
#include "shader_ramp_controls.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "material_texture_source.hpp"
#include "file_browser_dialog.hpp"

#include "attribute_group_header.hpp"
#include "canonical_noise_remap_control.hpp"
#include "effector_assignment_controls.hpp"
#include "node_graph_card_paint.hpp"
#include "node_graph_card_schema.hpp"
#include "node_graph_native_controls.hpp"
#include "node_graph_list_rows.hpp"
#include "node_graph_native_row.hpp"
#include "node_graph_node_addresses.hpp"
#include "node_graph_noise_rows.hpp"
#include "node_graph_reference_controls.hpp"
#include "node_graph_socket_rows.hpp"
#include "node_graph_vector_controls.hpp"
#include "track_constraint_controls.hpp"
#include "tracking_field_link.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_shader.hpp"
#include "vecto/core/material_commands.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_graph_lists.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/node_graph_tracking.hpp"

#include <QtCore/QTimer>
#include <QtCore/QPointer>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <array>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
namespace {
using K = core::PropertyGraphNodeKind;

bool native_settings(K kind) {
  return core::graph_is_native(kind) || kind == K::curve_map;
}

// Nodes whose Attributes page lists their card's own row model (MAT-010b2).
bool card_row_settings(K kind) {
  return kind == K::noise || core::graph_is_list(kind) || node_graph_socket_card(kind);
}

// One entry of a card's row model as Attributes shows it.
struct CardEntry final {
  enum class Kind : std::uint8_t { title, row, remap, reference, track, data };
  Kind kind{Kind::row};
  core::NativeGraphProperty spec;
  // A title's text, or a row's help (its socket's) when the row's own help is not enough.
  QString text;
};

// A fold group's title: nested groups name their parent ("Group › Subgroup").
QString group_title(const NodeGraphNoiseRow& row) {
  const auto label = QString::fromStdString(row.spec.label);
  return row.group.empty() ? label : QString::fromStdString(row.group) + QStringLiteral(" \u203a ") + label;
}

// The settings a card of `node` lists, in card order, every fold group open. Wired sockets,
// list structure rows (Add) and the card's Property sockets list are left out; a reference or
// query node's Reference or Track shows its picker.
std::vector<CardEntry> card_entries(const core::Document& document, const core::NodeGraphRef& graph,
                                    const core::PropertyGraphNode& node) {
  using E = CardEntry::Kind;
  using R = NodeGraphNoiseRow::Kind;
  std::vector<CardEntry> entries;
  if (node.kind == K::noise || core::graph_is_list(node.kind)) {
    const bool noise = node.kind == K::noise;
    // A Material graph's Noise samples its Position socket, so its 2D Sample rows are left out.
    const bool material = document.surface_materials.graph(graph.owner) != nullptr;
    const auto rows = noise ? node_graph_noise_rows(node, {}, material) : node_graph_list_rows(node, {});
    for (const auto& row : rows) {
      if (row.kind == R::group && row.spec.id != kNodeGraphListAdd) entries.push_back({E::title, row.spec, group_title(row)});
      else if (row.kind == R::remap) entries.push_back({E::remap, row.spec, {}});
      // A list item's rows follow its settings' visibility; a Noise row lists every setting
      // its family uses, folded on the card or not.
      else if (row.kind == R::field && (noise || row.shown)) entries.push_back({E::row, row.spec, {}});
    }
    return entries;
  }
  const auto sockets = node_graph_socket_rows(document, node, graph.owner, graph.tag);
  for (auto& [spec, port] : node_graph_socket_card_rows(node, sockets)) {
    if (spec.id == "@reference" || spec.id == "@track") {
      entries.push_back({spec.id == "@track" ? E::track : E::reference, std::move(spec), {}});
      continue;
    }
    if (spec.id == kNodeGraphDataCell) {
      entries.push_back({E::data, std::move(spec), {}});
      continue;
    }
    if (spec.id.starts_with('@') && !node_graph_structure_row(spec.id)) continue;
    // A Write node's mode is its Direction, as on the card.
    if (spec.id == "mode" && node.kind == K::write_property) continue;
    const auto help = port && *port < sockets.inputs.size() ? node_graph_socket_help(sockets.inputs[*port]) : QString{};
    entries.push_back({E::row, std::move(spec), help});
  }
  return entries;
}

const core::PropertyGraphNode* shown_node(core::EditorServices& editor, const core::GraphNodeSelection& selection) {
  const auto* graph = core::node_graph(editor.session.displayed_document(), selection.graph);
  return graph ? core::graph_node_settings(*graph, selection.nodes.front()) : nullptr;
}
}  // namespace

bool graph_node_settings_in_attributes(core::PropertyGraphNodeKind kind) {
  // Reference and query nodes pick their object with the shared picker (owner, 2026-11-14), not
  // the selection: selecting a graph node makes its owner the primary selection.
  // Material graph nodes keep their settings on their cards too, and their Source, file path,
  // Reload and Calculate show in Attributes (shader-graph.md 10.2).
  return (painted_card_kind(kind) && !core::graph_member_node(kind)) || core::graph_is_shader(kind);
}

bool graph_node_card_compact(core::PropertyGraphNodeKind kind) {
  // Only painted cards turn compact.
  return painted_card_kind(kind) && !core::graph_member_node(kind);
}

bool graph_node_card_override_applies(core::PropertyGraphNodeKind kind) {
  return graph_node_card_compact(kind) ||
      (core::fx_graph_member_node(kind) && kind != core::PropertyGraphNodeKind::fx_rasterize);
}

std::optional<core::GraphNodeSelection> attribute_graph_nodes(core::EditorServices& editor) {
  const auto& selection = editor.session.selected_graph_nodes();
  // In both Node settings modes (owner, 2026-11-14): the preference only decides whether cards
  // show their rows.
  if (!selection || selection->nodes.empty()) return std::nullopt;
  // A Material's graph (shader-graph.md 10.2) has no object to select; its nodes show directly.
  if (editor.session.selection().primary != selection->graph.owner &&
      !editor.session.document().surface_materials.graph(selection->graph.owner)) return std::nullopt;
  const auto* node = shown_node(editor, *selection);
  if (!node || !graph_node_settings_in_attributes(node->kind)) return std::nullopt;
  return selection;
}

NodeGraphNodeAttributes::NodeGraphNodeAttributes(core::EditorServices& editor, std::function<void()> changed,
                                                 std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("nodeGraphNodeAttributes"));
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(12, 12, 12, 12);
  layout_->setSpacing(6);
  layout_->addStretch();
  // The selected Primitive nodes' own Fields lists (MAT-012b): each keeps the layers of the
  // Fields wired into it. Hosted as a peer Attributes tab, like an FX node's Fields.
  fields_ = new AssignmentControls(editor_, AssignmentControls::Mode::fields, changed_, failed_, this, changed_, [this] {
    core::SelectionState owners;
    if (!selection_) return owners;
    for (const auto& id : selection_->nodes)
      if (core::graph_field_node(editor_.session.document(), id)) owners.ordered.push_back(id);
    if (!owners.ordered.empty()) owners.primary = owners.ordered.front();
    return owners;
  });
  fields_->setObjectName(QStringLiteral("nodeGraphNodeFields"));
  fields_->hide();
  // An Image Texture's Mapping and Timing tabs, peers of its page like the Fields list.
  const auto page = [this](const QString& name, QVBoxLayout*& rows) {
    auto* widget = new QWidget(this);
    widget->setObjectName(name);
    rows = new QVBoxLayout(widget);
    rows->setContentsMargins(12, 12, 12, 12);
    rows->setSpacing(6);
    rows->addStretch();
    widget->hide();
    return widget;
  };
  mapping_ = page(QStringLiteral("nodeGraphImageTextureMapping"), mapping_layout_);
  timing_ = page(QStringLiteral("nodeGraphImageTextureTiming"), timing_layout_);
}

QString NodeGraphNodeAttributes::title() const {
  return title_;
}

std::vector<core::AnimationPropertyAddress> NodeGraphNodeAttributes::addresses(std::string_view field) const {
  if (!selection_) return {};
  const auto& nodes = selection_->nodes;
  const auto selected = [&nodes](const core::Uuid& id) { return std::ranges::find(nodes, id) != nodes.end(); };
  // A reference node's Direction row edits its mode, as on the card.
  return graph_node_card_addresses(editor_, selection_->graph, selected, nodes.front(), field == "direction" ? "mode" : field);
}

void NodeGraphNodeAttributes::refresh() {
  const auto selection = attribute_graph_nodes(editor_);
  const auto* node = selection ? shown_node(editor_, *selection) : nullptr;
  if (!selection || !node) {
    if (selection_) rebuild({}, {});
    return;
  }
  // Structure: which node is shown, its kind and type, and which settings are wired or
  // visible. Values alone never rebuild the rows.
  std::string structure = selection->graph.owner.text() + selection->graph.tag.text();
  for (const auto& id : selection->nodes) structure += id.text();
  structure += std::to_string(static_cast<int>(node->kind)) + node->native_type;
  const auto* graph = core::node_graph(editor_.session.displayed_document(), selection->graph);
  const auto* placed = graph ? core::graph_node(*graph, selection->nodes.front()) : nullptr;
  if (placed) {
    for (std::size_t port = 0; port < placed->inputs.size(); ++port) structure += core::graph_input(*placed, port) ? '1' : '0';
    // Whether the Fields list shows (MAT-012b).
    structure += placed->field_layers.get().empty() ? 'f' : 'F';
  }
  if (card_row_settings(node->kind)) {
    // The row model's entries; a structure row's value is the node's own state.
    for (const auto& entry : card_entries(editor_.session.displayed_document(), selection->graph, *node)) {
      structure += std::to_string(int(entry.kind)) + entry.spec.id + entry.spec.label + entry.spec.choices + '|';
      if (!node_graph_structure_row(entry.spec.id)) continue;
      // Structure rows show their value once, when built.
      if (const auto value = node_graph_structure_value(*node, entry.spec.id)) {
        if (const auto* flag = std::get_if<bool>(&*value)) structure += *flag ? 'T' : 'F';
        else if (const auto* index = std::get_if<std::int64_t>(&*value)) structure += std::to_string(*index);
      }
    }
  } else if (!native_settings(node->kind)) {
    for (const auto& field : node_graph_card_fields(*node))
      structure += node_graph_card_field_visible(*node, field) ? 'v' : 'h';
  }
  if (structure != structure_ || !selection_) {
    structure_ = std::move(structure);
    rebuild(*selection, *node);
    fields_->refresh();
    return;
  }
  selection_ = selection;
  if (native_) native_->refresh(*node);
  for (auto* row : rows_) row->refresh();
  for (const auto& refresh : refreshers_) refresh(*node);
  fields_->refresh();
}

QWidget* NodeGraphNodeAttributes::mappingPage() const {
  return image_pages_ ? mapping_ : nullptr;
}

QWidget* NodeGraphNodeAttributes::timingPage() const {
  return image_pages_ ? timing_ : nullptr;
}

QWidget* NodeGraphNodeAttributes::textureFileRow(const core::Uuid& material, const std::vector<core::Uuid>& nodes) {
  auto* row = new QWidget(this);
  auto* columns = new QHBoxLayout(row);
  columns->setContentsMargins(0, 0, 0, 0);
  columns->setSpacing(4);
  auto* path = new QLineEdit(row);
  path->setObjectName(QStringLiteral("shaderTexturePath"));
  path->setPlaceholderText(QStringLiteral("No image file"));
  bind_attribute_help(path, QStringLiteral("shader_graph.image_texture.path"));
  columns->addWidget(path, 1);
  auto* browse = new QPushButton(QStringLiteral("Browse…"), row);
  browse->setObjectName(QStringLiteral("shaderTextureBrowse"));
  bind_attribute_help(browse, QStringLiteral("shader_graph.image_texture.browse"));
  columns->addWidget(browse);
  auto* reload = new QPushButton(QStringLiteral("Reload"), row);
  reload->setObjectName(QStringLiteral("shaderTextureReload"));
  bind_attribute_help(reload, QStringLiteral("shader_graph.image_texture.reload"));
  columns->addWidget(reload);
  const auto replace = [this, material, nodes](const QString& file) {
    const auto result = replace_graph_texture_file(editor_, material, nodes, file.toStdString());
    if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
  };
  const auto current = [this, material, nodes] {
    const auto* graph = editor_.session.document().surface_materials.graph(material);
    const auto* node = graph && !nodes.empty() ? core::graph_node(*graph, nodes.front()) : nullptr;
    return node ? QString::fromStdString(graph_texture_path(editor_.session.document(), *node)) : QString{};
  };
  // A typed or pasted path replaces the file when it differs from the current one.
  QObject::connect(path, &QLineEdit::editingFinished, row, [this, path, replace, current] {
    const auto typed = path->text().trimmed();
    if (typed.isEmpty() || typed == current()) {
      path->setText(current());
      return;
    }
    // Queued: the edit rebuilds this row.
    QTimer::singleShot(0, this, [replace, typed] { replace(typed); });
  });
  QObject::connect(browse, &QPushButton::clicked, row, [this, replace, current] {
    FileBrowserRequest request;
    request.title = QStringLiteral("Image Texture");
    request.filters = QStringLiteral("Images (*.png *.jpg *.jpeg)");
    request.current_path = current();
    const auto file = run_file_browser(this, request);
    if (!file.isEmpty()) replace(file);
  });
  QObject::connect(reload, &QPushButton::clicked, row, [this, material, nodes] {
    const auto result = reload_graph_textures(editor_, material, nodes);
    if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
  });
  refreshers_.push_back([this, path = QPointer<QLineEdit>(path)](const core::PropertyGraphNode& shown) {
    if (!path || path->hasFocus()) return;
    const auto text = QString::fromStdString(graph_texture_path(editor_.session.displayed_document(), shown));
    if (path->text() != text) {
      path->setText(text);
      path->setCursorPosition(0);
    }
  });
  return row;
}

// Image Texture (shader-graph.md 5.5) on three tabs: what it reads (Source, file,
// Interpretation), Mapping, and Timing for numbered file series.
void NodeGraphNodeAttributes::buildImageTexture(const core::GraphNodeSelection& selection,
                                                const core::PropertyGraphNode& node) {
  image_pages_ = true;
  const auto ref = core::graph_authored_ref(editor_.session.document(), selection.graph);
  const auto nodes = selectedOfKind(K::shader_image_texture);
  const auto type = core::graph_native_type(node);
  if (!type) return;
  int at = 0;
  int mapping_at = 0;
  int timing_at = 0;
  addExtra(material_graph_texture_picker(editor_, ref.owner, nodes, true, this, changed_, failed_), {}, at);
  addExtra(textureFileRow(ref.owner, nodes), {}, at);
  static constexpr std::array<std::string_view, 1> kImage{core::kShaderInterpretation};
  static constexpr std::array<std::string_view, 8> kTiming{core::kShaderTiming, core::kShaderRangeStart,
      core::kShaderRangeEnd, core::kShaderLoops, core::kShaderFrameStart, core::kShaderFrameEnd,
      core::kShaderFrameRate, core::kShaderStartOffset};
  // Rows by property index, for showing only what the projection and timing read.
  std::vector<std::pair<NodeGraphNativeRow*, std::size_t>> placed;
  for (std::size_t index = 0; index < type->properties.size(); ++index) {
    const auto& spec = type->properties[index];
    if (std::ranges::find(kImage, spec.id) != kImage.end()) {
      placed.emplace_back(addRow(node, spec, {}, at), index);
    } else if (std::ranges::find(kTiming, spec.id) != kTiming.end()) {
      placed.emplace_back(addRow(node, spec, {}, timing_at, timing_layout_), index);
    } else {
      placed.emplace_back(addRow(node, spec, {}, mapping_at, mapping_layout_), index);
    }
  }
  auto* calculate_row = new QWidget(this);
  auto* calculate_layout = new QHBoxLayout(calculate_row);
  calculate_layout->setContentsMargins(0, 0, 0, 0);
  auto* calculate = new QPushButton(QStringLiteral("Calculate"), calculate_row);
  calculate->setObjectName(QStringLiteral("shaderTextureCalculate"));
  bind_attribute_help(calculate, QStringLiteral("shader_graph.image_texture.calculate"));
  calculate_layout->addWidget(calculate);
  calculate_layout->addStretch(1);
  QObject::connect(calculate, &QPushButton::clicked, calculate_row, [this, owner = ref.owner, nodes] {
    const auto result = editor_.materials.calculate_texture_frames(owner, nodes);
    if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
  });
  timing_layout_->insertWidget(timing_at++, calculate_row);
  extras_.push_back(calculate_row);
  const auto show = [placed](const core::PropertyGraphNode& shown) {
    const auto visible = core::graph_native_visible_properties(shown);
    for (const auto& [row, index] : placed) row->setVisible(index >= visible.size() || visible[index]);
  };
  show(node);
  refreshers_.push_back(show);
}

void NodeGraphNodeAttributes::rebuild(const core::GraphNodeSelection& selection, const core::PropertyGraphNode& node) {
  delete native_;
  native_ = nullptr;
  // Later: a row's own edit can change the schema, rebuilding inside its signal.
  for (auto* row : rows_) {
    layout_->removeWidget(row);
    row->hide();
    row->deleteLater();
  }
  rows_.clear();
  for (auto* extra : extras_) {
    layout_->removeWidget(extra);
    extra->hide();
    extra->deleteLater();
  }
  extras_.clear();
  refreshers_.clear();
  image_pages_ = false;
  if (selection.nodes.empty()) {
    selection_.reset();
    structure_.clear();
    title_.clear();
    return;
  }
  selection_ = selection;
  title_ = node_graph_card_title(node);
  const auto resolve = [this](std::string_view field) { return addresses(field); };
  if (node.kind == K::shader_image_texture) {
    buildImageTexture(selection, node);
    return;
  }
  if (native_settings(node.kind)) {
    const bool curve = node.kind == K::curve_map;
    native_ = new NodeGraphNativeControls(editor_, node, resolve, changed_, failed_, this,
                                          curve ? &curve_map_controls() : nullptr);
    native_->setInputLabelsVisible(false);
    layout_->insertWidget(0, native_);
    if (node.kind == K::shader_camera_projection) {
      // Its camera above its settings (shader-graph.md 5.5), every selected node together.
      int at = 0;
      addReference(node, at);
      if (auto* controls = dynamic_cast<NodeGraphReferenceControls*>(extras_.back()); controls && controls->target)
        controls->target->setToolTip(attribute_tooltip(QStringLiteral("shader_graph.camera_projection.camera")));
    }
    if (node.kind == K::shader_gradient_ramp) {
      // Its stops (shader-graph.md 10.3), every selected ramp together.
      auto* ramp = new ShaderRampControls(editor_, [this] {
        std::vector<ShaderRampControls::Target> targets;
        if (!selection_) return targets;
        const auto ref = core::graph_authored_ref(editor_.session.document(), selection_->graph);
        for (const auto& id : selectedOfKind(K::shader_gradient_ramp)) targets.push_back({ref, id});
        return targets;
      }, changed_, failed_, this);
      layout_->insertWidget(1, ramp);
      extras_.push_back(ramp);
      refreshers_.push_back([ramp](const core::PropertyGraphNode&) { ramp->refresh(); });
      ramp->refresh();
    }
    if (core::graph_shader_texture(node.kind)) {
      // Its Source (shader-graph.md 5.5), every selected node of this kind together; a Group
      // source adds Refresh Bounds.
      const auto ref = core::graph_authored_ref(editor_.session.document(), selection.graph);
      const auto nodes = selectedOfKind(node.kind);
      auto* source = new QWidget(this);
      auto* rows = new QVBoxLayout(source);
      rows->setContentsMargins(0, 0, 0, 0);
      rows->addWidget(material_graph_texture_picker(editor_, ref.owner, nodes, node.kind == K::shader_image_texture,
                                                    source, changed_, failed_));
      if (node.texture_source.kind == core::GraphTextureSourceKind::group) {
        auto* refresh = new QPushButton(QStringLiteral("Refresh Bounds"), source);
        refresh->setObjectName(QStringLiteral("shaderTextureRefreshBounds"));
        bind_attribute_help(refresh, QStringLiteral("shader_graph.canvas_texture.refresh_bounds"));
        rows->addWidget(refresh, 0, Qt::AlignLeft);
        QObject::connect(refresh, &QPushButton::clicked, source, [this, owner = ref.owner, id = node.id] {
          const auto result = editor_.materials.refresh_graph_texture_bounds(owner, id);
          if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
        });
      }
      layout_->insertWidget(0, source);
      extras_.push_back(source);
    }
    return;
  }
  if (card_row_settings(node.kind)) {
    buildCardRows(node);
    return;
  }
  if (core::graph_is_vector_math(node.kind)) {
    // Vector math keeps its card's per-component controls; the 4th input is a plain value.
    const auto graph = selection.graph;
    const auto selected = [this](const core::Uuid& id) {
      return selection_ && std::ranges::find(selection_->nodes, id) != selection_->nodes.end();
    };
    auto* controls = new NodeGraphVectorControls(editor_,
        [this, graph, selected, id = node.id](std::string_view field) {
          return field == "input.3" ? graph_node_value_addresses(editor_, graph, selected, id, 3)
                                    : graph_node_parameter_addresses(editor_, graph, selected, id, field);
        },
        changed_, failed_, this);
    int at = 0;
    // Its Mode, then the components.
    for (auto field : node_graph_card_fields(node)) {
      if (field.port || !node_graph_card_field_visible(node, field)) continue;
      update_node_graph_card_field_spec(node, field.spec, field.port);
      field.spec.label = native_property_label(node, field.spec);
      addRow(node, std::move(field.spec), {}, at);
    }
    addExtra(controls, [controls](const core::PropertyGraphNode& shown) { controls->refresh(shown); }, at);
    controls->refresh(node);
    return;
  }
  const auto type_label = std::string(core::graph_family_label(node.kind));
  int at = 0;
  for (auto field : node_graph_card_fields(node)) {
    if (!node_graph_card_field_visible(node, field)) continue;
    update_node_graph_card_field_spec(node, field.spec, field.port);
    field.spec.label = native_property_label(node, field.spec);
    auto* row = new NodeGraphNativeRow(editor_, node, field.spec, type_label, resolve, changed_, failed_, this);
    row->starting = [this](NodeGraphNativeRow* active) {
      for (auto* other : rows_)
        if (other != active) other->finish();
    };
    layout_->insertWidget(at++, row);
    rows_.push_back(row);
  }
}
void NodeGraphNodeAttributes::buildCardRows(const core::PropertyGraphNode& node) {
  using E = CardEntry::Kind;
  int at = 0;
  const auto& document = editor_.session.displayed_document();
  for (auto& entry : card_entries(document, selection_->graph, node)) {
    switch (entry.kind) {
      case E::title:
        addExtra(new AttributeGroupTitle(entry.text, this), {}, at);
        break;
      case E::row:
        addRow(node, std::move(entry.spec), entry.text, at);
        break;
      case E::remap: {
        const NoiseAnimationAddresses addresses = [this](std::string_view field) {
          std::vector<core::AnimationPropertyAddress> result;
          if (!selection_) return result;
          const auto ref = core::graph_authored_ref(editor_.session.document(), selection_->graph);
          const auto* graph = core::node_graph(editor_.session.displayed_document(), ref);
          for (const auto& id : selectedOfKind(K::noise)) {
            const auto* placed = graph ? core::graph_node(*graph, id) : nullptr;
            const auto* settings = graph ? core::graph_node_settings(*graph, id) : nullptr;
            if (!placed || !settings || core::graph_input(*placed, core::graph_noise_input_port(field))) {
              return std::vector<core::AnimationPropertyAddress>{};
            }
            const core::AnimationPropertyAddress address{
                ref.owner, core::graph_parameter_property(ref.tag, settings->id, "noise." + std::string(field))};
            if (std::ranges::find(result, address) == result.end()) result.push_back(address);
          }
          return result;
        };
        auto* remap = new CanonicalNoiseRemapControl(editor_, addresses, changed_, changed_, failed_, this,
            [this](const core::ScalarNoiseProperties& patch) {
              if (!selection_) return core::ActionResult{false, "No node graph"};
              const auto ref = core::graph_authored_ref(editor_.session.document(), selection_->graph);
              return editor_.node_graphs.edit_graph_noise(ref, selectedOfKind(K::noise), patch);
            });
        addExtra(remap, [remap](const core::PropertyGraphNode&) { remap->refresh(); }, at);
        break;
      }
      case E::reference:
        addReference(node, at);
        break;
      case E::track: {
        auto* picker = make_graph_track_picker(editor_, selection_->graph, node.id, this, changed_, failed_, this);
        if (!picker) break;
        const auto refresh = [picker](const core::PropertyGraphNode& shown) {
          auto* track = static_cast<TrackReferencePicker*>(picker);
          const auto reference = core::graph_track_of(shown);
          track->setReference(reference && !reference->tracker.empty() ? reference : std::nullopt);
        };
        refresh(node);
        addExtra(picker, refresh, at);
        break;
      }
      case E::data: {
        // Source, Column and Key Column: every selected Data Table node takes a pick, in one undo step.
        auto* fields = new DataCellFields(editor_, this);
        fields->changed = [this](core::GraphDataCell cell) {
          const auto nodes = selectedOfKind(K::data_table);
          editGraph([&](core::NodeGraphTag& graph) {
            for (const auto& id : nodes)
              if (auto* settings = core::graph_node_settings(graph, id)) settings->data_cell = cell;
          });
        };
        const auto refresh = [fields](const core::PropertyGraphNode& shown) { fields->refresh(shown.data_cell); };
        refresh(node);
        addExtra(fields, refresh, at);
        break;
      }
    }
  }
}

void NodeGraphNodeAttributes::addReference(const core::PropertyGraphNode& node, int& at) {
  auto* controls = new NodeGraphReferenceControls(this);
  controls->setObjectName(QStringLiteral("nodeGraphAttributeReference"));
  controls->referenceName = [this](const core::Uuid& target) {
    return QString::fromStdString(std::string(editor_.session.displayed_document().name_of(target)));
  };
  // Every selected node of the kind takes the edited reference, in one undo step.
  controls->changed = [this, kind = node.kind](core::GraphObjectReference reference) {
    if (kind == K::sample_field && reference.absolute && !reference.target.empty() &&
        !editor_.session.displayed_document().find_field(reference.target)) {
      failed_(QStringLiteral("Sample Field requires a Field object"));
      return;
    }
    if (kind == K::shader_camera_projection && reference.absolute && !reference.target.empty() &&
        !core::camera_of(editor_.session.displayed_document(), reference.target)) {
      failed_(QStringLiteral("Camera Projection requires a Camera object"));
      return;
    }
    // Queued: the edit can change the rows (a Read node's properties), rebuilding this page.
    QTimer::singleShot(0, this, [this, kind, reference] {
      const auto nodes = selectedOfKind(kind);
      editGraph([&](core::NodeGraphTag& graph) {
        for (const auto& id : nodes)
          if (auto* settings = core::graph_node_settings(graph, id)) settings->reference = reference;
      });
    });
  };
  const auto refresh = [controls](const core::PropertyGraphNode& shown) {
    controls->setFixedHeight(int(node_graph_reference_height(shown.reference)));
    controls->refresh(shown.reference);
  };
  refresh(node);
  addExtra(controls, refresh, at);
}

NodeGraphNativeRow* NodeGraphNodeAttributes::addRow(const core::PropertyGraphNode& node, core::NativeGraphProperty spec,
                                                    const QString& help, int& at, QVBoxLayout* target) {
  const auto resolve = [this](std::string_view field) { return addresses(field); };
  const auto type_label = std::string(node.kind == K::noise ? std::string_view("Noise") : core::graph_family_label(node.kind));
  const auto id = spec.id;
  std::function<void(int)> schema_changed;
  if (node_graph_structure_row(id)) {
    // Structure rows edit the graph, never a keyed value. Queued: the edit rebuilds this row.
    schema_changed = [this, node_id = node.id, id](int value) {
      QTimer::singleShot(0, this, [this, node_id, id, value] {
        editGraph([&](core::NodeGraphTag& graph) { node_graph_apply_structure(graph, node_id, id, value); });
      });
    };
  }
  auto* row = new NodeGraphNativeRow(editor_, node, std::move(spec), type_label, resolve, changed_, failed_, this,
                                     std::move(schema_changed));
  // Noise settings edit through the noise binding path, like the card.
  if (id.starts_with("noise.")) {
    row->apply = [this, id](const core::AnimationValue& value) {
      const auto patch = node_graph_noise_patch(id, value);
      if (!patch || !selection_) return core::ActionResult{false, "Invalid noise value"};
      const auto ref = core::graph_authored_ref(editor_.session.document(), selection_->graph);
      return editor_.node_graphs.edit_graph_noise(ref, selectedOfKind(K::noise), *patch);
    };
  }
  if (!help.isEmpty() && row->field()) row->field()->setToolTip(help);
  row->starting = [this](NodeGraphNativeRow* active) {
    for (auto* other : rows_)
      if (other != active) other->finish();
  };
  (target ? target : layout_)->insertWidget(at++, row);
  rows_.push_back(row);
  return row;
}

void NodeGraphNodeAttributes::addExtra(QWidget* widget, std::function<void(const core::PropertyGraphNode&)> refresh,
                                       int& at) {
  layout_->insertWidget(at++, widget);
  extras_.push_back(widget);
  if (refresh) refreshers_.push_back(std::move(refresh));
}

std::vector<core::Uuid> NodeGraphNodeAttributes::selectedOfKind(core::PropertyGraphNodeKind kind) const {
  std::vector<core::Uuid> nodes;
  if (!selection_) return nodes;
  const auto* graph = core::node_graph(editor_.session.document(), selection_->graph);
  for (const auto& id : selection_->nodes)
    if (const auto* settings = graph ? core::graph_node_settings(*graph, id) : nullptr; settings && settings->kind == kind)
      nodes.push_back(id);
  return nodes;
}

void NodeGraphNodeAttributes::editGraph(const std::function<void(core::NodeGraphTag&)>& edit) {
  if (!selection_) return;
  const auto* graph = core::node_graph(editor_.session.document(), selection_->graph);
  if (!graph) return;
  auto replacement = *graph;
  edit(replacement);
  if (const auto result = editor_.node_graphs.replace_node_graph(selection_->graph, std::move(replacement)); !result.ok)
    failed_(QString::fromStdString(result.message));
  changed_();
}

QWidget* NodeGraphNodeAttributes::fieldsList() const {
  return fields_;
}

QWidget* NodeGraphNodeAttributes::fieldsPage() const {
  if (!selection_ || selection_->nodes.empty()) return nullptr;
  const auto* placed = core::graph_field_node(editor_.session.displayed_document(), selection_->nodes.front());
  return placed && !placed->field_layers.get().empty() ? fields_ : nullptr;
}
}  // namespace vecto::ui::windows
