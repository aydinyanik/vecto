#include "material_channel_list.hpp"

#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "collapsible_attribute_section.hpp"
#include "field_layer_tree.hpp"
#include "hierarchy_tree_style.hpp"
#include "menu_button.hpp"

#include "vecto/core/material_commands.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtGui/QAction>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <ranges>
#include <utility>
#include <vector>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
namespace {

constexpr int kNodeRole = Qt::UserRole;  // The channel's Image Output node id.

bool image_output(const core::PropertyGraphNode& node) {
  return node.kind == core::PropertyGraphNodeKind::fx_output;
}

core::Uuid item_node(const QTreeWidgetItem* item) {
  return item ? core::Uuid{item->data(0, kNodeRole).toString().toStdString()} : core::Uuid{};
}

core::PropertyGraphNode* find_output(core::NodeGraphTag& graph, const core::Uuid& id) {
  const auto found = std::ranges::find(graph.nodes, id, &core::PropertyGraphNode::id);
  return found != graph.nodes.end() && image_output(*found) ? &*found : nullptr;
}

const core::PropertyGraphNode* find_output(const core::NodeGraphTag& graph, const core::Uuid& id) {
  const auto found = std::ranges::find(graph.nodes, id, &core::PropertyGraphNode::id);
  return found != graph.nodes.end() && image_output(*found) ? &*found : nullptr;
}

QString text(std::string_view value) {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

}  // namespace

MaterialChannelList::MaterialChannelList(core::EditorServices& editor, std::function<void()> changed,
                                         std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("MaterialChannels"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);

  // Output Size (MAT-013): the texture's pixels on the artboard's longer side.
  const auto texture = add_attribute_group(layout, QStringLiteral("Texture"), this);
  auto* texture_form = new QFormLayout;
  texture_form->setContentsMargins(0, 0, 0, 0);
  output_size_ = new QComboBox(this);
  output_size_->setObjectName(QStringLiteral("MaterialOutputSize"));
  output_size_->setAccessibleName(QStringLiteral("Output Size"));
  output_size_->setPlaceholderText(QStringLiteral("Mixed"));
  for (const auto size : core::kMaterialOutputSizes)
    output_size_->addItem(QStringLiteral("%1 px").arg(size), QVariant::fromValue(size));
  bind_attribute_help(output_size_, QStringLiteral("MaterialOutputSize"));
  texture_form->addRow(QStringLiteral("Output Size"), output_size_);
  texture.column->addLayout(texture_form);
  connect(output_size_, &QComboBox::activated, this, [this](int index) {
    if (refreshing_ || index < 0 || materials_.empty()) return;
    const auto size = output_size_->itemData(index).toUInt();
    const auto result = editor_.materials.set_output_size(materials_, size);
    if (!result.ok) {
      if (failed_) failed_(QString::fromStdString(result.message));
      show_output_size(materials_);
      return;
    }
    if (changed_) changed_();
  });

  // Preview Size (MAT-013): the largest texture the canvas, the 3D Preview and material tags
  // draw, so a large Output Size stays within GPU memory. Rendered files keep Output Size.
  preview_size_ = new QComboBox(this);
  preview_size_->setObjectName(QStringLiteral("MaterialTexturePreviewSize"));
  preview_size_->setAccessibleName(QStringLiteral("Preview Size"));
  preview_size_->setPlaceholderText(QStringLiteral("Mixed"));
  for (const auto size : core::kMaterialPreviewSizes)
    preview_size_->addItem(size == core::kMaterialPreviewOutputSize ? QStringLiteral("Output Size")
                                                                   : QStringLiteral("%1 px").arg(size),
                           QVariant::fromValue(size));
  bind_attribute_help(preview_size_, QStringLiteral("MaterialTexturePreviewSize"));
  texture_form->addRow(QStringLiteral("Preview Size"), preview_size_);
  connect(preview_size_, &QComboBox::activated, this, [this](int index) {
    if (refreshing_ || index < 0 || materials_.empty()) return;
    const auto size = preview_size_->itemData(index).toUInt();
    const auto result = editor_.materials.set_preview_size(materials_, size);
    if (!result.ok) {
      if (failed_) failed_(QString::fromStdString(result.message));
      show_output_size(materials_);
      return;
    }
    if (changed_) changed_();
  });

  const auto group = add_attribute_group(layout, QStringLiteral("Channels"), this);

  status_ = new QLabel(this);
  status_->setObjectName(QStringLiteral("MaterialChannelStatus"));
  status_->setWordWrap(true);
  group.column->addWidget(status_);

  tree_ = new FieldLayerTree(this);
  tree_->setObjectName(QStringLiteral("MaterialChannelList"));
  tree_->setAccessibleName(QStringLiteral("Material channels"));
  bind_attribute_help(tree_, QStringLiteral("MaterialChannels"));
  tree_->setSelectionMode(QAbstractItemView::SingleSelection);
  tree_->setEditTriggers(QAbstractItemView::EditKeyPressed);
  tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  tree_->setMinimumHeight(120);
  tree_->setMaximumHeight(260);
  group.column->addWidget(tree_);
  connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
    if (item) tree_->editItem(item, 0);
  });
  connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item) {
    if (refreshing_ || !item) return;
    // The list rebuilds after the edit, so not inside the item's own change signal.
    QTimer::singleShot(0, this, [this, id = item_node(item), name = item->text(0)] { renamed(id, name); });
  });
  connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
    if (refreshing_ || !item) return;
    selected_ = item_node(item);
    show_selected(core::material_channel_graph(editor_.session.document(), material_));
  });
  // The list rebuilds after the drop finishes, not inside the drag loop.
  tree_->reordered = [this] { QTimer::singleShot(0, this, [this] { reordered(); }); };

  auto* actions = new QHBoxLayout;
  actions->setContentsMargins(0, 0, 0, 0);
  add_ = new MenuButton(this);
  add_->setText(QStringLiteral("Add Channel"));
  add_->setObjectName(QStringLiteral("MaterialChannelAdd"));
  bind_attribute_help(add_, QStringLiteral("MaterialChannelAdd"));
  auto* menu = new QMenu(add_);
  menu->setObjectName(QStringLiteral("MaterialChannelAddMenu"));
  menu->setToolTipsVisible(true);
  add_->setMenu(menu);
  add_->setPopupMode(QToolButton::InstantPopup);
  struct Choice final {
    std::string_view name;
    const char* help;
  };
  const std::vector<Choice> choices{{core::kMaterialExtraChannels[0].name, "MaterialChannelAddEmissive"},
                                    {core::kMaterialExtraChannels[1].name, "MaterialChannelAddOpacity"}};
  std::vector<std::pair<QAction*, std::string>> presets;
  for (const auto& choice : choices) {
    auto* action = menu->addAction(text(choice.name));
    action->setObjectName(QString::fromLatin1(choice.help));
    action->setToolTip(attribute_tooltip(QString::fromLatin1(choice.help)));
    connect(action, &QAction::triggered, this, [this, name = std::string(choice.name)] { add_channel(name); });
    presets.emplace_back(action, std::string(choice.name));
  }
  menu->addSeparator();
  auto* custom = menu->addAction(QStringLiteral("Custom Channel"));
  custom->setObjectName(QStringLiteral("MaterialChannelAddCustom"));
  custom->setToolTip(attribute_tooltip(QStringLiteral("MaterialChannelAddCustom")));
  connect(custom, &QAction::triggered, this, [this] { add_channel(core::kMaterialCustomChannel.name); });
  // Emissive and Opacity are offered while the Material has no channel of that name.
  connect(menu, &QMenu::aboutToShow, this, [this, presets] {
    const auto* graph = core::material_channel_graph(editor_.session.document(), material_);
    for (const auto& [action, name] : presets) action->setEnabled(!graph || !core::graph_image_output(*graph, name));
  });
  actions->addWidget(add_);
  remove_ = new QPushButton(QStringLiteral("Remove"), this);
  remove_->setObjectName(QStringLiteral("MaterialChannelRemove"));
  bind_attribute_help(remove_, QStringLiteral("MaterialChannelRemove"));
  connect(remove_, &QPushButton::clicked, this, [this] {
    const auto id = selected_channel();
    if (!id) return;
    edit([&](core::NodeGraphTag& graph) {
      const auto at = std::ranges::find(graph.nodes, *id, &core::PropertyGraphNode::id);
      if (at == graph.nodes.end() || !image_output(*at)) return false;
      // The next channel (else the previous) stays selected.
      std::optional<core::Uuid> next;
      bool passed{};
      for (const auto& node : graph.nodes) {
        if (!image_output(node)) continue;
        if (node.id == *id) {
          passed = true;
          continue;
        }
        next = node.id;
        if (passed) break;
      }
      selected_ = next;
      graph.nodes.erase(at);
      for (auto& node : graph.nodes)
        for (auto& input : node.inputs)
          if (input == *id) input.reset();
      return true;
    });
  });
  actions->addWidget(remove_);
  actions->addStretch(1);
  group.column->addLayout(actions);

  auto* form = new QFormLayout;
  form->setContentsMargins(0, 0, 0, 0);
  interpretation_ = new QComboBox(this);
  interpretation_->setObjectName(QStringLiteral("MaterialChannelInterpretation"));
  interpretation_->setAccessibleName(QStringLiteral("Interpretation"));
  // The Image Output Interpretations: Color, Data (grey) and Data RGB (a normal map), as `integer`.
  interpretation_->addItems({QStringLiteral("Color"), QStringLiteral("Data"), QStringLiteral("Data RGB")});
  bind_attribute_help(interpretation_, QStringLiteral("MaterialChannelInterpretation"));
  form->addRow(QStringLiteral("Interpretation"), interpretation_);
  connect(interpretation_, &QComboBox::activated, this, [this](int index) {
    const auto id = selected_channel();
    if (refreshing_ || !id || index < 0) return;
    edit([&](core::NodeGraphTag& graph) {
      auto* node = find_output(graph, *id);
      if (!node || node->integer == index) return false;
      node->integer = index;
      return true;
    });
  });
  normal_ = new QComboBox(this);
  normal_->setObjectName(QStringLiteral("MaterialChannelNormal"));
  normal_->setAccessibleName(QStringLiteral("Normal Convention"));
  normal_->addItems({QStringLiteral("OpenGL (+Y)"), QStringLiteral("DirectX (-Y)")});
  bind_attribute_help(normal_, QStringLiteral("MaterialChannelNormal"));
  normal_label_ = new QLabel(QStringLiteral("Convention"), this);
  normal_label_->setBuddy(normal_);
  form->addRow(normal_label_, normal_);
  connect(normal_, &QComboBox::activated, this, [this](int index) {
    const auto id = selected_channel();
    if (refreshing_ || !id || index < 0) return;
    const auto convention = index == 1 ? core::NormalMapConvention::directx : core::NormalMapConvention::opengl;
    edit([&](core::NodeGraphTag& graph) {
      auto* node = find_output(graph, *id);
      if (!node || core::image_output_normal_convention(*node) == convention) return false;
      core::set_image_output_normal_convention(*node, convention);
      return true;
    });
  });
  group.column->addLayout(form);
}

