#include "gradient_swatch_link_ui.hpp"
#include "lens_flare_element_controls.hpp"
#include "attribute_help.hpp"
#include "collapsible_attribute_section.hpp"
#include "lens_flare_texture_thumbnails.hpp"
#include "object_reference_picker.hpp"
#include "field_layer_tree.hpp"
#include "hierarchy_tree_style.hpp"
#include "gradient_ramp_control.hpp"
#include "menu_button.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "spectral_light_selection.hpp"
#include "ui_icons.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include <QtCore/QMimeData>
#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QTreeWidgetItemIterator>
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }

constexpr const char* kKindIcons[]{"sun", "minus", "circle-dashed", "sparkles", "circle", "waves", "star", "focus",
                                   "sun", "star", "sparkles", "flower", "shell", "image", "blend", "chart-pie",
                                   "moon", "copy"};
static_assert(std::size(kKindIcons) == core::lens_flare_element_kind_names.size());

// Fits the list to its shown rows (up to `maximum`) so a short element stack never
// needs its own scrollbar inside the scrolling inspector; folding a group refits it.
void fit_rows(QTreeWidget& tree, int maximum) {
  int rows = 0;
  for (int i = 0; i < tree.topLevelItemCount(); ++i) {
    const auto* top = tree.topLevelItem(i);
    rows += 1 + (top->isExpanded() ? top->childCount() : 0);
  }
  const int row_height = rows > 0 ? std::max(tree.sizeHintForRow(0), 24) : 28;
  tree.setFixedHeight(std::min(std::max(rows, 3) * row_height + 2 * tree.frameWidth() + 6, maximum));
}

std::optional<std::size_t> index_of(const std::vector<core::LensFlareElement>& elements, const core::Uuid& id) {
  const auto found = std::ranges::find(elements, id, &core::LensFlareElement::id);
  if (found == elements.end()) return std::nullopt;
  return std::size_t(found - elements.begin());
}

QString element_label(const core::LensFlareElement& element) {
  if (!element.name.empty()) return QString::fromStdString(element.name);
  return text(core::lens_flare_element_kind_labels[std::size_t(element.kind)]);
}
} // namespace

LensFlareElementControls::LensFlareElementControls(core::EditorServices& editor, Host host, QWidget* parent)
    : QWidget(parent), editor_(editor), host_(std::move(host)) {
  setObjectName("LensFlareElementControls");
  flat_curve_ = core::flat_lens_flare_curve();
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop);
}

LensFlareElementControls::~LensFlareElementControls() { cancel_editing(); }

void LensFlareElementControls::cancel_editing() {
  for (auto* control : colors_) control->cancelEditing();
}

const core::LensFlareElement* LensFlareElementControls::selected(const LensFlareTarget& target) const {
  if (!selected_) return nullptr;
  const auto found = std::ranges::find(target.settings.elements, *selected_, &E::id);
  return found == target.settings.elements.end() ? nullptr : &*found;
}

const core::LensFlareGroup* LensFlareElementControls::selected_group(const LensFlareTarget& target) const {
  return selected_group_ ? core::find_lens_flare_group(target.settings, *selected_group_) : nullptr;
}

bool LensFlareElementControls::compatible(const std::vector<LensFlareTarget>& entries) const {
  if (entries.empty()) return false;
  const auto count = entries.front().settings.elements.size();
  return std::ranges::all_of(entries, [&](const auto& t) { return t.settings.elements.size() == count; });
}

std::vector<core::AnimationPropertyAddress> LensFlareElementControls::addresses(std::string_view field) const {
  return element_addresses(selected_, field);
}

std::vector<core::AnimationPropertyAddress> LensFlareElementControls::element_addresses(
    const std::optional<core::Uuid>& element_id, std::string_view field) const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto entries = host_.targets();
  if (entries.empty() || !compatible(entries)) return result;
  const auto index = element_id ? index_of(entries.front().settings.elements, *element_id) : std::nullopt;
  if (!index) return result;
  for (const auto& t : entries) {
    const auto& element = t.settings.elements[*index];
    std::string property;
    if (field.starts_with("stop.")) {
      // "stop.<field>": the selected stop at the same ordinal of every FX.
      const auto& first = entries.front().settings.elements[*index].ramp;
      const auto stop = selected_stop_ ? std::ranges::find(first, *selected_stop_, &core::GradientStop::id) : first.end();
      if (stop == first.end() || first.size() != element.ramp.size()) return {};
      const auto& mapped = element.ramp[std::size_t(stop - first.begin())];
      property = core::lens_flare_ramp_stop_field(element.id, mapped.id, field.substr(5));
    } else {
      property = core::lens_flare_element_field(element.id, field);
    }
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  }
  return result;
}

