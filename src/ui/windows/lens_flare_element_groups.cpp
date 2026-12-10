#include "lens_flare_element_controls.hpp"
#include "attribute_help.hpp"
#include "field_layer_tree.hpp"
#include "hierarchy_tree_style.hpp"
#include "lens_flare_solo.hpp"
#include "mixed_value_widgets.hpp"
#include "spectral_light_selection.hpp"
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QToolButton>
#include <algorithm>

// Element groups and Solo in the Lens Flare element list (LF-2b): group rows,
// Group Selected / Ungroup, drag in and out, and the selected group's values.
namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }

core::Uuid row_id(const QTreeWidgetItem* item) {
  return core::Uuid{item->data(0, Qt::UserRole).toString().toStdString()};
}

QString group_label(const core::LensFlareGroup& group) {
  return group.name.empty() ? QStringLiteral("Group") : QString::fromStdString(group.name);
}
} // namespace

bool LensFlareElementControls::groups_compatible(const std::vector<LensFlareTarget>& entries) const {
  if (entries.empty()) return false;
  const auto count = entries.front().settings.groups.size();
  return std::ranges::all_of(entries, [&](const auto& t) { return t.settings.groups.size() == count; });
}

std::vector<core::AnimationPropertyAddress> LensFlareElementControls::group_addresses(
    const std::optional<core::Uuid>& group, std::string_view field) const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto entries = host_.targets();
  if (!group || entries.empty() || !groups_compatible(entries)) return result;
  const auto& groups = entries.front().settings.groups;
  const auto found = std::ranges::find(groups, *group, &G::id);
  if (found == groups.end()) return result;
  const auto index = std::size_t(found - groups.begin());
  for (const auto& t : entries)
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect,
        core::lens_flare_group_field(t.settings.groups[index].id, field))});
  return result;
}

core::EffectProperties LensFlareElementControls::group_patch(
    const core::Uuid& group, const std::function<void(core::LensFlareGroupPatch&)>& fill) const {
  core::EffectProperties properties;
  const auto entries = host_.targets();
  if (entries.empty()) return properties;
  auto& patch = properties.lens_flare_group.emplace();
  patch.source_effect = entries.front().selection.effect;
  patch.group = group;
  fill(patch);
  return properties;
}

void LensFlareElementControls::edit_structure(const std::function<bool(core::LensFlareSettings&)>& edit) {
  const auto entries = host_.targets();
  if (entries.empty() || !compatible(entries)) return;
  auto settings = entries.front().settings;
  if (!edit(settings)) return;
  core::EffectProperties properties;
  properties.lens_flare_elements = core::LensFlareElementsEdit{entries.front().selection.effect,
                                                               std::move(settings.elements), std::move(settings.groups)};
  host_.apply(properties);
}

QToolButton* LensFlareElementControls::solo_button(const core::Uuid& component, const QString& name) {
  // Solo is a view state of the Lens Designer preview: never keyed, saved or rendered.
  // Only the designer's rows show it; nothing in the inspector could show its effect.
  if (!host_.solo) return nullptr;
  auto* solo = new QToolButton;
  solo->setAutoRaise(true);
  solo->setCheckable(true);
  solo->setFocusPolicy(Qt::NoFocus);
  solo->setIconSize({14, 14});
  solo->setObjectName(QStringLiteral("LensFlareSolo"));
  solo->setAccessibleName(QStringLiteral("Solo %1").arg(name));
  bind_attribute_help(solo, QStringLiteral("effect.item.lens_flare.solo"));
  const auto entries = host_.targets();
  const auto effect = entries.empty() ? core::Uuid{} : entries.front().selection.effect;
  const auto show = [solo, effect, component] {
    const bool on = LensFlareSolo::instance().soloed(effect, component);
    const QSignalBlocker blocker(solo);
    solo->setChecked(on);
    // Interface chrome colours through the shared theme mapping (accent when on).
    const auto tint = theme_color(QColor(on ? QStringLiteral("#D6924E") : QStringLiteral("#858984")), solo);
    solo->setIcon(ui_icon(QStringLiteral("scan"), {14, 14}, tint.name().toLatin1()));
  };
  show();
  LensFlareSolo::instance().listen(solo, show);
  connect(solo, &QToolButton::clicked, this, [effect, component] { LensFlareSolo::instance().toggle(effect, component); });
  return solo;
}