int MaterialChannelList::refresh() {
  const auto& document = editor_.session.document();
  std::vector<core::Uuid> materials;
  for (const auto& id : editor_.session.inspected_selection().ordered)
    if (core::is_material(document, id)) materials.push_back(id);
  show_output_size(materials);
  const auto* graph = materials.size() == 1 ? core::material_channel_graph(document, materials.front()) : nullptr;
  if (materials.size() != 1 || !graph) {
    material_ = materials.size() == 1 ? materials.front() : core::Uuid{};
    key_.clear();
    status_->setText(materials.size() > 1 ? QStringLiteral("Select one Material to edit its channels.")
                                          : QStringLiteral("This Material has no Node Graph to hold its channels."));
    status_->setVisible(true);
    for (QWidget* widget : std::initializer_list<QWidget*>{tree_, add_, remove_, interpretation_, normal_, normal_label_})
      widget->setVisible(false);
    return materials.empty() ? 0 : 1;
  }
  material_ = materials.front();
  status_->setVisible(false);
  for (QWidget* widget : std::initializer_list<QWidget*>{tree_, add_, remove_, interpretation_}) widget->setVisible(true);
  // The structure the list shows: rebuilt only when it changes (the inspector refreshes often).
  std::string key = material_.text() + "/" + graph->id.text();
  for (const auto& node : graph->nodes)
    if (image_output(node))
      key += "|" + node.id.text() + ":" + core::image_output_name(node) + ":" + std::to_string(node.integer) +
             (node.boolean_values[0] ? "M" : "") + (node.boolean_values[2] ? "D" : "");
  if (key != key_) {
    key_ = std::move(key);
    rebuild(*graph);
  }
  return 1;
}