core::EffectProperties LensFlareElementControls::element_patch(
    const std::function<void(core::LensFlareElementPatch&)>& fill) const {
  return selected_ ? patch_for(*selected_, fill) : core::EffectProperties{};
}

core::EffectProperties LensFlareElementControls::patch_for(
    const core::Uuid& element, const std::function<void(core::LensFlareElementPatch&)>& fill) const {
  core::EffectProperties properties;
  const auto entries = host_.targets();
  if (entries.empty()) return properties;
  auto& patch = properties.lens_flare_element.emplace();
  patch.source_effect = entries.front().selection.effect;
  patch.element = element;
  fill(patch);
  return properties;
}

void LensFlareElementControls::refresh(const std::vector<LensFlareTarget>& entries) {
  if (entries.empty()) return;
  const auto& elements = entries.front().settings.elements;
  const auto& settings = entries.front().settings;
  // The canvas ghost markers, this list and the Lens Designer's list share the
  // window's component selection (an element or a group).
  if (const auto stored = selected_effect_component(*this, editor_, entries.front().selection.effect);
      stored && stored != (selected_group_ ? selected_group_ : selected_)) {
    if (index_of(elements, *stored)) {
      selected_ = stored;
      selected_group_.reset();
      selected_stop_.reset();
    } else if (core::find_lens_flare_group(settings, *stored)) {
      selected_group_ = stored;
      selected_stop_.reset();
    }
  }
  if (selected_group_ && !core::find_lens_flare_group(settings, *selected_group_)) selected_group_.reset();
  if (!selected_ || !index_of(elements, *selected_)) {
    selected_.reset();
    if (!elements.empty()) selected_ = elements.front().id;
  }
  // The rows rebuild only when the list itself changes. A new selection moves the
  // current row and rebuilds the attributes below it: the row a press selects must
  // stay in place, or that press could never become a drag.
  const bool editable = compatible(entries);
  const bool grouped = groups_compatible(entries);
  std::vector<std::string> list{editable ? "compatible" : "mixed", grouped ? "groups" : "mixed groups"};
  for (const auto& element : elements) {
    list.emplace_back(element.id.text());
    list.emplace_back(core::lens_flare_enum_name(element.kind));
    list.push_back(element.name);
    list.push_back(element.group ? std::string(element.group->text()) : std::string());
  }
  for (const auto& group : settings.groups) {
    list.emplace_back(group.id.text());
    list.push_back(group.name);
  }
  std::vector<std::string> attributes{editable ? "compatible" : "mixed", grouped ? "groups" : "mixed groups"};
  if (const auto* group = selected_group(entries.front())) {
    attributes.insert(attributes.end(), {"group", std::string(group->id.text()), group->name});
  } else if (const auto* element = selected(entries.front())) {
    attributes.insert(attributes.end(), {"element", std::string(element->id.text()),
                                         std::string(core::lens_flare_enum_name(element->kind)), element->name,
                                         std::to_string(element->ramp.size())});
  }
  if (list != list_structure_) {
    list_structure_ = std::move(list);
    rebuild_list(entries);
  } else {
    show_current_row();
  }
  if (attributes != structure_) {
    structure_ = std::move(attributes);
    rebuild_attributes(entries);
  }
  refresh_values(entries);
}

bool LensFlareElementControls::select(const core::Uuid& component) {
  const auto entries = host_.targets();
  if (entries.empty()) return false;
  if (index_of(entries.front().settings.elements, component)) {
    selected_ = component;
    selected_group_.reset();
  } else if (core::find_lens_flare_group(entries.front().settings, component)) {
    selected_group_ = component;
  } else {
    return false;
  }
  selected_stop_.reset();
  select_effect_component(*this, editor_, entries.front().selection.effect, component);
  refresh(entries);
  return true;
}

void LensFlareElementControls::rebuild_list(const std::vector<LensFlareTarget>& entries) {
  list_updates_.clear();
  list_bindings_ = AuthoredControlBindings{};
  tree_ = nullptr;
  if (list_content_) {
    list_content_->hide();
    list_content_->deleteLater();
  }
  auto* content = new QWidget(this);
  list_content_ = content;
  auto* layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  layout->setAlignment(Qt::AlignTop);
  build_list(*layout, entries.front());
  tree_->setEnabled(compatible(entries));
  // The list stays above the attributes, which may be kept.
  layout_->insertWidget(0, content);
}