QTreeWidgetItem* LensFlareElementControls::group_row(FieldLayerTree& tree, const G& group, std::size_t index) {
  auto* item = new QTreeWidgetItem;
  const auto name = group_label(group);
  item->setText(0, name);
  item->setData(0, Qt::UserRole, QString::fromStdString(std::string(group.id.text())));
  item->setData(0, kLensFlareGroupRole, true);
  item->setData(0, kHierarchyNameRole, name);
  item->setData(0, kHierarchyStyledRole, true);
  item->setData(0, kHierarchyFieldLayerRole, true);
  item->setFlags(item->flags() | Qt::ItemIsEditable | Qt::ItemIsDropEnabled);
  tree.addTopLevelItem(item);
  if (selected_group_ && *selected_group_ == group.id) tree.setCurrentItem(item);

  auto* enabled = new QToolButton;
  enabled->setAutoRaise(true);
  enabled->setCheckable(true);
  enabled->setIconSize({14, 14});
  enabled->setAccessibleName(QStringLiteral("Enable %1").arg(name));
  enabled->setObjectName(QString::fromStdString(core::lens_flare_group_field(group.id, "enabled")));
  const auto id = group.id;
  list_bindings_.leading(editor_, enabled, {.animatable = true,
      .addresses = [this, id] { return group_addresses(id, "enabled"); },
      .property = core::lens_flare_group_field(id, "enabled")}, host_.changed, host_.failed, this);
  connect(enabled, &QToolButton::clicked, this, [this, id](bool on) {
    if (refreshing_) return;
    host_.apply(group_patch(id, [on](auto& patch) { patch.enabled = on; }));
  });
  tree.setRowControls(item, new FieldLayerRowControls(0, enabled, row_icon(u"folder", QStringLiteral("Group")),
                                                      solo_button(id, name)));
  list_updates_.push_back([this, enabled, index](const std::vector<LensFlareTarget>& entries) {
    if (!groups_compatible(entries) || index >= entries.front().settings.groups.size()) return;
    const auto& first_group = entries.front().settings.groups[index];
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) {
      return t.settings.groups[index].enabled != first_group.enabled;
    });
    const QSignalBlocker blocker(enabled);
    enabled->setChecked(first_group.enabled);
    enabled->setProperty("vectoMixed", mixed);
    enabled->setIcon(ui_icon(mixed ? QStringLiteral("minus") : first_group.enabled ? QStringLiteral("check") : QStringLiteral("x"),
        {14, 14}, mixed ? "#858984" : first_group.enabled ? "#65AA72" : "#C06560"));
  });
  return item;
}

void LensFlareElementControls::build_group_attributes(QVBoxLayout& layout, const G& group) {
  auto* title = new QLabel(group_label(group));
  title->setObjectName(QStringLiteral("LensFlareSelectedGroup"));
  layout.addWidget(title);
  const auto properties = core::lens_flare_group_properties();
  // References into the static table: the fields' callbacks keep them.
  const auto find = [&](std::string_view field) -> const core::LensFlareGroupProperty& {
    return *std::ranges::find(properties, field, &core::LensFlareGroupProperty::field);
  };
  // Strength and Stretch, then the Offset pair (related values share a row).
  for (const auto& [first_name, second_name] : std::array<std::array<std::string_view, 2>, 2>{{
           {"strength", "stretch"}, {"offset_x", "offset_y"}}}) {
    auto* row = new QWidget(this);
    auto* row_layout = new QHBoxLayout(row);
    row_layout->setContentsMargins(0, 0, 0, 0);
    row_layout->setSpacing(5);
    row_layout->addWidget(group_number(find(first_name)), 1);
    row_layout->addWidget(group_number(find(second_name)), 1);
    layout.addWidget(row);
  }
  layout.addWidget(group_tint());
}

QWidget* LensFlareElementControls::group_number(const core::LensFlareGroupProperty& spec) {
  const auto label = text(spec.label);
  auto* wrapper = ui::make_numeric_field(label, spec.default_value * spec.display_scale,
      {.accessible_name = QStringLiteral("Lens Flare Group ") + label, .minimum = spec.minimum * spec.display_scale,
       .maximum = spec.maximum * spec.display_scale, .decimals = 2, .step = 1., .suffix = text(spec.suffix)}, this);
  auto* field = wrapper->editor();
  const std::string id(spec.field);
  field->setObjectName(QStringLiteral("lens_flare.group.") + text(spec.field));
  bindings_.leading(editor_, field, {.animatable = true,
      .addresses = [this, id] { return group_addresses(selected_group_, id); },
      .property = std::string("lens_flare.group.") + id}, host_.changed, host_.failed, this);
  updates_.push_back([this, field, &spec](const std::vector<LensFlareTarget>& entries) {
    const auto* first = selected_group(entries.front());
    if (!first || !groups_compatible(entries)) return;
    const auto& groups = entries.front().settings.groups;
    const auto index = std::size_t(std::ranges::find(groups, first->id, &G::id) - groups.begin());
    const double value = (*first).*spec.member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) {
      return t.settings.groups[index].*spec.member != value;
    });
    set_numeric_mixed(*field, mixed, value * spec.display_scale);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, &spec](double value) {
    if (refreshing_ || !selected_group_) return;
    const double clamped = std::clamp(value / spec.display_scale, spec.minimum, spec.maximum);
    host_.stream(group_patch(*selected_group_, [&](auto& patch) { patch.*spec.patch = clamped; }));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { host_.commit(); });
  field->setEditingCanceledCallback([this] { host_.cancel(); });
  return wrapper;
}