void MaterialChannelList::rebuild(const core::NodeGraphTag& graph) {
  refreshing_ = true;
  {
    const QSignalBlocker blocker(tree_);
    // Rows of channels that still exist are kept and put in order, not recreated: the tree
    // may still hold a dragged row while a drop finishes.
    std::vector<QTreeWidgetItem*> kept;
    while (tree_->topLevelItemCount() > 0) {
      auto* item = tree_->takeTopLevelItem(0);
      if (find_output(graph, item_node(item))) {
        kept.push_back(item);
      } else {
        delete item;
      }
    }
    const auto* main = core::graph_main_image_output(graph);
    QTreeWidgetItem* current{};
    for (const auto& node : graph.nodes) {
      if (!image_output(node)) continue;
      const auto found = std::ranges::find_if(kept, [&](QTreeWidgetItem* item) { return item_node(item) == node.id; });
      auto* item = found != kept.end() ? *found : new QTreeWidgetItem;
      tree_->addTopLevelItem(item);
      const auto name = QString::fromStdString(core::image_output_name(node));
      // The shared layer-row look and its in-place name editor.
      item->setText(0, name);
      item->setData(0, kHierarchyNameRole, name);
      item->setData(0, kHierarchyStyledRole, true);
      item->setData(0, kHierarchyFieldLayerRole, true);
      item->setData(0, kNodeRole, QString::fromStdString(node.id.text()));
      item->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsEditable | Qt::ItemIsDragEnabled);
      const bool data = core::image_output_interpretation(node) == core::ImageOutputInterpretation::data;
      const auto kind = core::image_output_rgb(node) ? QStringLiteral("Data RGB channel")
                        : data                       ? QStringLiteral("Data channel")
                                                     : QStringLiteral("Color channel");
      item->setToolTip(0, kind +
                              (main && main->id == node.id ? QStringLiteral(" · Main: the canvas and renders show it")
                                                           : QString{}));
      if (!current || (selected_ && node.id == *selected_)) current = item;
    }
    annotate_hierarchy_rows(*tree_);
    if (current) tree_->setCurrentItem(current);
    selected_ = current ? std::optional{item_node(current)} : std::nullopt;
  }
  refreshing_ = false;
  show_selected(&graph);
}