void LensFlareElementControls::rebuild_attributes(const std::vector<LensFlareTarget>& entries) {
  cancel_editing();
  colors_.clear();
  updates_.clear();
  bindings_ = AuthoredControlBindings{};
  if (content_) {
    for (auto* widget : content_->findChildren<QWidget*>())
      if (auto* section = dynamic_cast<CollapsibleAttributeSection*>(widget))
        folds_[section->sectionKey()] = section->expanded();
    content_->hide();
    content_->deleteLater();
  }
  auto* content = new QWidget(this);
  content_ = content;
  auto* layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  layout->setAlignment(Qt::AlignTop);
  if (compatible(entries)) {
    if (const auto* group = selected_group(entries.front())) {
      if (groups_compatible(entries)) build_group_attributes(*layout, *group);
    } else if (const auto* element = selected(entries.front())) {
      build_attributes(*layout, *element);
    }
  }
  layout_->addWidget(content);
}

void LensFlareElementControls::show_current_row() {
  if (!tree_) return;
  const auto current = selected_group_ ? selected_group_ : selected_;
  QTreeWidgetItem* row = nullptr;
  for (QTreeWidgetItemIterator it(tree_); *it && !row; ++it)
    if (current && core::Uuid{(*it)->data(0, Qt::UserRole).toString().toStdString()} == *current) row = *it;
  // Already current: leave the selection alone (a multi-selection for Group Selected).
  if (!row || tree_->currentItem() == row) return;
  const bool previous = refreshing_;
  refreshing_ = true;
  tree_->setCurrentItem(row);
  refreshing_ = previous;
}

void LensFlareElementControls::add_element(core::LensFlareElementKind kind, const std::optional<core::Uuid>& before,
                                           const std::optional<core::Uuid>& group, std::int32_t texture) {
  auto element = core::make_lens_flare_element(kind);
  element.group = group;
  if (kind == core::LensFlareElementKind::textured)
    element.texture = std::clamp<std::int32_t>(texture, 0, std::int32_t(core::kLensFlareOpticalTextures) - 1);
  const auto id = element.id;
  edit_list([&](std::vector<E>& elements) {
    auto at = elements.end();
    if (before) {
      at = std::ranges::find(elements, *before, &E::id);
    } else if (group) {
      // After the group's last member.
      for (auto it = elements.begin(); it != elements.end(); ++it)
        if (it->group == group) at = it + 1;
    }
    elements.insert(at, std::move(element));
  });
  select(id);
}

void LensFlareElementControls::edit_list(const std::function<void(std::vector<E>&)>& edit) {
  const auto entries = host_.targets();
  if (entries.empty() || !compatible(entries)) return;
  core::EffectProperties properties;
  auto& list = properties.lens_flare_elements.emplace();
  list.source_effect = entries.front().selection.effect;
  list.elements = entries.front().settings.elements;
  edit(list.elements);
  if (list.elements.size() > core::kLensFlareMaxElements) {
    host_.failed(QStringLiteral("A Lens Flare holds at most %1 elements").arg(core::kLensFlareMaxElements));
    return;
  }
  host_.apply(properties);
}