QWidget* LensFlareElementControls::group_tint() {
  const auto preview = [this](core::Color value, bool rgb_only) {
    if (!host_.begin()) return;
    const auto entries = host_.targets();
    const auto addressed = group_addresses(selected_group_, "tint");
    if (addressed.empty() || addressed.size() != entries.size()) return;
    const auto* first = selected_group(entries.front());
    if (!first) return;
    const auto& groups = entries.front().settings.groups;
    const auto index = std::size_t(std::ranges::find(groups, first->id, &G::id) - groups.begin());
    std::vector<core::AnimationSample> values;
    for (std::size_t i = 0; i < entries.size(); ++i) {
      auto sample = value;
      if (rgb_only) sample.alpha = entries[i].settings.groups[index].tint.alpha;
      values.push_back({{}, addressed[i].owner, addressed[i].property, sample});
    }
    if (!host_.check(editor_.colors.edit_color_values(values, "Edit Lens Flare Group Tint"))) return;
    host_.previewed();
  };
  auto* control = new CompactAppearanceColorControl(QStringLiteral("Tint"), false,
      {[this] { return host_.begin(); }, [preview](core::Color value) { preview(value, false); },
       [this] { host_.commit(); }, [this] { host_.cancel(); }, {}, {}}, this, G{}.tint, true);
  control->setObjectName(QStringLiteral("lens_flare.group.tint"));
  control->setStableSamplingSource(true);
  control->configureAnimation(editor_, [this] { return group_addresses(selected_group_, "tint"); }, host_.changed,
                              host_.failed);
  control->setSamplePreview([preview](core::Color value) { preview(value, true); });
  updates_.push_back([this, control](const std::vector<LensFlareTarget>& entries) {
    const auto* first = selected_group(entries.front());
    if (!first || !groups_compatible(entries)) return;
    const auto& groups = entries.front().settings.groups;
    const auto index = std::size_t(std::ranges::find(groups, first->id, &G::id) - groups.begin());
    control->setColor(first->tint);
    control->setMixedColor(std::ranges::any_of(entries, [&](const auto& t) {
      return t.settings.groups[index].tint != first->tint;
    }));
  });
  colors_.push_back(control);
  return control;
}

void LensFlareElementControls::group_selected() {
  if (!tree_) return;
  std::vector<core::Uuid> members;
  for (auto* item : tree_->selectedItems())
    if (!item->data(0, kLensFlareGroupRole).toBool()) members.push_back(row_id(item));
  if (members.empty() && selected_ && !selected_group_) members.push_back(*selected_);
  if (members.empty()) return;
  std::optional<core::Uuid> created;
  edit_structure([&](core::LensFlareSettings& settings) {
    if (settings.groups.size() >= core::kLensFlareMaxGroups) {
      host_.failed(QStringLiteral("A Lens Flare holds at most %1 groups").arg(core::kLensFlareMaxGroups));
      return false;
    }
    created = core::group_lens_flare_elements(settings, members);
    return created.has_value();
  });
  if (created) select(*created);
}

void LensFlareElementControls::ungroup_selected() {
  const auto entries = host_.targets();
  if (entries.empty()) return;
  std::optional<core::Uuid> group = selected_group_;
  if (!group)
    if (const auto* element = selected(entries.front())) group = element->group;
  if (!group) return;
  const auto members_first = std::ranges::find(entries.front().settings.elements, group, &E::group);
  const auto next = members_first != entries.front().settings.elements.end() ? std::optional{members_first->id}
                                                                              : std::nullopt;
  edit_structure([&](core::LensFlareSettings& settings) { return core::ungroup_lens_flare(settings, *group); });
  selected_group_.reset();
  if (next) select(*next);
}

void LensFlareElementControls::apply_tree() {
  if (!tree_) return;
  // Rows in list order; a group row's children are its members. A group dropped
  // into another group keeps its own rows (one level of grouping).
  std::vector<std::pair<core::Uuid, std::optional<core::Uuid>>> order;
  std::vector<core::Uuid> group_order;
  const auto visit = [&](auto&& self, QTreeWidgetItem* item, std::optional<core::Uuid> group) -> void {
    if (item->data(0, kLensFlareGroupRole).toBool()) {
      group_order.push_back(row_id(item));
      for (int i = 0; i < item->childCount(); ++i) self(self, item->child(i), row_id(item));
      return;
    }
    order.emplace_back(row_id(item), group);
  };
  for (int i = 0; i < tree_->topLevelItemCount(); ++i) visit(visit, tree_->topLevelItem(i), std::nullopt);
  edit_structure([&](core::LensFlareSettings& settings) {
    std::vector<E> sorted;
    for (const auto& [id, group] : order) {
      const auto found = std::ranges::find(settings.elements, id, &E::id);
      if (found == settings.elements.end()) return false;
      sorted.push_back(*found);
      sorted.back().group = group;
    }
    std::vector<G> groups;
    for (const auto& id : group_order) {
      const auto* group = core::find_lens_flare_group(settings, id);
      if (!group) return false;
      groups.push_back(*group);
    }
    if (sorted.size() != settings.elements.size() || groups.size() != settings.groups.size()) return false;
    settings.elements = std::move(sorted);
    settings.groups = std::move(groups);
    return true;
  });
}
} // namespace vecto::ui::windows