void MaterialChannelList::show_selected(const core::NodeGraphTag* graph) {
  const auto* node = graph && selected_ ? find_output(*graph, *selected_) : nullptr;
  refreshing_ = true;
  remove_->setEnabled(node != nullptr);
  interpretation_->setEnabled(node != nullptr);
  {
    const QSignalBlocker blocker(interpretation_);
    const auto mode = node ? std::clamp<std::int64_t>(node->integer, 0, core::kImageOutputDataRgb) : 0;
    interpretation_->setCurrentIndex(static_cast<int>(mode));
  }
  // Only Normal has a convention (section 8).
  const bool normal = node && core::image_output_name(*node) == core::kMaterialNormalChannel;
  normal_->setVisible(normal);
  normal_label_->setVisible(normal);
  if (normal) {
    const QSignalBlocker blocker(normal_);
    normal_->setCurrentIndex(core::image_output_normal_convention(*node) == core::NormalMapConvention::directx ? 1 : 0);
  }
  refreshing_ = false;
}

void MaterialChannelList::edit(const std::function<bool(core::NodeGraphTag&)>& change) {
  const auto* graph = core::material_channel_graph(editor_.session.document(), material_);
  if (!graph) return;
  const core::NodeGraphRef ref{material_, graph->id, {}};
  auto replacement = *graph;
  if (!change(replacement)) return;
  const auto result = editor_.node_graphs.replace_node_graph(ref, std::move(replacement));
  if (!result.ok) failed_(QString::fromStdString(result.message));
  // Rebuilt from the document, also after a refusal (a refused rename shows the old name).
  key_.clear();
  changed_();
}