void LensFlareElementControls::build_list(QVBoxLayout& layout, const LensFlareTarget& first) {
  auto* tools = new QHBoxLayout;
  tools->setContentsMargins(0, 0, 0, 0);
  tools->setSpacing(5);
  auto* add = new MenuButton;
  add->setText(QStringLiteral("Add Element"));
  add->setObjectName(QStringLiteral("LensFlareAddElement"));
  bind_attribute_help(add, QStringLiteral("effect.item.lens_flare.add_element"));
  auto* menu = new QMenu(add);
  for (std::size_t kind = 0; kind < core::lens_flare_element_kind_labels.size(); ++kind)
    connect(menu->addAction(text(core::lens_flare_element_kind_labels[kind])), &QAction::triggered, this,
            [this, kind] { add_element(core::LensFlareElementKind(kind)); });
  add->setMenu(menu);
  tools->addWidget(add);
  auto* duplicate = new QToolButton;
  duplicate->setObjectName(QStringLiteral("LensFlareDuplicateElement"));
  set_icon_button(duplicate, u"copy-plus", QStringLiteral("Duplicate Element"), {16, 16});
  bind_attribute_help(duplicate, QStringLiteral("effect.item.lens_flare.duplicate_element"));
  connect(duplicate, &QToolButton::clicked, this, [this] {
    if (!selected_ || selected_group_) return;
    std::optional<core::Uuid> copy_id;
    edit_list([&](std::vector<E>& elements) {
      const auto at = index_of(elements, *selected_);
      if (!at) return;
      auto copy = core::duplicate_lens_flare_element(elements[*at]);
      copy_id = copy.id;
      elements.insert(elements.begin() + std::ptrdiff_t(*at + 1), std::move(copy));
    });
    if (copy_id) select(*copy_id);
  });
  tools->addWidget(duplicate);
  auto* group = new QToolButton;
  group->setObjectName(QStringLiteral("LensFlareGroupElements"));
  set_icon_button(group, u"folder-plus", QStringLiteral("Group Selected"), {16, 16});
  bind_attribute_help(group, QStringLiteral("effect.item.lens_flare.group_elements"));
  connect(group, &QToolButton::clicked, this, [this] { group_selected(); });
  tools->addWidget(group);
  auto* ungroup = new QToolButton;
  ungroup->setObjectName(QStringLiteral("LensFlareUngroup"));
  set_icon_button(ungroup, u"folder-open", QStringLiteral("Ungroup"), {16, 16});
  bind_attribute_help(ungroup, QStringLiteral("effect.item.lens_flare.ungroup"));
  connect(ungroup, &QToolButton::clicked, this, [this] { ungroup_selected(); });
  tools->addWidget(ungroup);
  auto* remove = new QToolButton;
  remove->setObjectName(QStringLiteral("LensFlareRemoveElement"));
  set_icon_button(remove, u"trash-2", QStringLiteral("Remove Element"), {16, 16});
  bind_attribute_help(remove, QStringLiteral("effect.item.lens_flare.remove_element"));
  connect(remove, &QToolButton::clicked, this, [this] {
    if (!tree_) return;
    std::vector<core::Uuid> removed;
    for (auto* item : tree_->selectedItems()) removed.emplace_back(item->data(0, Qt::UserRole).toString().toStdString());
    if (removed.empty() && selected_group_) removed.push_back(*selected_group_);
    if (removed.empty() && selected_) removed.push_back(*selected_);
    // A removed group takes its members with it.
    edit_structure([&](core::LensFlareSettings& settings) {
      const auto named = [&](const core::Uuid& id) { return std::ranges::find(removed, id) != removed.end(); };
      std::erase_if(settings.elements, [&](const E& element) {
        return named(element.id) || (element.group && named(*element.group));
      });
      std::erase_if(settings.groups, [&](const G& value) { return named(value.id); });
      return true;
    });
  });
  tools->addWidget(remove);
  tools->addStretch(1);
  layout.addLayout(tools);

  auto* tree = new FieldLayerTree;
  tree_ = tree;
  tree->setObjectName(QStringLiteral("LensFlareElementList"));
  tree->setAccessibleName(QStringLiteral("Lens Flare elements"));
  bind_attribute_help(tree, QStringLiteral("effect.item.lens_flare.elements"));
  tree->setEditTriggers(QAbstractItemView::EditKeyPressed);

  tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  const auto& elements = first.settings.elements;
  const auto& groups = first.settings.groups;
  std::vector<QTreeWidgetItem*> group_items(groups.size(), nullptr);
  const auto group_item = [&](const core::Uuid& id) -> QTreeWidgetItem* {
    const auto at = std::ranges::find(groups, id, &G::id);
    if (at == groups.end()) return nullptr;
    const auto index = std::size_t(at - groups.begin());
    if (!group_items[index]) group_items[index] = group_row(*tree, *at, index);
    return group_items[index];
  };
  for (std::size_t index = 0; index < elements.size(); ++index) {
    const auto& element = elements[index];
    auto* parent = element.group ? group_item(*element.group) : nullptr;
    auto* item = new QTreeWidgetItem;
    const auto name = element_label(element);
    item->setText(0, name);
    item->setData(0, Qt::UserRole, QString::fromStdString(std::string(element.id.text())));
    item->setData(0, kHierarchyNameRole, name);
    item->setData(0, kHierarchyStyledRole, true);
    item->setData(0, kHierarchyFieldLayerRole, true);
    item->setFlags((item->flags() | Qt::ItemIsEditable) & ~Qt::ItemIsDropEnabled);
    if (parent) parent->addChild(item);
    else tree->addTopLevelItem(item);
    if (selected_ && !selected_group_ && *selected_ == element.id) tree->setCurrentItem(item);

    auto* enabled = new QToolButton;
    enabled->setAutoRaise(true);
    enabled->setCheckable(true);
    enabled->setIconSize({14, 14});
    enabled->setAccessibleName(QStringLiteral("Enable %1").arg(name));
    enabled->setObjectName(QString::fromStdString(core::lens_flare_element_field(element.id, "enabled")));
    const auto id = element.id;
    list_bindings_.leading(editor_, enabled, {.animatable = true,
        .addresses = [this, id] { return element_addresses(id, "enabled"); },
        .property = core::lens_flare_element_field(id, "enabled")}, host_.changed, host_.failed, this);
    connect(enabled, &QToolButton::clicked, this, [this, id](bool on) {
      if (refreshing_) return;
      host_.apply(patch_for(id, [on](auto& patch) { patch.enabled = on; }));
    });
    auto* kind = row_icon(QString::fromLatin1(kKindIcons[std::size_t(element.kind)]),
                          text(core::lens_flare_element_kind_labels[std::size_t(element.kind)]));
    tree->setRowControls(item, new FieldLayerRowControls(parent ? 1 : 0, enabled, kind, solo_button(id, name)));
    list_updates_.push_back([this, enabled, index](const std::vector<LensFlareTarget>& entries) {
      const auto& first_element = entries.front().settings.elements[index];
      const bool mixed = std::ranges::any_of(entries, [&](const auto& t) {
        return t.settings.elements[index].enabled != first_element.enabled;
      });
      const QSignalBlocker blocker(enabled);
      enabled->setChecked(first_element.enabled);
      enabled->setProperty("vectoMixed", mixed);
      enabled->setIcon(ui_icon(mixed ? QStringLiteral("minus") : first_element.enabled ? QStringLiteral("check") : QStringLiteral("x"),
          {14, 14}, mixed ? "#858984" : first_element.enabled ? "#65AA72" : "#C06560"));
    });
  }
  // Empty groups list after every element.
  for (std::size_t index = 0; index < groups.size(); ++index) (void)group_item(groups[index].id);
  for (auto* item : group_items)
    if (item)
      item->setExpanded(std::ranges::find(collapsed_groups_, core::Uuid{item->data(0, Qt::UserRole).toString().toStdString()}) ==
                        collapsed_groups_.end());
  annotate_hierarchy_rows(*tree);
  connect(tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
    if (refreshing_ || !item) return;
    const core::Uuid id{item->data(0, Qt::UserRole).toString().toStdString()};
    if ((selected_group_ ? selected_group_ : selected_) != id) select(id);
  });
  connect(tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item) {
    if (refreshing_ || !item) return;
    const core::Uuid id{item->data(0, Qt::UserRole).toString().toStdString()};
    auto name = item->text(0).trimmed().left(int(core::kLensFlareMaxNameLength)).toStdString();
    if (item->data(0, kLensFlareGroupRole).toBool())
      host_.apply(group_patch(id, [&](auto& patch) { patch.name = std::move(name); }));
    else
      host_.apply(patch_for(id, [&](auto& patch) { patch.name = std::move(name); }));
  });
  connect(tree, &QTreeWidget::itemDoubleClicked, this, [this, tree](QTreeWidgetItem* item) {
    if (!item) return;
    // The inspector opens the Lens Designer on the element; the designer (and a
    // group row anywhere) renames the row instead.
    if (host_.edit_lens && !item->data(0, kLensFlareGroupRole).toBool()) {
      select(core::Uuid{item->data(0, Qt::UserRole).toString().toStdString()});
      host_.edit_lens();
      return;
    }
    tree->editItem(item, 0);
  });
  const auto folded = [this, tree](QTreeWidgetItem* item, bool collapsed) {
    if (refreshing_ || !item || !item->data(0, kLensFlareGroupRole).toBool()) return;
    const core::Uuid id{item->data(0, Qt::UserRole).toString().toStdString()};
    std::erase(collapsed_groups_, id);
    if (collapsed) collapsed_groups_.push_back(id);
    fit_rows(*tree, host_.list_height);
  };
  connect(tree, &QTreeWidget::itemCollapsed, this, [folded](QTreeWidgetItem* item) { folded(item, true); });
  connect(tree, &QTreeWidget::itemExpanded, this, [folded](QTreeWidgetItem* item) { folded(item, false); });
  tree->reordered = [this] { apply_tree(); };
  // A Lens Designer library chip dropped into the list adds that kind there.
  tree->acceptsMime = [](const QMimeData& mime) { return mime.hasFormat(QString::fromLatin1(kLensFlareElementKindMime)); };
  tree->droppedMime = [this, tree](const QMimeData& mime, const HierarchyDropLocation& location) {
    const auto token = mime.data(QString::fromLatin1(kLensFlareElementKindMime)).toStdString();
    auto kind = core::parse_lens_flare_enum<core::LensFlareElementKind>(token);
    // A library texture chip (LF-5): a Textured element of that texture.
    std::int32_t texture = 0;
    if (std::string_view(token).starts_with(kLensFlareTexturedToken)) {
      const auto name = std::string_view(token).substr(kLensFlareTexturedToken.size());
      const auto found = std::ranges::find(core::lens_flare_optical_texture_names, name);
      if (found == core::lens_flare_optical_texture_names.end()) return false;
      kind = core::LensFlareElementKind::textured;
      texture = std::int32_t(found - core::lens_flare_optical_texture_names.begin());
    }
    if (!kind) return false;
    // Group rows are top level, so a valid drop parent is a top-level row.
    auto* parent = location.parent.isValid() && !location.parent.parent().isValid()
        ? tree->topLevelItem(location.parent.row()) : nullptr;
    std::optional<core::Uuid> group;
    if (parent && parent->data(0, kLensFlareGroupRole).toBool())
      group = core::Uuid{parent->data(0, Qt::UserRole).toString().toStdString()};
    // The element now at the drop row follows the new one (a group row: its first member).
    std::optional<core::Uuid> before;
    auto* next = parent ? parent->child(location.index) : tree->topLevelItem(location.index);
    if (next && next->data(0, kLensFlareGroupRole).toBool()) next = next->childCount() ? next->child(0) : nullptr;
    if (next) before = core::Uuid{next->data(0, Qt::UserRole).toString().toStdString()};
    // At a group's end (no row follows) the element joins after its last member. The
    // list rebuilds after the drop finishes, not inside the drag loop.
    QTimer::singleShot(0, this, [this, kind = *kind, before, group, texture] {
      add_element(kind, before, group, texture);
    });
    return true;
  };
  fit_rows(*tree, host_.list_height);
  layout.addWidget(tree);
}

