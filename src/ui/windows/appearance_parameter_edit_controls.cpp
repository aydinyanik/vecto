#include "slice005_controls.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/node_graph.hpp"
#include "fx_settings_title.hpp"
#include "mask_source_sampler.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "vecto/core/mask_commands.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/fx_repeat.hpp"
#include "vecto/core/fx_graph.hpp"
#include "hierarchy_tree_style.hpp"
#include "node_fx_controls.hpp"
#include "vecto/core/style_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/data_gradient_field.hpp"
#include "vecto/core/published_frame.hpp"

namespace vecto::ui::windows {
namespace {
// Inverts the color and turns its hue 180 degrees: hue and saturation stay, HSL
// lightness flips (black <-> white, navy <-> light blue). Per channel this is
// c + 1 - (max + min) in the color's display encoding.
core::Color flip_lightness(core::Color color) {
  const auto space = color.space;
  const bool encoded_rgb = space == core::ColorSpace::srgb || space == core::ColorSpace::adobe_rgb ||
      space == core::ColorSpace::display_p3;
  auto rgb = encoded_rgb ? color : core::color_in_space(color, core::ColorSpace::srgb);
  const double high = std::max({rgb.red, rgb.green, rgb.blue});
  const double low = std::min({rgb.red, rgb.green, rgb.blue});
  const double shift = 1.0 - (high + low);
  rgb.red = std::clamp(rgb.red + shift, 0.0, 1.0);
  rgb.green = std::clamp(rgb.green + shift, 0.0, 1.0);
  rgb.blue = std::clamp(rgb.blue + shift, 0.0, 1.0);
  rgb.alpha = color.alpha;
  // Nothing converts back into a named ink, so a spot color stays its sRGB result.
  if (encoded_rgb || core::color_space_ink(space)) return rgb;
  return core::color_in_space(rgb, space);
}
} // namespace

void Slice005Controls::preview_gradient_edit(const core::ActionResult& result) {
  if (!result.ok) return fail(QString::fromStdString(result.message));
  if (!editor_.session.transaction_active()) return complete(result);
  // A ramp/parameter preview changes values, not appearance stack rows. Keep
  // focus, selection and layout intact; the gesture's completion refreshes the shell.
  select_row(rows_->currentItem());
  previewed_();
}

std::vector<core::AnimationPropertyAddress> Slice005Controls::appearance_compositing_addresses(std::string_view field) const {
  auto selected=selected_entries();
  if(selected.empty()) if(const auto current=selected_entry()) selected.push_back(*current);
  std::vector<core::AnimationPropertyAddress> result;
  for(const auto& entry:selected) {
    const auto property=core::appearance_compositing_property(entry.entry,field);
    if(core::animatable_property_type(editor_.session.document(),entry.target.id,property)) result.push_back({entry.target.id,property});
  }
  return result;
}

void Slice005Controls::filter_stroke_targets(std::vector<core::AppearanceEntrySelection>& selected,const core::AppearanceProperties& properties) {
  if(!core::has_stroke_animation_patch(properties) && !core::has_dash_animation_patch(properties)) return;
  std::erase_if(selected,[this,&properties](const auto& target) {
    if(!core::animatable_property_type(editor_.session.document(),target.target.id,
        core::stroke_animation_property(target.entry,"stroke_width"))) return true;
    if(properties.dash_edit) {
      const auto* entries=editor_.session.document().appearance.appearance_entries(target.target);
      if(!entries) return true;
      const auto entry=std::ranges::find(*entries,target.entry,&core::AppearanceEntry::id);
      return entry==entries->end() || properties.dash_edit->index>=entry->dash_pattern.size();
    }
    return false;
  });
}

void Slice005Controls::stream_selected(const core::AppearanceProperties& properties) {
  auto selected=gesture_entries_.empty() ? selected_entries() : gesture_entries_;
  if(selected.empty()) if(const auto current=selected_entry()) selected.push_back(*current);
  filter_stroke_targets(selected,properties);
  if(selected.empty()) return;
  const bool opens=!editor_.session.transaction_active();
  if(!begin_parameter_gesture("Appearance Parameter Gesture")) return;
  if(opens) gesture_entries_=selected;
  if(parameter_edit_.check(editor_.appearance.set_appearance_properties(selected,properties))) previewed_();
}

void Slice005Controls::edit_selected(const core::AppearanceProperties& properties) {
  auto selected=selected_entries();
  if(selected.empty()) if(const auto current=selected_entry()) selected.push_back(*current);
  filter_stroke_targets(selected,properties);
  if(selected.empty()) return;
  complete(editor_.appearance.set_appearance_properties(selected,properties));
}

FillSettingsControls& Slice005Controls::fill_settings() {
  if (fill_settings_) return *fill_settings_;
  const auto appearance_color = appearance_color_callbacks();
  auto* layout = fill_slot_;
#include "slice007_fill_context_setup.inc"
  guard_gradient_sampling(*fill_settings_);
  return *fill_settings_;
}

StrokeSettingsControls& Slice005Controls::stroke_settings() {
  if (stroke_settings_) return *stroke_settings_;
  const auto appearance_color = appearance_color_callbacks();
  auto* layout = stroke_slot_;
#include "slice009_stroke_context_setup.inc"
  guard_gradient_sampling(*stroke_settings_);
  return *stroke_settings_;
}

AppearanceColorSampler::Callbacks Slice005Controls::appearance_color_callbacks() {
  return {[this] { return appearance_color_session_->begin(); },
          [this](core::Color color) { appearance_color_session_->preview(color); },
          [this] { appearance_color_session_->commit(); },
          [this] { appearance_color_session_->cancel(); }, {}};
}

std::vector<core::AnimationPropertyAddress> Slice005Controls::material_addresses(std::string_view field, bool path) const {
  auto entries=selected_entries();
  if(entries.empty()) if(const auto selected=selected_entry()) entries.push_back(*selected);
  std::vector<core::AnimationPropertyAddress> result;
  for(const auto& entry:entries) {
    const auto property=path ? core::path_material_animation_property(entry.entry,field) : core::material_animation_property(entry.entry,field);
    if(core::animatable_property_type(editor_.session.document(),entry.target.id,property)) result.push_back({entry.target.id,property});
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> Slice005Controls::gradient_field_addresses(bool path) const {
  auto entries=selected_entries();
  if(entries.empty()) if(const auto selected=selected_entry()) entries.push_back(*selected);
  std::vector<core::AnimationPropertyAddress> fields;
  for(const auto& entry:entries) fields.push_back({entry.target.id,core::gradient_field_property(entry.entry,path)});
  return fields;
}

// A gradient sample publishes only if the document, selection and edited entries
// are unchanged since sampling began.
void Slice005Controls::guard_gradient_sampling(QWidget& controls) {
  for (auto* button : controls.findChildren<QPushButton*>()) {
    auto* sampler = dynamic_cast<GradientSamplerButton*>(button);
    if (!sampler) continue;
    sampler->setPublicationGuard([this] {
      const auto entries = selected_entries();
      const auto current = selected_entry();
      const auto revision = editor_.session.document().mutation_revision();
      const auto selection = editor_.session.selection();
      return [this,entries,current,revision,selection] {
        return !editor_.session.transaction_active() &&
            revision == editor_.session.document().mutation_revision() &&
            selection == editor_.session.selection() &&
            entries == selected_entries() && current == selected_entry();
      };
    });
  }
}

void Slice005Controls::set_shadow_color_default(core::EffectType type) {
  const auto color = core::default_effect_shadow_color(type);
  shadow_color_->setDefaultValue(color);
  shadow_default_ = color;
  if (shadow_picker_) shadow_picker_->setDefaultValue(color);
}

void Slice005Controls::refresh_inner_shadow_switch(const core::Document& sampled, core::EffectType type) {
  const bool active = type == core::EffectType::inner_shadow && current_effect_;
  inner_shadow_switch_->setVisible(active);
  if (active) {
    const auto* entries = sampled.effects.effect_entries(current_effect_->definition, current_effect_->effect);
    const auto found = entries ? std::ranges::find(*entries, current_effect_->effect, &core::EffectEntry::id)
                               : std::vector<core::EffectEntry>::const_iterator{};
    const bool highlight = entries && found != entries->end() && found->blend_mode == core::EffectBlendMode::screen;
    inner_shadow_switch_->setText(highlight ? QStringLiteral("Switch to Shadow") : QStringLiteral("Switch to Highlight"));
  }
}

void Slice005Controls::switch_inner_shadow_tone() {
  if (!current_effect_ || shadow_edit_ || editor_.session.transaction_active()) return;
  const auto targets = selected_effects_of_type(core::EffectType::inner_shadow);
  if (targets.empty()) return;
  const auto& displayed = editor_.session.displayed_document();
  const auto* entries = displayed.effects.effect_entries(current_effect_->definition, current_effect_->effect);
  if (!entries) return;
  const auto current = std::ranges::find(*entries, current_effect_->effect, &core::EffectEntry::id);
  if (current == entries->end() || current->type != core::EffectType::inner_shadow) return;

  // The inspected FX decides the blend direction so a mixed selection ends up uniform;
  // each FX flips the lightness of its own color.
  const bool to_highlight = current->blend_mode != core::EffectBlendMode::screen;
  const std::string label = to_highlight ? "Switch Inner Shadow to Highlight" : "Switch Inner Shadow to Shadow";
  std::vector<std::pair<core::EffectSelection, core::Color>> flipped;
  for (const auto& target : targets) {
    const auto value = application::color_edit_value(displayed,
        {target.definition, core::effect_animation_property(target.effect, "shadow_color")});
    if (!value) return fail(QStringLiteral("Effect color is unavailable"));
    flipped.emplace_back(target, flip_lightness(*value));
  }
  core::EffectProperties blend_edit;
  blend_edit.blend_mode = to_highlight ? core::EffectBlendMode::screen : core::EffectBlendMode::multiply;

  // One undo step; each edit takes the shared keyed/Auto Key path.
  if (!shadow_edit_.begin(label)) return;
  for (const auto& [target, color] : flipped) {
    core::EffectProperties color_edit;
    color_edit.shadow_color = color;
    if (!shadow_edit_.check(editor_.effects.set_effect_properties({target}, color_edit, label))) return;
  }
  if (!shadow_edit_.check(editor_.effects.set_effect_properties(targets, blend_edit, label))) return;
  shadow_edit_.commit([this](const core::ActionResult& result) { complete(result); });
}

void Slice005Controls::set_shadow_mixed_color(bool mixed) {
  shadow_color_->setMixedColor(mixed);
  shadow_mixed_ = mixed;
  if (shadow_picker_) shadow_picker_->setMixedColor(mixed);
}

ColorPickerPopover& Slice005Controls::shadow_picker() {
  if (shadow_picker_) return *shadow_picker_;
  shadow_picker_ = new ColorPickerPopover(
      {[this] { return begin_shadow_color_edit(); },
       [this](core::Color color) { preview_shadow_color(color); },
       [this] { commit_shadow_color_edit(); },
       [this] { cancel_shadow_color_edit(); },
       [this] { begin_shadow_exposure(); },
       [this](double stops) { return preview_shadow_exposure(stops); }}, nullptr);
  shadow_picker_->setAccessibleName(QStringLiteral("Shadow and glow color picker popout"));
  shadow_picker_->setDefaultValue(shadow_default_);
  shadow_picker_->setMixedColor(shadow_mixed_);
  shadow_color_keys_ = std::make_unique<ColorPickerAnimationBindings>(editor_, *shadow_picker_, QStringLiteral("Effect Color"),
      [this] { return effect_key_addresses("shadow_color"); },
      [this] { previewed_(); refresh(); }, failed_);
  for (const auto& key : shadow_color_keys_->keys()) effect_keys_.push_back(key.data());
  return *shadow_picker_;
}

void Slice005Controls::begin_shadow_exposure() {
  std::vector<core::AnimationPropertyAddress> addresses;
  for (const auto& effect : color_effects_) addresses.push_back({effect.definition,
      core::effect_animation_property(effect.effect, "shadow_color")});
  shadow_exposure_.begin(editor_, addresses);
  if (shadow_color_keys_) shadow_color_keys_->refresh();
}

void Slice005Controls::refresh_shadow_color() {
  std::optional<core::Color> first; bool mixed{};
  for (const auto& effect : color_effects_) {
    const auto value = application::color_edit_value(editor_.session.displayed_document(),
        {effect.definition, core::effect_animation_property(effect.effect, "shadow_color")});
    if (!value) continue;
    if (first && *first != *value) mixed = true;
    if (!first) first = value;
  }
  if (first) shadow_color_->setColor(*first);
  set_shadow_mixed_color(mixed);
  if (shadow_color_keys_) shadow_color_keys_->refresh();
}

bool Slice005Controls::preview_shadow_exposure(double stops) {
  if (!shadow_edit_ || !shadow_edit_.check(shadow_exposure_.preview(editor_, stops))) return false;
  refresh_shadow_color();
  previewed_();
  return true;
}

core::ActionResult Slice005Controls::add_or_preview_effect(core::EffectType type, bool preview) {
  const auto owner = primary_owner();
  if (!owner) return {false, "Select a drawable first"};
  auto target = selected_tag().value_or(*owner);
  std::size_t insertion = static_cast<std::size_t>(-1);
  if (const auto selected = selected_effect()) {
    if (const auto* effects = editor_.session.document().effects.effect_entries(selected->definition, selected->effect)) {
      const auto found = std::ranges::find(*effects, selected->effect, &core::EffectEntry::id);
      if (found != effects->end()) {
        target = selected->definition;
        insertion = static_cast<std::size_t>(found - effects->begin()) + 1;
      }
    }
  }
  const auto selection = type == core::EffectType::group ? selected_effects(false, true)
                                                        : std::vector<core::EffectSelection>{};
  return preview ? editor_.effects.begin_effect_preview(target, type, insertion, selection, true)
                 : editor_.effects.add_effect(target, type, insertion, selection, true);
}

void Slice005Controls::add_effect(core::EffectType type) { complete(add_or_preview_effect(type, false)); }

std::vector<core::AnimationPropertyAddress> Slice005Controls::effect_key_addresses(std::string_view field) const {
  std::vector<core::AnimationPropertyAddress> result;
  const bool legacy_light = field == "blur_radius" || field == "shadow_x" || field == "shadow_y" ||
      field == "shadow_color" || field == "shadow_opacity";
  for (const auto& effect : selected_effects(false, !legacy_light)) {
    core::AnimationPropertyAddress address{effect.definition,core::effect_animation_property(effect.effect,field)};
    if (core::animatable_property_type(editor_.session.document(),address.owner,address.property)) result.push_back(std::move(address));
  }
  return result;
}

std::vector<core::PathGradientStopSelection> Slice005Controls::corresponding_stops(const core::Uuid& stop, bool path) const {
  const auto primary=selected_entry();
  if (!primary || stop.empty()) return {};
  const auto stops=[&](const core::AppearanceEntrySelection& selection) -> const std::vector<core::GradientStop>* {
    const auto* entries=editor_.session.document().appearance.appearance_entries(selection.target);
    if(!entries) return nullptr;
    const auto found=std::ranges::find(*entries,selection.entry,&core::AppearanceEntry::id);
    if(found==entries->end()) return nullptr;
    // SWATCH-002: a linked gradient edits its swatch, so its stops are the swatch's.
    if(const auto* link=core::gradient_swatch_link(editor_.session.document(),
           {selection.target.id,core::gradient_field_property(selection.entry,path)}))
      if(const auto* swatch=editor_.session.document().swatches.find_swatch(link->swatch)) return &swatch->stops;
    if(path) return found->path_length_material ? &found->path_length_material->stops : nullptr;
    return found->kind==core::AppearanceEntryKind::fill && found->material.type!=core::FillMaterialType::solid &&
        found->material.type!=core::FillMaterialType::unknown ? &found->material.stops : nullptr;
  };
  const auto* source=stops(*primary); if(!source) return {};
  const auto point=std::ranges::find(*source,stop,&core::GradientStop::id); if(point==source->end()) return {};
  auto entries=gesture_entries_.empty() ? selected_entries() : gesture_entries_;
  if(entries.empty()) entries.push_back(*primary);
  std::vector<core::PathGradientStopSelection> result;
  for(const auto& entry:entries) {
    const auto* target=stops(entry); if(!target) continue;
    const auto index=core::corresponding_profile_index(std::size_t(point-source->begin()),source->size(),target->size());
    if(!index) return {};
    result.push_back({entry,(*target)[*index].id});
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> Slice005Controls::stop_key_addresses(
    const core::Uuid& stop,std::string_view field,bool path) const {
  std::vector<core::AnimationPropertyAddress> result;
  for(const auto& target:corresponding_stops(stop,path)) result.push_back({target.appearance.target.id,
      core::gradient_stop_animation_property(target.appearance.entry,target.stop,field,path)});
  return result;
}

std::vector<core::AppearanceEntrySelection> Slice005Controls::noise_entries(
    std::vector<core::AppearanceEntrySelection> entries,bool canonical) const {
  std::erase_if(entries,[&](const auto& selection) {
    const auto* values=editor_.session.displayed_document().appearance.appearance_entries(selection.target);
    if(!values) return true;
    const auto it=std::ranges::find(*values,selection.entry,&core::AppearanceEntry::id);
    return it==values->end() || it->kind!=core::AppearanceEntryKind::fill ||
      (it->material.type!=core::FillMaterialType::noise && (canonical ||
        (it->material.type!=core::FillMaterialType::perlin_fbm && it->material.type!=core::FillMaterialType::worley)));
  });
  return entries;
}

void Slice005Controls::append_effects(const core::StyleDefinitionIntent& definition,
                    const core::Uuid& tag) {
  std::vector<std::size_t> order;
  const auto append_scope = [&](auto&& self, std::optional<core::Uuid> parent) -> void {
    for (std::size_t index = 0; index < definition.effects.size(); ++index) {
      const auto& effect = definition.effects[index];
      if (effect.group != parent) continue;
      order.push_back(index);
      // FX Graph members get hidden rows: the graph editor shows them, and a selected
      // node's row lets the inspector show that FX's card.
      if (core::effect_container(effect.type) || effect.type == core::EffectType::fx_graph) self(self, effect.id);
    }
  };
  append_scope(append_scope, std::nullopt);
  for (const auto index : order) {
    const auto& effect = definition.effects[index];
    const QString name = effect.type == core::EffectType::mask ? mask_row_label(editor_.session.displayed_document(), definition.id, effect) : effect.type == core::EffectType::group
        ? QString::fromStdString(effect.group_name)
        : effect.type == core::EffectType::unknown
        ? QStringLiteral("Unsupported: %1").arg(
              QString::fromStdString(effect.type_discriminator))
        : QString::fromStdString(
              std::string(core::effect_type_display_name(effect.type)));
    int depth = 1;
    for (auto parent = effect.group; parent;) {
      ++depth;
      parent = std::ranges::find(definition.effects, *parent, &core::EffectEntry::id)->group;
    }
    auto* row = new QListWidgetItem(rows_);
    QStringList details;
    if (effect.type == core::EffectType::unknown) details.append(QStringLiteral("Unavailable"));
    if (!effect.enabled) details.append(QStringLiteral("Bypassed"));
    AppearanceRowsList::setRowPresentation(row, name,
        core::effect_container(effect.type) ? QStringLiteral("folder") : QStringLiteral("fx"),
        depth, effect.enabled, details.join(QStringLiteral(" · ")));
    if (const auto* sampled = editor_.session.displayed_document().effects.effect_entries(definition.id)) {
      const auto found = std::ranges::find(*sampled, effect.id, &core::EffectEntry::id);
      row->setData(kHierarchyStruckRole, found != sampled->end() && core::fx_bypassed_by_repeat(*sampled, *found));
    }
    row->setData(Qt::UserRole, QStringLiteral("effect"));
    row->setData(Qt::UserRole + 1, QString::fromStdString(definition.id.text()));
    row->setData(Qt::UserRole + 3, QString::fromStdString(effect.id.text()));
    row->setData(Qt::UserRole + 4, static_cast<qulonglong>(index));
    row->setData(Qt::UserRole + 5, QString::fromStdString(tag.text()));
    row->setData(Qt::UserRole + 6, static_cast<int>(effect.type));
    row->setData(Qt::UserRole + 7, core::effect_container(effect.type));
    if (core::effect_container(effect.type)) row->setFlags(row->flags() | Qt::ItemIsDropEnabled);
    row->setToolTip(effect.type == core::EffectType::fx_graph ? attribute_tooltip(QStringLiteral("FxGraphRow"))
        : core::effect_container(effect.type)
        ? QStringLiteral("Drop selected effects on this group to move inside. Select it, then use Add FX to add an effect.")
        : QStringLiteral("Ctrl-click to toggle selection; Shift-click for a range. Drag onto a group or between rows; drop below the stack to move outside groups."));
    row->setHidden(core::fx_graph_container_of(definition.effects, effect) != nullptr);
    row->setData(Qt::AccessibleTextRole,
        QStringLiteral("Effect %1, processing position %2, %3").arg(name).arg(index + 1)
            .arg(effect.enabled ? QStringLiteral("enabled") : QStringLiteral("bypassed")));
    const auto editor_effect = editor_.session.selected_effect();
    const bool restore_editor_effect = !current_entry_ && !current_effect_ && editor_effect &&
        editor_effect->definition == definition.id && editor_effect->effect == effect.id;
    if ((current_effect_ && current_effect_->definition == definition.id &&
         current_effect_->effect == effect.id) || restore_editor_effect)
      rows_->setCurrentItem(row);
  }
}

void Slice005Controls::append_graph_effect_row(const core::Uuid& owner, const core::NodeGraphTag& graph,
                                               std::size_t index, bool hidden) {
  const auto& effect = core::graph_effects(graph)[index];
  const auto* node = core::graph_node(graph, effect.id);
  const auto name = node && !node->name.empty() ? QString::fromStdString(node->name)
                                                : QString::fromUtf8(core::effect_type_display_name(effect.type).data());
  auto* row = new QListWidgetItem(rows_);
  AppearanceRowsList::setRowPresentation(row, name, QStringLiteral("fx"), 0, effect.enabled,
                                         effect.enabled ? QString{} : QStringLiteral("Bypassed"));
  row->setData(Qt::UserRole, QStringLiteral("effect"));
  row->setData(Qt::UserRole + 1, QString::fromStdString(owner.text()));
  row->setData(Qt::UserRole + 3, QString::fromStdString(effect.id.text()));
  row->setData(Qt::UserRole + 4, static_cast<qulonglong>(index));
  row->setData(Qt::UserRole + 5, QString::fromStdString(graph.id.text()));
  row->setData(Qt::UserRole + 6, static_cast<int>(effect.type));
  row->setData(Qt::UserRole + 7, false);
  row->setData(kAppearanceGraphRowRole, true);
  row->setFlags(row->flags() & ~Qt::ItemIsDragEnabled);
  row->setHidden(hidden);
  const auto editor_effect = editor_.session.selected_effect();
  const bool restore_editor_effect = !current_entry_ && !current_effect_ && editor_effect &&
      editor_effect->definition == owner && editor_effect->effect == effect.id;
  if ((current_effect_ && current_effect_->definition == owner && current_effect_->effect == effect.id) ||
      restore_editor_effect)
    rows_->setCurrentItem(row);
}

void Slice005Controls::append_graph_effects(const core::Uuid& owner) {
  const auto* object = editor_.session.document().object_of(owner);
  if (!object) return;
  for (const auto& graph : object->node_graphs)
    for (std::size_t index = 0; index < core::graph_effects(graph).size(); ++index)
      append_graph_effect_row(owner, graph, index, true);
}

std::optional<core::EffectSelection> Slice005Controls::graph_list_head() const {
  if (!host_effect_inspector_ || audio_mode_) return std::nullopt;
  const auto effect = editor_.session.selected_effect();
  const auto* graph = effect ? core::graph_effect_tag(editor_.session.document(), effect->definition, effect->effect)
                             : nullptr;
  if (!graph) return std::nullopt;
  const auto head = core::graph_image_chain_owner(*graph, effect->effect);
  if (head.empty()) return std::nullopt;
  return core::EffectSelection{effect->definition, head};
}

std::optional<core::AppearanceTarget> Slice005Controls::rasterize_scope() const {
  const auto head = graph_list_head();
  if (!head || !core::graph_appearance_member(editor_.session.document(), head->definition, head->effect))
    return std::nullopt;
  return core::AppearanceTarget{core::AppearanceOwnerKind::graph_node, head->definition, head->effect};
}

void Slice005Controls::append_graph_list(const core::EffectSelection& head) {
  const auto* graph = core::graph_effect_tag(editor_.session.document(), head.definition, head.effect);
  if (!graph) return;
  const auto effects = core::graph_effects(*graph);
  const auto index_of = [&](const core::Uuid& id) {
    return static_cast<std::size_t>(std::ranges::find(effects, id, &core::EffectEntry::id) - effects.begin());
  };
  const auto head_index = index_of(head.effect);
  if (head_index == effects.size()) return;
  const auto& entry = effects[head_index];
  const auto* node = core::graph_node(*graph, head.effect);
  stack_heading_->setText(node && !node->name.empty() ? QString::fromStdString(node->name)
                                                      : QString::fromUtf8(core::effect_type_display_name(entry.type).data()));
  // The head's own row stays hidden: its settings show below the list while it is selected.
  append_graph_effect_row(head.definition, *graph, head_index, true);
  if (core::graph_appearance_effect(entry.type)) {
    append_entries({core::AppearanceOwnerKind::graph_node, head.definition, head.effect}, entry.rasterize_appearance,
                   stack_heading_->text(), std::nullopt);
    if (entry.rasterize_appearance.empty()) {
      auto* row = new QListWidgetItem(QStringLiteral("Draws nothing · use Add Fill or Add Stroke"), rows_);
      row->setFlags(Qt::ItemIsEnabled);
    }
  }
  const auto chain = core::graph_image_chain(*graph, head.effect);
  for (const auto& id : chain) {
    const auto index = index_of(id);
    if (index < effects.size()) append_graph_effect_row(head.definition, *graph, index, false);
  }
  if (chain.empty() && !core::graph_appearance_effect(entry.type)) {
    auto* row = new QListWidgetItem(QStringLiteral("No FX follow this node · wire FX after it in the graph"), rows_);
    row->setFlags(Qt::ItemIsEnabled);
  }
}

void Slice005Controls::select_graph_node(const core::EffectSelection& node) {
  if (editor_.session.selected_effect() == node) return;
  // Deferred: selecting rebuilds this list, which must not happen inside its own signal.
  QTimer::singleShot(0, this, [this, node] {
    const auto result = editor_.session.select_effect(node);
    if (!result.ok) return fail(QString::fromStdString(result.message));
    // The node graph shows the same node selected.
    const auto* graph = core::graph_effect_tag(editor_.session.document(), node.definition, node.effect);
    if (graph && node_graph_selection()) node_graph_selection()({node.definition, graph->id}, node.effect);
    changed_();
  });
}

std::optional<core::EffectSelection> Slice005Controls::selected_effect() const {
  const auto* row = rows_->currentItem();
  if (!row || row->data(Qt::UserRole).toString() != QStringLiteral("effect"))
    return std::nullopt;
  return core::EffectSelection{
      core::Uuid{row->data(Qt::UserRole + 1).toString().toStdString()},
      core::Uuid{row->data(Qt::UserRole + 3).toString().toStdString()}};
}

std::vector<core::EffectSelection> Slice005Controls::selected_effects(bool light_only, bool include_spectral) const {
  std::vector<core::EffectSelection> result;
  const auto eligible = [light_only, include_spectral](core::EffectType type) {
    if (type == core::EffectType::spectral_refraction) return include_spectral && !light_only;
    return !light_only || core::effect_category(type) == core::EffectCategory::light_and_shadow;
  };
  for (const auto* row : rows_->selectedItems()) {
    if (row->data(Qt::UserRole).toString() != QStringLiteral("effect")) continue;
    const auto type = static_cast<core::EffectType>(row->data(Qt::UserRole + 6).toInt());
    if (!eligible(type)) continue;
    result.push_back({core::Uuid{row->data(Qt::UserRole + 1).toString().toStdString()},
                      core::Uuid{row->data(Qt::UserRole + 3).toString().toStdString()}});
  }
  if (result.empty()) if (const auto current = selected_effect())
    if (eligible(static_cast<core::EffectType>(rows_->currentItem()->data(Qt::UserRole + 6).toInt())))
      result.push_back(*current);
  return result;
}

std::vector<core::EffectSelection> Slice005Controls::selected_effects_of_type(core::EffectType type) const {
  if (type == core::EffectType::unknown) return selected_effects(); // Common FX attributes.
  std::vector<core::EffectSelection> result;
  const auto current = selected_effect();
  const auto* current_row = rows_->currentItem();
  if (current && current_row && current_row->data(Qt::UserRole + 6).toInt() ==
      static_cast<int>(type)) result.push_back(*current);
  for (const auto* row : rows_->selectedItems()) {
    if (row->data(Qt::UserRole).toString() != QStringLiteral("effect") ||
        row->data(Qt::UserRole + 6).toInt() != static_cast<int>(type)) continue;
    core::EffectSelection selection{
        core::Uuid{row->data(Qt::UserRole + 1).toString().toStdString()},
        core::Uuid{row->data(Qt::UserRole + 3).toString().toStdString()}};
    if (std::ranges::find(result, selection) == result.end())
      result.push_back(std::move(selection));
  }
  return result;
}

void Slice005Controls::settle_parameter_gesture_after_selection_change() {
  if (!parameter_edit_) return;
  const auto selected = editor_.session.inspected_selection().ordered;
  const auto target_selected = [&](const core::AppearanceTarget& target) {
    if (target.kind == core::AppearanceOwnerKind::base)
      return std::ranges::find(selected, target.id) != selected.end();
    const auto owners = editor_.session.document().appearance.style_owners(target.id);
    return std::ranges::any_of(owners, [&](const core::Uuid& owner) {
      return std::ranges::find(selected, owner) != selected.end();
    });
  };
  const bool entries_still_selected = std::ranges::all_of(
      gesture_entries_, [&](const core::AppearanceEntrySelection& entry) {
        return target_selected(entry.target);
      });
  const bool effects_still_selected = std::ranges::all_of(
      gesture_effects_, [&](const core::EffectSelection& effect) {
        const auto owners = editor_.session.document().appearance.style_owners(effect.definition);
        return std::ranges::any_of(owners, [&](const core::Uuid& owner) {
          return std::ranges::find(selected, owner) != selected.end();
        });
      });
  if (entries_still_selected && effects_still_selected) return;
  parameter_edit_.commit([this](const core::ActionResult& result) {
    if (!result.ok) fail(QString::fromStdString(result.message));
  });
}

QWidget* Slice005Controls::effect_fields_page() const { return advanced_effect_->fieldsPage(); }

QWidget* Slice005Controls::effect_mask_page() const { return advanced_effect_->maskInputPage(); }

QWidget* Slice005Controls::effect_compositing_page() const { return compositing_page_; }

void Slice005Controls::prebuild_effect_controls() { advanced_effect_->prebuild(); }

void Slice005Controls::set_inspect_requested(std::function<void(core::Uuid)> callback,
                           bool host_effect_inspector) {
  inspect_requested_ = std::move(callback);
  host_effect_inspector_ = host_effect_inspector;
}

void Slice005Controls::set_style_scope(std::optional<core::Uuid> style) { style_scope_ = style; }

void Slice005Controls::set_entry_selection_changed(EntrySelectionChanged callback) {
  entry_selection_changed_ = std::move(callback);
}

QVBoxLayout* Slice005Controls::setup_inspection_groups(QVBoxLayout* layout) {
  // Shared full-width group titles; the FX Settings title names the FX's first group.
  const auto section = [this](QString name, QString title, QLabel** heading) {
    auto* group = new QWidget(parameters_);
    group->setObjectName(name); group->setAccessibleName(title);
    auto* contents = new QVBoxLayout(group);
    contents->setContentsMargins(0, 0, 0, 0); contents->setSpacing(5);
    auto* label = *heading = new AttributeGroupTitle(title, group);
    contents->addWidget(label);
    return group;
  };
  compositing_group_ = section(QStringLiteral("EffectCompositingGroup"), QStringLiteral("Compositing"), &compositing_title_);
  compositing_group_->layout()->addWidget(common_controls_);
  stroke_common_controls_ = new QWidget(compositing_group_);
  auto* stroke = new QGridLayout(stroke_common_controls_);
  stroke->setContentsMargins(0, 0, 0, 0); stroke->setSpacing(8);
  stroke->setColumnStretch(2, 1); stroke->setColumnStretch(4, 1);
  stroke->addWidget(new AttributeSectionDivider(stroke_common_controls_), 0, 0, 1, 5);
  auto* blend_label = new QLabel(QStringLiteral("Blend"), stroke_common_controls_);
  blend_label->setBuddy(appearance_blend_); stroke->addWidget(blend_label, 1, 1);
  auto* opacity_label = new QLabel(QStringLiteral("Opacity"), stroke_common_controls_);
  opacity_label->setBuddy(opacity_); stroke->addWidget(opacity_label, 1, 3);
  compositing_group_->layout()->addWidget(stroke_common_controls_);
  stroke_common_controls_->hide();
  layout->insertWidget(0, compositing_group_);
  compositing_page_ = new QScrollArea(this);
  compositing_page_->setObjectName(QStringLiteral("EffectCompositingPage"));
  compositing_page_->setFrameShape(QFrame::NoFrame);
  compositing_page_->setWidgetResizable(true);
  compositing_page_->setStyleSheet(standard_scrollbar_theme());
  auto* content = new QWidget(compositing_page_);
  auto* contents = new QVBoxLayout(content);
  contents->setContentsMargins(6, 6, 6, 6); contents->setSpacing(5);
  contents->addStretch(1);
  compositing_page_->setWidget(content);
  compositing_page_->hide();
  fx_settings_group_ = section(QStringLiteral("EffectSettingsGroup"), QStringLiteral("FX Settings"), &fx_settings_title_);
  layout->addWidget(fx_settings_group_);
  return static_cast<QVBoxLayout*>(fx_settings_group_->layout());
}

void Slice005Controls::inspect_row(QListWidgetItem* row) {
  if (audio_mode_) { inspect_audio_row(row); return; }
  if (!row) return;
  const auto kind = row->data(Qt::UserRole).toString();
  if (kind != QStringLiteral("effect") && kind != QStringLiteral("tag")) return;
  const core::Uuid tag{row->data(Qt::UserRole +
      (kind == QStringLiteral("tag") ? 1 : 5)).toString().toStdString()};
  std::optional<core::EffectSelection> effect;
  if (kind == QStringLiteral("effect"))
    effect = core::EffectSelection{
        core::Uuid{row->data(Qt::UserRole + 1).toString().toStdString()},
        core::Uuid{row->data(Qt::UserRole + 3).toString().toStdString()}};
  const auto result = editor_.session.select_effect(effect);
  if (!result.ok) return fail(QString::fromStdString(result.message));
  if (inspect_requested_) inspect_requested_(tag);
  else { changed_(); refresh(); }
}

void Slice005Controls::update_inspection_layout() {
  const auto effect = selected_effect();
  const bool inspecting = host_effect_inspector_ && effect && editor_.session.selected_effect() == effect;
  // A selected image-chain node keeps its chain in view above its settings.
  stack_controls_->setVisible(!inspecting || graph_list_head());
  unique_->setEnabled(selected_tag().has_value());
  parameters_->setVisible(inspecting || selected_entry().has_value());
  advanced_effect_->commonControls()->setVisible(inspecting);
  advanced_effect_->groupBehaviorControls()->setVisible(inspecting);
  compositing_title_->setVisible(inspecting);
  auto* compositing_parent = inspecting ? compositing_page_->widget() : parameters_;
  if (compositing_group_->parentWidget() != compositing_parent) {
    static_cast<QVBoxLayout*>(compositing_parent->layout())->insertWidget(0, compositing_group_);
    compositing_group_->show();
  }
  const auto inspected_type = inspecting
      ? static_cast<core::EffectType>(rows_->currentItem()->data(Qt::UserRole + 6).toInt())
      : core::EffectType::unknown;
  // Groups and FX Graphs have no settings beyond Compositing and their group rows; a
  // Rasterize or Set Appearance node's settings are its Fill and Stroke rows.
  const bool has_fx_settings = inspecting && inspected_type != core::EffectType::group &&
      inspected_type != core::EffectType::fx_graph && !core::graph_appearance_effect(inspected_type);
  if (has_fx_settings) {
    const auto title = fx_settings_title(inspected_type);
    fx_settings_title_->setText(title.toUpper()); fx_settings_title_->setAccessibleName(title);
  }
  fx_settings_group_->setVisible(has_fx_settings);
  const bool stroke = !inspecting && selected_entry() &&
      rows_->currentItem()->data(Qt::UserRole + 6).toInt() == static_cast<int>(core::AppearanceEntryKind::stroke);
  stroke_common_controls_->setVisible(stroke);
  common_controls_->setVisible(!stroke);
  const bool opacity_visible = !opacity_->isHidden();
  const bool blend_visible = !appearance_blend_->isHidden();
  if (stroke) {
    auto* grid = static_cast<QGridLayout*>(stroke_common_controls_->layout());
    if (grid->indexOf(enabled_) < 0) {
      grid->addWidget(enabled_, 1, 0, Qt::AlignLeft);
      grid->addWidget(appearance_blend_, 1, 2);
      grid->addWidget(opacity_, 1, 4);
      enabled_->show(); appearance_blend_->show(); opacity_->show();
    }
  } else {
    if (inspecting && enabled_->parentWidget() != compositing_group_) {
      static_cast<QVBoxLayout*>(compositing_group_->layout())->insertWidget(2, enabled_, 0, Qt::AlignLeft);
      enabled_->show();
    } else if (!inspecting && common_layout_->indexOf(enabled_) < 0) {
      common_layout_->insertWidget(1, enabled_); enabled_->show();
    }
    if (common_layout_->indexOf(appearance_blend_) < 0) {
      common_layout_->insertWidget(3, appearance_blend_, 1);
      appearance_blend_->setVisible(blend_visible);
    }
  }
  // The light FX's color opacity is distinct from the common FX opacity.
  // Keep that existing field directly below its color, under the group title.
  if (inspecting && effect_parameter_layout_->indexOf(opacity_) < 0) {
    effect_parameter_layout_->addWidget(opacity_, 1, 0, 1, 2);
    opacity_->setVisible(opacity_visible);
    opacity_->setFieldLabel(QStringLiteral("Color Opacity"));
    opacity_->setObjectName(QStringLiteral("EffectColorOpacityField"));
  } else if (!inspecting) {
    if (!stroke && common_layout_->indexOf(opacity_) < 0) {
      common_layout_->insertWidget(4, opacity_, 1); opacity_->setVisible(opacity_visible);
    }
    opacity_->setFieldLabel(QStringLiteral("Opacity"));
    opacity_->setObjectName(QStringLiteral("AppearanceOpacityField"));
  }
}

void Slice005Controls::setup_add_mask_button(QHBoxLayout* layout) {
  if (audio_mode_) return;
  auto* button = new QPushButton(QStringLiteral("Add Mask"), this);
  add_mask_ = button;
  button->setObjectName("AppearanceAddMask");
  bind_attribute_help(button, "AppearanceAddMask");
  button->setToolTip(attribute_tooltip("AppearanceAddMask"));
  layout->insertWidget(1, button);
  connect(button, &QPushButton::clicked, this, [this] { add_selected_mask(); });
}

void Slice005Controls::add_selected_mask() {
  finish_parameter_gesture();
  core::ActionResult result;
  const auto owner = primary_owner();
  if (!owner) return fail(QStringLiteral("Select an object to add a Mask"));
  if (const auto effect = selected_effect()) result = editor_.masks.add({*owner}, effect->effect);
  else if (const auto entry = selected_entry()) result = editor_.masks.add({*owner}, entry->entry);
  else result = editor_.masks.add_to_selection(false);
  if (!result.ok) return fail(QString::fromStdString(result.message));
  auto* parent = window();
  const auto changed = changed_;
  const auto failed = failed_;
  changed();
  start_mask_source_sampler(editor_, parent, changed, failed);
}

void Slice005Controls::show_row_context_menu(const QPoint& position) {
  rows_->showContextMenu(position, [this](AppearanceRowCommand command) {
    if (command == AppearanceRowCommand::copy) copy_selected();
    else if (command == AppearanceRowCommand::paste) paste_selected();
    else if (command == AppearanceRowCommand::duplicate) duplicate_selected();
    else if (command == AppearanceRowCommand::remove) delete_selected();
    else if (command == AppearanceRowCommand::make_unique) {
      if (const auto tag = selected_tag()) complete(editor_.styles.make_style_unique(*tag));
    } else if (command == AppearanceRowCommand::remove_style) {
      if (const auto tag = selected_tag()) complete(editor_.styles.delete_style_tag(*tag));
    }
  });
}

bool Slice005Controls::queue_drop_reorder(QListWidgetItem* source, std::size_t destination) {
  // Graph FX follow their wiring, not a list order.
  if (source->data(kAppearanceGraphRowRole).toBool()) return false;
  if (source->data(Qt::UserRole).toString() == QStringLiteral("entry")) {
    const core::AppearanceEntrySelection selection{
        {static_cast<core::AppearanceOwnerKind>(source->data(Qt::UserRole + 2).toInt()),
         core::Uuid{source->data(Qt::UserRole + 1).toString().toStdString()},
         core::Uuid{source->data(kAppearanceTargetNodeRole).toString().toStdString()}},
        core::Uuid{source->data(Qt::UserRole + 3).toString().toStdString()}};
    current_entry_ = selection;
    current_effect_.reset();
    QTimer::singleShot(0, this, [this, selection, destination] {
      complete(editor_.appearance.move_appearance_entry(selection.target, selection.entry, destination));
    });
    return true;
  }
  if (source->data(Qt::UserRole).toString() == QStringLiteral("effect")) {
    const core::EffectSelection selection{
        core::Uuid{source->data(Qt::UserRole + 1).toString().toStdString()},
        core::Uuid{source->data(Qt::UserRole + 3).toString().toStdString()}};
    current_effect_ = selection;
    current_entry_.reset();
    QTimer::singleShot(0, this, [this, selection, destination] {
      complete(editor_.effects.move_effect(selection.definition, selection.effect, destination));
    });
    return true;
  }
  return false;
}

void Slice005Controls::copy_selected() {
  copied_entry_.reset();
  copied_effect_.reset();
  if (const auto effect = selected_effect()) copied_effect_ = *effect;
  else if (const auto entry = selected_entry()) copied_entry_ = *entry;
}

void Slice005Controls::paste_selected() {
  const auto* row = rows_->currentItem();
  if (!row) return;
  const auto insertion = static_cast<std::size_t>(
      row->data(Qt::UserRole + 4).toULongLong()) + 1U;
  if (copied_effect_) {
    const auto current = selected_effect();
    if (current && current->definition == copied_effect_->definition)
      complete(editor_.effects.duplicate_effect(copied_effect_->definition,
                                        copied_effect_->effect, insertion));
    return;
  }
  if (copied_entry_) {
    const auto current = selected_entry();
    if (current && current->target == copied_entry_->target)
      complete(editor_.appearance.duplicate_appearance_entry(copied_entry_->target,
                                                  copied_entry_->entry, insertion));
  }
}

void Slice005Controls::duplicate_selected() {
  if (const auto effect = selected_effect()) {
    complete(editor_.effects.duplicate_effect(effect->definition, effect->effect)); return;
  }
  const auto selected = selected_entry();
  if (selected) complete(editor_.appearance.duplicate_appearance_entry(selected->target, selected->entry));
}

void Slice005Controls::delete_selected() {
  if (const auto effects = selected_effects(); !effects.empty()) {
    complete(editor_.effects.delete_effects(effects)); return;
  }
  const auto selected = selected_entry();
  if (selected) complete(editor_.appearance.delete_appearance_entry(selected->target, selected->entry));
}

}  // namespace vecto::ui::windows