void MaterialChannelList::add_channel(std::string_view name) {
  edit([&](core::NodeGraphTag& graph) {
    const auto added = core::add_material_channel(graph, core::material_channel_preset(name));
    if (added.empty()) return false;
    selected_ = added;
    return true;
  });
}

void MaterialChannelList::renamed(const core::Uuid& id, const QString& text) {
  const auto name = text.trimmed().left(256).toStdString();
  const auto* graph = core::material_channel_graph(editor_.session.document(), material_);
  const auto* node = graph ? find_output(*graph, id) : nullptr;
  if (!node || name.empty() || name == core::image_output_name(*node)) {
    key_.clear();
    (void)refresh();
    return;
  }
  selected_ = id;
  edit([&](core::NodeGraphTag& replacement) {
    auto* output = find_output(replacement, id);
    if (!output) return false;
    output->name = name;
    return true;
  });
}

void MaterialChannelList::reordered() {
  auto* current = tree_->currentItem();
  const auto id = item_node(current);
  const int index = current ? tree_->indexOfTopLevelItem(current) : -1;
  if (id.empty() || index < 0) {
    key_.clear();
    (void)refresh();
    return;
  }
  selected_ = id;
  edit([&](core::NodeGraphTag& graph) {
    const auto* before = find_output(std::as_const(graph), id);
    if (!before) return false;
    std::size_t at{};
    for (const auto& node : graph.nodes) {
      if (!image_output(node)) continue;
      if (node.id == id) break;
      ++at;
    }
    if (at == static_cast<std::size_t>(index)) return false;
    return core::move_image_output(graph, id, static_cast<std::size_t>(index));
  });
  // An unchanged order still restores the list from the document.
  key_.clear();
  (void)refresh();
}

void MaterialChannelList::show_output_size(const std::vector<core::Uuid>& materials) {
  materials_ = materials;
  std::optional<std::uint32_t> shown;
  std::optional<std::uint32_t> shown_preview;
  bool mixed{};
  bool mixed_preview{};
  for (const auto& id : materials) {
    const auto* primitive = editor_.session.document().find_primitive(id);
    if (!primitive) continue;
    if (shown && *shown != primitive->material_output_size) mixed = true;
    shown = primitive->material_output_size;
    if (shown_preview && *shown_preview != primitive->material_preview_size) mixed_preview = true;
    shown_preview = primitive->material_preview_size;
  }
  const QSignalBlocker blocker(output_size_);
  output_size_->setCurrentIndex(mixed || !shown ? -1 : output_size_->findData(QVariant::fromValue(*shown)));
  output_size_->setEnabled(!materials.empty());
  const QSignalBlocker preview_blocker(preview_size_);
  preview_size_->setCurrentIndex(
      mixed_preview || !shown_preview ? -1 : preview_size_->findData(QVariant::fromValue(*shown_preview)));
  preview_size_->setEnabled(!materials.empty());
}

std::optional<core::Uuid> MaterialChannelList::selected_channel() const {
  return selected_;
}

}  // namespace vecto::ui::windows