QToolButton* LensFlareElementControls::row_icon(QStringView icon, const QString& label) {
  auto* button = new QToolButton;
  button->setAutoRaise(true);
  button->setFixedSize(25, 25);
  button->setFocusPolicy(Qt::NoFocus);
  button->setObjectName(QStringLiteral("LensFlareRowIcon"));
  set_icon_button(button, icon, label, {16, 16});
  // The row selects, drags and opens; the list's help describes it. A hover frame
  // or a tooltip of its own would make the icon look like a button that does nothing.
  button->setToolTip({});
  button->setAttribute(Qt::WA_TransparentForMouseEvents);
  return button;
}

void LensFlareElementControls::preview_color(const std::function<core::Uuid(const E&)>& stop, std::string_view field,
                                             core::Color value, bool rgb_only) {
  if (!host_.begin()) return;
  const auto entries = host_.targets();
  const auto addressed = addresses(field);
  if (addressed.size() != entries.size()) return;
  std::vector<core::AnimationSample> values;
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const auto* element = selected(entries.front());
    if (!element) return;
    const auto index = *index_of(entries.front().settings.elements, element->id);
    const auto& target_element = entries[i].settings.elements[index];
    auto sample = value;
    if (rgb_only) {
      if (stop) {
        const auto id = stop(target_element);
        const auto found = std::ranges::find(target_element.ramp, id, &core::GradientStop::id);
        if (found != target_element.ramp.end()) sample.alpha = found->color.alpha;
      } else {
        sample.alpha = target_element.color.alpha;
      }
    }
    values.push_back({{}, addressed[i].owner, addressed[i].property, sample});
  }
  if (!host_.check(editor_.colors.edit_color_values(values, "Edit Lens Flare Color"))) return;
  host_.previewed();
}

QWidget* LensFlareElementControls::color(const QString& label) {
  auto* control = new CompactAppearanceColorControl(label, false,
      {[this] { return host_.begin(); }, [this](core::Color value) { preview_color({}, "color", value, false); },
       [this] { host_.commit(); }, [this] { host_.cancel(); }, {}, {}}, this, E{}.color, true);
  control->setObjectName(QStringLiteral("lens_flare.element.color"));
  control->setStableSamplingSource(true);
  control->configureAnimation(editor_, [this] { return addresses("color"); }, host_.changed, host_.failed);
  control->setSamplePreview([this](core::Color value) { preview_color({}, "color", value, true); });
  updates_.push_back([this, control](const std::vector<LensFlareTarget>& entries) {
    const auto* first = selected(entries.front());
    if (!first) return;
    const auto index = *index_of(entries.front().settings.elements, first->id);
    control->setColor(first->color);
    control->setMixedColor(std::ranges::any_of(entries, [&](const auto& t) {
      return t.settings.elements[index].color != first->color;
    }));
  });
  colors_.push_back(control);
  return control;
}

QWidget* LensFlareElementControls::ramp(std::vector<core::GradientStop> default_stops, const QString& caption) {
  auto* box = new QWidget(this);
  auto* layout = new QVBoxLayout(box);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  if (!caption.isEmpty()) layout->addWidget(new QLabel(caption, box));
  const auto current = [this]() -> std::vector<core::GradientStop> {
    const auto entries = host_.targets();
    const auto* element = entries.empty() ? nullptr : selected(entries.front());
    return element ? element->ramp : std::vector<core::GradientStop>{};
  };
  const auto stream_ramp = [this](std::vector<core::GradientStop> stops) {
    return host_.stream(element_patch([&](auto& patch) { patch.ramp = std::move(stops); }));
  };
  auto* ramp = new GradientRampControl({
      [this](const core::Uuid& id) {
        selected_stop_ = id;
        refresh_values(host_.targets());
      },
      [this, current, stream_ramp](double offset, core::Color value) {
        auto stops = current();
        if (stops.size() >= core::kLensFlareMaxRampStops) return;
        // A ray's or a Glow's ramp starts empty (LF-7): the first stop comes with
        // white ends, so the ramp is valid and still neutral until recoloured.
        if (stops.empty()) {
          const core::Color white{255, 255, 255, 255};
          stops.push_back({core::make_uuid_v7(), 0., white});
          stops.push_back({core::make_uuid_v7(), 1., white});
        }
        const auto id = core::make_uuid_v7();
        core::GradientStop stop{id, offset, value};
        stop.interpolation = core::inserted_stop_interpolation(stops, offset);
        stops.push_back(stop);
        if (stream_ramp(std::move(stops))) {
          selected_stop_ = id;
          host_.commit();
        }
      },
      [this] { return host_.begin(); },
      [current, stream_ramp](const core::Uuid& id, double offset) {
        auto stops = current();
        const auto found = std::ranges::find(stops, id, &core::GradientStop::id);
        if (found == stops.end()) return;
        found->offset = std::clamp(offset, 0., 1.);
        stream_ramp(std::move(stops));
      },
      [this, current, stream_ramp](const core::Uuid& id) {
        auto stops = current();
        if (stops.size() <= 2) return;
        std::erase_if(stops, [&](const auto& stop) { return stop.id == id; });
        if (stream_ramp(std::move(stops))) host_.commit();
      },
      [this] { host_.commit(); },
      [this] { host_.cancel(); },
      [this, current, stream_ramp](const std::vector<core::GradientStop>& value) {
        // Reset or paste: keep existing stop IDs by ordinal so their tracks stay.
        auto stops = value;
        const auto existing = current();
        for (std::size_t i = 0; i < stops.size(); ++i)
          stops[i].id = i < existing.size() ? existing[i].id : core::make_uuid_v7();
        return stream_ramp(std::move(stops));
      },
      [current, stream_ramp](const core::Uuid& id, double midpoint) {
        auto stops = current();
        const auto found = std::ranges::find(stops, id, &core::GradientStop::id);
        if (found == stops.end()) return;
        found->midpoint = midpoint;
        stream_ramp(std::move(stops));
      }}, box, std::move(default_stops));
  bind_gradient_swatch_copy(editor_, *ramp);
  ramp->setObjectName(QStringLiteral("lens_flare.element.ramp"));
  bind_attribute_help(ramp, QStringLiteral("effect.item.lens_flare.element.item.ramp"));
  layout->addWidget(ramp);

  auto* stop_color = new CompactAppearanceColorControl(QStringLiteral("Stop Color"), false,
      {[this] { return host_.begin(); },
       [this](core::Color value) {
         preview_color([this](const E& element) { return mapped_stop(element); }, "stop.color", value, false);
       },
       [this] { host_.commit(); }, [this] { host_.cancel(); }, {}, {}},
      box, core::GradientStop{}.color, true);
  stop_color->setObjectName(QStringLiteral("lens_flare.element.stop.color"));
  stop_color->configureAnimation(editor_, [this] { return addresses("stop.color"); }, host_.changed, host_.failed);
  colors_.push_back(stop_color);
  layout->addWidget(stop_color);

  auto* position = new ui::ScrubbableDoubleSpinBox(box);
  position->setObjectName(QStringLiteral("lens_flare.element.stop.offset"));
  position->setFieldLabel(QStringLiteral("Stop Position"));
  position->setAccessibleName(QStringLiteral("Lens Flare Ghost Ramp Stop Position"));
  position->setRange(0, 100);
  position->setDecimals(1);
  position->setSuffix(QStringLiteral(" %"));
  position->setDefaultValue(0);
  bindings_.leading(editor_, position, {.animatable = true, .addresses = [this] { return addresses("stop.offset"); },
      .property = "lens_flare.element.stop.offset"}, host_.changed, host_.failed, box);
  connect(position, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, current, stream_ramp](double value) {
    if (refreshing_ || !selected_stop_) return;
    auto stops = current();
    const auto found = std::ranges::find(stops, *selected_stop_, &core::GradientStop::id);
    if (found == stops.end()) return;
    found->offset = std::clamp(value / 100., 0., 1.);
    if (!host_.begin()) return;
    stream_ramp(std::move(stops));
  });
  connect(position, &QDoubleSpinBox::editingFinished, this, [this] { host_.commit(); });
  position->setEditingCanceledCallback([this] { host_.cancel(); });
  layout->addWidget(position);

  // The selected stop's section shape.
  auto* shape = new QWidget(box);
  auto* shape_row = new QHBoxLayout(shape);
  shape_row->setContentsMargins(0, 0, 0, 0);
  shape_row->setSpacing(5);
  auto* interpolation = gradient_stop_interpolation_combo(shape);
  interpolation->setObjectName(QStringLiteral("lens_flare.element.stop.interpolation"));
  auto* midpoint = gradient_stop_midpoint_field(shape);
  midpoint->setObjectName(QStringLiteral("lens_flare.element.stop.midpoint"));
  if (auto* key = bindings_.leading(editor_, interpolation, {.animatable = true,
          .addresses = [this] { return addresses("stop.interpolation"); },
          .property = "lens_flare.element.stop.interpolation"}, host_.changed, host_.failed, shape))
    shape_row->addWidget(key);
  shape_row->addWidget(interpolation, 1);
  if (auto* key = bindings_.leading(editor_, midpoint, {.animatable = true,
          .addresses = [this] { return addresses("stop.midpoint"); },
          .property = "lens_flare.element.stop.midpoint"}, host_.changed, host_.failed, shape))
    shape_row->addWidget(key);
  shape_row->addWidget(midpoint, 1);
  connect(interpolation, &QComboBox::activated, this, [this, current, stream_ramp, interpolation](int index) {
    if (refreshing_ || !selected_stop_) return;
    auto stops = current();
    const auto found = std::ranges::find(stops, *selected_stop_, &core::GradientStop::id);
    if (found == stops.end() || !host_.begin()) return;
    found->interpolation = gradient_stop_interpolation_at(interpolation, index);
    if (stream_ramp(std::move(stops))) host_.commit();
    else host_.cancel();
  });
  connect(midpoint, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, current, stream_ramp](double value) {
    if (refreshing_ || !selected_stop_) return;
    auto stops = current();
    const auto found = std::ranges::find(stops, *selected_stop_, &core::GradientStop::id);
    if (found == stops.end()) return;
    found->midpoint = std::clamp(value / 100., core::kGradientMidpointMinimum, core::kGradientMidpointMaximum);
    if (!host_.begin()) return;
    stream_ramp(std::move(stops));
  });
  connect(midpoint, &QDoubleSpinBox::editingFinished, this, [this] { host_.commit(); });
  midpoint->setEditingCanceledCallback([this] { host_.cancel(); });
  layout->addWidget(shape);

  updates_.push_back([this, ramp, stop_color, position, shape, interpolation, midpoint](
                         const std::vector<LensFlareTarget>& entries) {
    const auto* first = selected(entries.front());
    if (!first) return;
    const auto index = *index_of(entries.front().settings.elements, first->id);
    ramp->setStops(first->ramp, selected_stop_);
    selected_stop_ = ramp->selectedStop();
    bool mixed = false;
    for (const auto& t : entries) mixed |= t.settings.elements[index].ramp != first->ramp;
    ramp->setMixedValue(mixed);
    // An empty ramp (rays, a Glow, Lens Orbs: LF-7) has no stop to edit until one is added.
    stop_color->setVisible(!first->ramp.empty());
    position->setVisible(!first->ramp.empty());
    shape->setVisible(!first->ramp.empty());
    const auto stop = selected_stop_ ? std::ranges::find(first->ramp, *selected_stop_, &core::GradientStop::id)
                                     : first->ramp.end();
    const bool has_stop = stop != first->ramp.end();
    stop_color->setEnabled(has_stop);
    position->setEnabled(has_stop);
    shape->setEnabled(has_stop);
    if (!has_stop) return;
    show_gradient_stop_shape(interpolation, midpoint, first->ramp, *selected_stop_);
    stop_color->setColor(stop->color);
    stop_color->setMixedColor(false);
    const QSignalBlocker blocker(position);
    position->setValue(stop->offset * 100.);
  });
  return box;
}

core::Uuid LensFlareElementControls::mapped_stop(const E& element) const {
  const auto entries = host_.targets();
  const auto* first = entries.empty() ? nullptr : selected(entries.front());
  if (!first || !selected_stop_ || first->ramp.size() != element.ramp.size()) return {};
  const auto stop = std::ranges::find(first->ramp, *selected_stop_, &core::GradientStop::id);
  return stop == first->ramp.end() ? core::Uuid{} : element.ramp[std::size_t(stop - first->ramp.begin())].id;
}

void LensFlareElementControls::refresh_values(const std::vector<LensFlareTarget>& entries) {
  if (entries.empty()) return;
  const bool previous = refreshing_;
  refreshing_ = true;
  if (compatible(entries)) {
    for (const auto& update : list_updates_) update(entries);
    for (const auto& update : updates_) update(entries);
  }
  list_bindings_.refresh();
  bindings_.refresh();
  refreshing_ = previous;
}
} // namespace vecto::ui::windows
