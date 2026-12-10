#include "hierarchy_material_tags.hpp"
#include "vecto/core/surface_material.hpp"
#include "hierarchy_model.hpp"
#include "attribute_tooltips.hpp"
#include "hierarchy_audio_fx.hpp"
#include "object_manager_flow_preferences.hpp"
#include "vecto/core/fx_repeat.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "constraint_kind_presentation.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "mask_labels.hpp"
#include "hierarchy_mask_rows.hpp"
#include "selection_set_reference_ui.hpp"

#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/attachment.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/fluid_intent.hpp"

#include <QtGui/QColor>
#include <span>

namespace vecto::ui::windows {

namespace {

using Kind = HierarchyRowKind;

QString text_of(const core::Uuid& id) { return QString::fromStdString(id.text()); }

QString visibility_symbol(core::Visibility value) {
  switch (value) {
  case core::Visibility::inherit:
    return QStringLiteral("◇");
  case core::Visibility::on:
    return QStringLiteral("◉");
  case core::Visibility::off:
    return QStringLiteral("⊘");
  }
  return QStringLiteral("◇");
}

QString object_kind_name(const core::Document& document, const core::Uuid& id, core::NodeKind kind) {
  switch (kind) {
  case core::NodeKind::physics_force: return QStringLiteral("wind");
  case core::NodeKind::physics_constraint: return QStringLiteral("hinge");
  case core::NodeKind::rectangle: return QStringLiteral("rectangle");
  case core::NodeKind::text: return QStringLiteral("text");
  case core::NodeKind::group:
    if (document.motion_tracking.find(id)) return QStringLiteral("motion-tracker");
    if (const auto* group = document.find_group(id); group && group->pattern) return QStringLiteral("pattern");
    if (const auto* group = document.find_group(id); group && group->live_paint) return QStringLiteral("paint-bucket");
    return document.layers_3d.find(id) ? QStringLiteral("layer-3d") : QStringLiteral("group");
  case core::NodeKind::layout: return QStringLiteral("layout");
  case core::NodeKind::bend:
    return QString::fromLatin1(core::deformer_kind_name(document.find_bend(id)->kind));
  case core::NodeKind::boolean_compound: return QStringLiteral("boolean");
  case core::NodeKind::blend: return QStringLiteral("blend");
  case core::NodeKind::circle: return QStringLiteral("circle");
  case core::NodeKind::arc: return QStringLiteral("arc");
  case core::NodeKind::pie: return QStringLiteral("pie");
  case core::NodeKind::star: return QStringLiteral("star");
  case core::NodeKind::polygon: return QStringLiteral("polygon");
  case core::NodeKind::donut: return QStringLiteral("donut");
  case core::NodeKind::line: return QStringLiteral("line");
  case core::NodeKind::arrow: return QStringLiteral("arrow");
  case core::NodeKind::capsule: return QStringLiteral("capsule");
  case core::NodeKind::cross: return QStringLiteral("cross");
  case core::NodeKind::spiral: return QStringLiteral("spiral");
  case core::NodeKind::gear: return QStringLiteral("gear");
  case core::NodeKind::trapezoid: return QStringLiteral("trapezoid");
  case core::NodeKind::parallelogram: return QStringLiteral("parallelogram");
  case core::NodeKind::speech_bubble: return QStringLiteral("speech-bubble");
  case core::NodeKind::heart: return QStringLiteral("heart");
  case core::NodeKind::cloud: return QStringLiteral("cloud");
  case core::NodeKind::crescent: return QStringLiteral("crescent");
  case core::NodeKind::teardrop: return QStringLiteral("teardrop");
  case core::NodeKind::tetromino: return QStringLiteral("tetromino");
  case core::NodeKind::rose: return QStringLiteral("rose");
  case core::NodeKind::maurer_rose: return QStringLiteral("maurer-rose");
  case core::NodeKind::lissajous: return QStringLiteral("lissajous");
  case core::NodeKind::hypocycloid: return QStringLiteral("hypocycloid");
  case core::NodeKind::fractal_curve: return QStringLiteral("fractal-curve");
  case core::NodeKind::pattern_grid: return QStringLiteral("pattern-grid");
  case core::NodeKind::qr_code: return QStringLiteral("qr-code");
  case core::NodeKind::barcode: return QStringLiteral("barcode");
  case core::NodeKind::grid: return QStringLiteral("grid");
  case core::NodeKind::background: return QStringLiteral("background");
  case core::NodeKind::material: return QStringLiteral("material-tag");
  case core::NodeKind::path: return QStringLiteral("path");
  case core::NodeKind::image: return QStringLiteral("image");
  case core::NodeKind::paint_layer: return QStringLiteral("paintbrush");
  case core::NodeKind::mask: return QStringLiteral("mask");
  case core::NodeKind::spline_3d: return QStringLiteral("spline-3d");
  case core::NodeKind::point_generator:
  case core::NodeKind::point_cloud: return QStringLiteral("point-cloud");
  case core::NodeKind::generate_modifier:
    return core::clones_child_sources(document.find_generate_modifier(id)->kind)
        ? QStringLiteral("cloner") : QStringLiteral("generate");
  case core::NodeKind::effector: {
    const auto effector = document.find_effector(id)->kind;
    return (effector == core::EffectorKind::shader
                ? QStringLiteral("Noise")
                : QString::fromLatin1(core::effector_kind_name(effector))) +
        QStringLiteral(" effector");
  }
  case core::NodeKind::field:
    return QString::fromLatin1(core::field_kind_name(document.find_field(id)->kind)) +
        QStringLiteral(" field");
  default: return QStringLiteral("instance");
  }
}

bool bypassable(core::NodeKind kind) {
  return kind == core::NodeKind::bend || kind == core::NodeKind::boolean_compound ||
      kind == core::NodeKind::blend || kind == core::NodeKind::generate_modifier ||
      kind == core::NodeKind::effector || kind == core::NodeKind::field ||
      kind == core::NodeKind::point_cloud || kind == core::NodeKind::point_generator || kind == core::NodeKind::mask;
}

const core::StyleDefinitionIntent* definition_of(const core::Document& document, const core::Uuid& tag_id) {
  const auto* tag = document.appearance.find_style_tag(tag_id);
  return tag ? document.appearance.find_style_definition(tag->definition) : nullptr;
}

const core::EffectEntry* effect_of(const core::StyleDefinitionIntent& definition, const core::Uuid& id) {
  const auto found = std::ranges::find(definition.effects, id, &core::EffectEntry::id);
  return found == definition.effects.end() ? nullptr : &*found;
}

// Visual and audio stacks use the same ordered effect/add-row construction.
template<class Effects, class Include>
void append_effect_rows(std::vector<HierarchyRowKey>& keys, const Effects& effects,
                        HierarchyRowKey effect_key, HierarchyRowKey add_key, Include include) {
  for (const auto& effect : effects) {
    if (!include(effect)) continue;
    effect_key.id = effect.id;
    keys.push_back(effect_key);
  }
  keys.push_back(std::move(add_key));
}

void append_audio_rows(std::vector<HierarchyRowKey>& keys, const core::Document& document,
                       const core::Uuid& owner, const core::Uuid& tag) {
  if (const auto* definition = core::audio_fx_definition(document, tag))
    append_effect_rows(keys, definition->audio_fx->effects, {Kind::audio_fx_effect, {}, owner, tag, {}, {}},
        {Kind::audio_fx_add_effect, tag, owner, tag, {}, {}}, [](const auto&) { return true; });
}

// Effect rows of one stack level: top-level effects of a style, or the
// children of an effect group, then the level's add row.
void append_effect_rows(std::vector<HierarchyRowKey>& keys, const core::StyleDefinitionIntent& definition,
                        const core::Uuid& owner, const core::Uuid& style,
                        const core::Uuid& group) {
  const auto in_group = [&](const core::EffectEntry& effect) {
    if (!effect.group) return false;
    const auto* container = effect_of(definition, *effect.group);
    // FX Graph members (and Masks bound to them) appear only in the graph editor.
    return container && (core::effect_container(container->type) || container->type == core::EffectType::fx_graph);
  };
  append_effect_rows(keys, definition.effects, {Kind::appearance_effect, {}, owner, style, definition.id, {}},
      {Kind::appearance_add_effect, group.empty() ? style : group, owner, style, definition.id, {}},
      [&](const auto& effect) { return group.empty() ? !in_group(effect) : effect.group == group; });
  // A repeating FX Group (or one already holding Steps) offers + Step after its children.
  if (const auto* container = group.empty() ? nullptr : effect_of(definition, group);
      container && container->type == core::EffectType::group &&
      (container->repeat.iterations > 1 || std::ranges::any_of(definition.effects, [&](const auto& effect) {
        return effect.group == group && effect.type == core::EffectType::step; })))
    keys.push_back({Kind::fx_add_step, group, owner, style, definition.id, {}});
}

void append_selection_set_keys(std::vector<HierarchyRowKey>& keys, const core::Document& document,
                               const core::Uuid& owner) {
  const auto append = [&](std::string key, bool generated) {
    keys.push_back({generated ? Kind::selection_set_output : Kind::member_selection_set, {}, owner,
                    {}, {}, std::move(key)});
  };
  if (const auto* text = document.find_text(owner))
    for (const auto& set : text->character_selections) append("characters/" + set.id, false);
  for (const auto& output : core::object_selection_outputs(document, owner))
    if (core::object_selection_enabled(document, owner, output.key)) append(std::string(output.key), true);
  const auto* generate = document.find_generate_modifier(owner);
  const auto* points = document.find_point_generator(owner);
  const auto* resources = generate ? &generate->cloner_components : points ? &points->cloner_components : nullptr;
  if (resources)
    for (const auto& resource : *resources)
      if (resource.kind == core::ComponentResourceKind::selection_set &&
          resource.domain != core::ComponentDomain::curve_segment)
        append("members/" + resource.id.text(), false);
}

// A Material's texture file (ImageIntent::material_texture) belongs to its Materials, not the scene.
bool material_texture_image(const core::Document& document, const core::Uuid& id) {
  const auto* image = document.raster.find_image(id);
  return image && image->material_texture;
}

void object_child_keys(std::vector<HierarchyRowKey>& keys, const core::EditorServices& editor,
                       const core::Uuid& id) {
  const auto& document = editor.session.document();
  if (const auto* children = document.children_of(id))
    for (const auto& child : display_siblings(*children))
      if (document.node_kind(child) && !mask_under_component_row(document, child) && !material_texture_image(document, child))
        keys.push_back({Kind::object, child, {}, {}, {}, {}});
  if (const auto* group = document.find_group(id); group && group->particles_3d) {
    const auto role = group->particles_3d->role;
    if (role == core::Particle3DRole::system || role == core::Particle3DRole::group)
      keys.insert(keys.begin(), {Kind::particle_emitter, id, id, {}, {}, {}});
    if (role == core::Particle3DRole::system || role == core::Particle3DRole::group || role == core::Particle3DRole::condition)
      keys.push_back({Kind::particle_actions, id, id, {}, {}, {}});
  }
  if (const auto* repeat = document.find_generate_modifier(id); repeat && repeat->kind == core::GenerateModifierKind::repeat)
    keys.push_back({Kind::repeat_add_step, id, id, {}, {}, {}});
  if (const auto* attachment = document.attachments.attachment_tag(id))
    keys.push_back({Kind::attachment_tag, attachment->id, id, {}, {}, {}});
  const auto chains = core::audio_fx_chains(document, id);
  for (const auto& chain : chains)
    if (chains.size() == 1) append_audio_rows(keys, document, id, chain);
    else keys.push_back({Kind::audio_fx_tag, chain, id, chain, {}, {}});
  if (const auto* path = document.find_path(id))
    for (const auto& tag : path->point_selection_tags)
      keys.push_back({Kind::point_selection_tag, tag.id, id, {}, {}, {}});
  append_selection_set_keys(keys, editor.session.displayed_document(), id);
  if (const auto* appearance = document.appearance.appearance_of(id)) {
    for (const auto& tag_id : appearance->style_tags) {
      const auto* tag = document.appearance.find_style_tag(tag_id);
      if (!tag || core::audio_fx_definition(document, tag_id)) continue;
      const auto* definition = document.appearance.find_style_definition(tag->definition);
      const bool flat_fx = appearance->style_tags.size() == 1 && definition &&
          definition->entries.empty() && !definition->effects.empty();
      if (flat_fx) append_effect_rows(keys, *definition, id, tag->id, {});
      else keys.push_back({Kind::style_tag, tag->id, id, tag->id, {}, {}});
    }
  }
  if (const auto* object = document.object_of(id))
    for (const auto& graph : object->node_graphs)
      keys.push_back({Kind::node_graph, graph.id, id, {}, {}, {}});
  for (const auto& tag : document.surface_materials.all().tags)
    if (tag.owner == id) keys.push_back({Kind::material_tag, tag.id, id, {}, {}, {}});
  if (const auto* stack = document.object_constraints.find(id))
    for (const auto& tag : stack->tags) keys.push_back({Kind::constraint_tag, tag.id, id, {}, {}, {}});
}

void artboard_values(HierarchyRowValues& values, const core::EditorServices& editor, const core::Uuid& id) {
  const auto* board = editor.session.document().find_artboard(id);
  if (!board) return;
  const bool active = board->id == editor.session.active_artboard_id();
  const auto name = QString::fromStdString(board->name);
  values.set(Qt::DisplayRole, (active ? QStringLiteral("ACTIVE  ◉  ") : QStringLiteral("○  ")) + name);
  values.set(Qt::UserRole, text_of(board->id));
  values.set(Qt::UserRole + 1, QStringLiteral("artboard"));
  values.set(kHierarchyStyledRole, true);
  values.set(kHierarchyNameRole, name);
  values.set(kHierarchyEnabledRole, true);
  values.set(kHierarchyEnabledAvailableRole, false);
  values.set(kHierarchyVisibilityRole, static_cast<int>(board->visibility));
  values.set(kHierarchyLocksRole, static_cast<unsigned>(board->locks.bits));
  values.set(kHierarchySwatchRole, QColor("#F4F0E8"));
  values.set(kHierarchyHasFxRole, false);
  values.set(kHierarchyActiveArtboardRole, active);
  values.set(Qt::AccessibleTextRole,
             (active ? QStringLiteral("Active artboard ") : QStringLiteral("Artboard ")) + name);
}

QVariant hierarchy_swatch(const core::Document& document, const core::Uuid& owner) {
  if (const auto* appearance = document.appearance.appearance_of(owner)) {
    const auto fill = std::ranges::find_if(appearance->base_entries, [](const auto& entry) {
      return entry.kind == core::AppearanceEntryKind::fill;
    });
    if (fill != appearance->base_entries.end())
      return QColor(QString::fromStdString(core::color_hex(fill->color)));
  }
  return {};
}

void object_values(HierarchyRowValues& values, const core::EditorServices& editor, const core::Uuid& id) {
  const auto& document = editor.session.document();
  const auto kind = document.node_kind(id);
  if (!kind) return;
  const auto visibility = document.visibility_of(id).value_or(core::Visibility::inherit);
  const auto locks = document.locks_of(id).value_or(core::LockScopes{});
  const auto parent_id = document.parent_of(id);
  const auto* parent_generate = parent_id ? document.find_generate_modifier(*parent_id) : nullptr;
  const bool cloner_source = parent_generate &&
      core::clones_child_sources(parent_generate->kind) &&
      *kind != core::NodeKind::effector && *kind != core::NodeKind::field && *kind != core::NodeKind::mask;
  const auto* parent_blend = parent_id ? document.find_blend(*parent_id) : nullptr;
  // A Material's children are its graph's sources (procedural-materials.md 6.5).
  const bool material_source = parent_id && document.node_kind(*parent_id) == core::NodeKind::material &&
      *kind != core::NodeKind::mask;
  QString source_role = cloner_source || material_source ? QStringLiteral("  ↳ source") : QString{};
  if (parent_blend && *kind != core::NodeKind::effector && *kind != core::NodeKind::mask) {
    int index{};
    for (const auto& child : parent_blend->children) {
      const auto child_kind = document.node_kind(child);
      const bool geometry_source = child_kind &&
          (*child_kind == core::NodeKind::path ||
           (*child_kind >= core::NodeKind::rectangle && *child_kind <= core::NodeKind::material));
      if (!geometry_source) continue;
      ++index;
      if (child == id) break;
    }
    if (index > 0) source_role = QStringLiteral("  ↳ Source %1").arg(index);
  }
  const QString lock = locks.edit_locked() ? QStringLiteral("  🔒") : QString{};
  const auto* instance = document.find_instance(id);
  // An Instance shows its master's name; a hinge diagnoses its bodies.
  values.shared = instance || document.physics.find_physics_constraint(id);
  const QString linked = instance ? QStringLiteral("  [I]") : QString{};
  const auto* deformer = document.find_bend(id);
  const QString target_badge = !deformer ? QString{}
      : deformer->targets == core::DeformerTargets::geometry ? QStringLiteral("  [G]")
      : deformer->targets == core::DeformerTargets::material ? QStringLiteral("  [M]")
                                                             : QStringLiteral("  [G+M]");
  const bool can_bypass = bypassable(*kind);
  const bool enabled = document.enabled_of(id).value_or(true);
  const QString state = can_bypass ? (enabled ? QStringLiteral("●") : QStringLiteral("○"))
                                   : visibility_symbol(visibility);
  const auto* appearance = document.appearance.appearance_of(id);
  const bool owner_has_fx = appearance &&
      std::ranges::any_of(appearance->style_tags, [&](const core::Uuid& tag_id) {
        const auto* definition = definition_of(document, tag_id);
        return definition && !definition->effects.empty();
      });
  const QString styles = appearance && !appearance->style_tags.empty()
      ? QStringLiteral("  [%1 %2]")
            .arg(owner_has_fx ? QStringLiteral("FX") : QStringLiteral("STYLE"))
            .arg(appearance->style_tags.size())
      : QString{};
  const QString display_name = QString::fromStdString(std::string(document.name_of(id)));
  values.set(Qt::DisplayRole, state + QStringLiteral("  ") + display_name + target_badge +
                                  source_role + linked + lock + styles);
  QString tooltip;
  if (deformer) {
    tooltip = QStringLiteral("Targets: ") +
        QString::fromLatin1(core::deformer_targets_name(deformer->targets));
  } else if (instance) {
    tooltip = QStringLiteral("Instance · Master: %1")
        .arg(QString::fromStdString(std::string(document.name_of(instance->source))));
  }
  values.set(kHierarchyStyledRole, true);
  values.set(kHierarchyNameRole, display_name);
  const auto* custom = document.custom_properties.of(id);
  values.set(kHierarchyHasCustomControlsRole, custom && !custom->properties.empty());
  values.set(kHierarchyCharacterRole, document.characters.find(id) != nullptr);
  if (const auto* tracker = document.motion_tracking.find(id)) {
    tooltip = document.motion_tracking.footage(id).empty() ?
        QStringLiteral("No footage — place this tracker inside a video") :
        QStringLiteral("Motion Tracker · select to inspect point tracking");
    values.set(kHierarchyWarningRole, document.motion_tracking.footage(id).empty());
    if (tracker->frames) {
      // Footage opens asynchronously after a document opens: pending is not a warning.
      // TrackingController refreshes this row when the footage source changes.
      const auto status = core::tracking_validity(*tracker, document.raster.find_image(document.motion_tracking.footage(tracker->owner)));
      const bool problem = status == core::TrackingValidity::outdated || status == core::TrackingValidity::invalid;
      values.set(kHierarchyWarningRole, problem);
      if (status == core::TrackingValidity::pending) tooltip += QStringLiteral(" · loading footage");
      else if (problem) tooltip += status == core::TrackingValidity::outdated ? QStringLiteral(" · footage changed") : QStringLiteral(" · invalid source");
      else if (const auto lost = std::ranges::count_if(tracker->points, [](const auto& p) { return p.samples && p.samples->summary.lost(); }))
        tooltip += QStringLiteral(" · %1 lost tracks").arg(lost);
    }
  }
  if (const auto* hinge = document.physics.find_physics_constraint(id)) {
    const auto diagnostic = QString::fromStdString(core::hinge_diagnostic(document, *hinge));
    values.set(kHierarchyWarningRole, !diagnostic.isEmpty());
    tooltip = diagnostic.isEmpty() ? QStringLiteral("Hinge · select to edit endpoints and stops")
                                   : diagnostic;
  }
  values.set(kHierarchyEnabledRole, enabled);
  values.set(kHierarchyEnabledAvailableRole, document.enabled_of(id).has_value());
  values.set(kHierarchyVisibilityRole, static_cast<int>(visibility));
  values.set(kHierarchyLocksRole, static_cast<unsigned>(locks.bits & core::kEditLockBits));
  const auto* fill_object = document.object_of(id);
  values.set(kHierarchyFillReferenceRole, fill_object && fill_object->fill_reference);
  const auto* audio_image = document.raster.find_image(id);
  values.set(kHierarchyHasFxRole, owner_has_fx || (audio_image && core::has_audio_stream(*audio_image)));
  QStringList style_ids, disabled_styles, style_tips;
  if (appearance) for (const auto& tag_id : appearance->style_tags) {
    const auto* tag = document.appearance.find_style_tag(tag_id);
    if (!tag) continue;
    const auto* definition = document.appearance.find_style_definition(tag->definition);
    const auto value = text_of(tag_id);
    style_ids.push_back(value);
    if (!tag->enabled) disabled_styles.push_back(value);
    style_tips.push_back(QStringLiteral("%1 · Style %2 · %3 linked owner(s)%4\nDrag to move · Alt-drag to copy · Ctrl+Alt-drag to link")
        .arg(definition ? QString::fromStdString(definition->name) : QStringLiteral("Missing Style"))
        .arg(style_ids.size()).arg(document.appearance.style_owner_count(tag->definition))
        .arg(tag->enabled ? QString{} : QStringLiteral(" · disabled")));
  }
  values.set(kHierarchyStyleTagsRole, style_ids);
  QStringList graph_ids, graph_names, disabled_graphs;
  if (const auto* object = document.object_of(id)) for (const auto& graph : object->node_graphs) {
    graph_ids.push_back(text_of(graph.id));
    graph_names.push_back(QString::fromStdString(graph.name));
    if (!graph.enabled) disabled_graphs.push_back(text_of(graph.id));
  }
  values.set(kHierarchyGraphsRole, graph_ids);
  values.set(kHierarchyGraphNamesRole, graph_names);
  values.set(kHierarchyDisabledGraphsRole, disabled_graphs);
  values.set(kHierarchyDisabledStylesRole, disabled_styles);
  values.set(kHierarchyStyleTooltipsRole, style_tips);
  const auto* body = document.physics.rigid_body(id);
  const auto* rope = document.physics.rope(id);
  const auto* fluid = document.physics.fluid(id);
  values.set(kHierarchyHasPhysicsRole, body || rope || fluid);
  values.set(kHierarchyPhysicsEnabledRole,
             fluid ? fluid->enabled : rope ? rope->enabled : body && body->enabled);
  const auto fluid_label = fluid ? QString::fromUtf8(core::fluid_material_label(fluid->material).data()) : QString{};
  values.set(kHierarchyPhysicsLabelRole, fluid ? fluid_label
                                         : rope ? QStringLiteral("Rope") : QStringLiteral("Physics"));
  if (fluid) tooltip = fluid_label + QStringLiteral(" · click the tag to edit its parameters");
  if (rope) tooltip = rope->enabled ? QStringLiteral("Rope · click the tag to edit rope parameters")
                                    : QStringLiteral("Rope disabled · click the tag to edit parameters");
  if (body) tooltip = body->enabled
      ? QStringLiteral("Physics · click the tag to edit rigid body parameters")
      : QStringLiteral("Physics disabled · click the tag to edit parameters");
  if (const auto* group=document.find_group(id); group && group->gltf_proxy)
    tooltip=attribute_tooltip(QStringLiteral("gltf.source_object"));
  if (!tooltip.isEmpty()) values.set(Qt::ToolTipRole, tooltip);
  values.set(kHierarchySwatchRole, hierarchy_swatch(document, id));
  values.set(Qt::UserRole, text_of(id));
  values.set(Qt::UserRole + 1, object_kind_name(document, id, *kind));
  if (*kind == core::NodeKind::mask) {
    values.shared = true;  // the pill reads the parent's appearance
    values.set(kHierarchyMaskTargetRole, mask_row_target(document, id));
    values.set(kHierarchyMaskLinkedRole, document.masks.find(id)->link.has_value());
  }
  values.set(Qt::AccessibleTextRole,
             QStringLiteral("%1, %2%3")
                 .arg(display_name,
                      can_bypass ? (enabled ? QStringLiteral("enabled") : QStringLiteral("bypassed"))
                                 : QStringLiteral("visibility ") +
                              QString::fromLatin1(core::visibility_name(visibility)),
                      (cloner_source ? QStringLiteral(", Cloner source") : QString{}) +
                          (instance ? QStringLiteral(", Instance") : QString{}) +
                          (locks.edit_locked() ? QStringLiteral(", locked") : QString{})));
  // A 3D particle Condition shows its test after its name (particles-3d.md 4.3); nested
  // ones lead with their Combine Mode, so the row reads its parents.
  if (const auto* group = document.find_group(id); group && group->particles_3d &&
      group->particles_3d->role == core::Particle3DRole::condition) {
    values.shared = true;
    values.set(kHierarchyDetailRole, QString::fromStdString(core::particle_3d_condition_text(document, id)));
  }
  values.flags |= Qt::ItemIsEditable;
}

void attachment_values(HierarchyRowValues& values, const core::Document& document,
                       const HierarchyRowKey& key) {
  const auto* attachment = document.attachments.attachment_tag(key.owner);
  if (!attachment) return;
  const auto* role = document.attachments.attachment_role(attachment->role);
  values.set(Qt::DisplayRole, QStringLiteral("Attachment: ") +
                                  (role ? QString::fromStdString(role->name) : QStringLiteral("Unassigned")));
  values.set(Qt::UserRole, text_of(attachment->id));
  values.set(Qt::UserRole + 1, QStringLiteral("attachment-tag"));
  values.set(Qt::UserRole + 2, text_of(key.owner));
  values.set(Qt::UserRole + 3, text_of(attachment->role));
  values.flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
  values.set(Qt::ToolTipRole, "Shared role ID: " + text_of(attachment->role) +
                                  ". Drag onto another null to reuse this role.");
}

void point_tag_values(HierarchyRowValues& values, const core::EditorServices& editor,
                      const HierarchyRowKey& key) {
  const auto* path = editor.session.document().find_path(key.owner);
  if (!path) return;
  const auto tag = std::ranges::find(path->point_selection_tags, key.id, &core::PointSelectionTag::id);
  if (tag == path->point_selection_tags.end()) return;
  const bool active = editor.point_tags.active_point_selection_tag() &&
      editor.point_tags.active_point_selection_tag()->id == tag->id;
  values.flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
  values.set(Qt::UserRole, text_of(tag->id));
  values.set(Qt::UserRole + 1, QStringLiteral("point-selection-tag"));
  values.set(Qt::UserRole + 2, text_of(key.owner));
  values.set(Qt::DisplayRole, QString::fromStdString(tag->name) +
      (active && editor.point_tags.point_tag_editing() ? QStringLiteral(" · EDITING") : QString{}));
  values.set(Qt::AccessibleTextRole, QStringLiteral("Point Selection Tag %1, %2 anchors")
      .arg(QString::fromStdString(tag->name)).arg(tag->members.size()));
  values.set(Qt::ToolTipRole, QStringLiteral("Point Selection Tag · %1 anchors · select to inspect or rename")
      .arg(tag->members.size()));
}

void selection_set_values(HierarchyRowValues& values, const core::EditorServices& editor,
                          const HierarchyRowKey& key) {
  const bool generated = key.kind == Kind::selection_set_output;
  const auto name = selection_set_name(editor.session.displayed_document(), {key.owner, key.key});
  const auto id = QString::fromStdString(key.owner.text() + "/" + key.key);
  values.shared = true;
  values.set(Qt::DisplayRole, name);
  values.flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
  values.set(Qt::UserRole, id);
  values.set(Qt::UserRole + 1, generated ? QStringLiteral("selection-set-output")
                                         : QStringLiteral("member-selection-set"));
  values.set(Qt::UserRole + 2, text_of(key.owner));
  values.set(Qt::UserRole + 3, QString::fromStdString(key.key));
  values.set(Qt::AccessibleTextRole, QStringLiteral("Selection Set: ") + name);
  values.set(Qt::ToolTipRole, generated
      ? QStringLiteral("Live Selection Set · controlled by the owner's Output tab · drag into a Selection Set Field")
      : QStringLiteral("Member Selection Set · drag into a Selection Set Field"));
}

void style_tag_values(HierarchyRowValues& values, const core::Document& document,
                      const HierarchyRowKey& key) {
  const auto* tag = document.appearance.find_style_tag(key.id);
  if (!tag) return;
  const auto owner_count = document.appearance.style_owner_count(tag->definition);
  const auto* definition = document.appearance.find_style_definition(tag->definition);
  const auto style_id = text_of(tag->id);
  values.set(Qt::DisplayRole, QStringLiteral("    %1  %2  · linked %3")
      .arg(definition && !definition->effects.empty() ? QStringLiteral("FX") : QStringLiteral("STYLE"))
      .arg(tag->enabled ? QStringLiteral("●") : QStringLiteral("○"))
      .arg(owner_count));
  values.set(kHierarchyFxRowsRole, true);
  values.set(kHierarchyStyleIdRole, style_id);
  values.set(Qt::UserRole, style_id);
  values.set(Qt::UserRole + 1, QStringLiteral("style-tag"));
  values.set(kHierarchyEnabledRole, tag->enabled);
  values.set(Qt::AccessibleTextRole, QStringLiteral("Style tag, %1 linked owners, %2")
      .arg(owner_count).arg(tag->enabled ? QStringLiteral("enabled") : QStringLiteral("disabled")));
}

void entry_values(HierarchyRowValues& values, const core::Document& document,
                  const HierarchyRowKey& key) {
  const auto* definition = definition_of(document, key.style);
  if (!definition) return;
  const auto entry = std::ranges::find(definition->entries, key.id, &core::AppearanceEntry::id);
  if (entry == definition->entries.end()) return;
  const bool fill = entry->kind == core::AppearanceEntryKind::fill;
  values.set(Qt::DisplayRole, QStringLiteral("        %1  · %2%")
      .arg(fill ? QStringLiteral("Fill") : QStringLiteral("Stroke"))
      .arg(entry->opacity * 100.0, 0, 'f', 0));
  values.set(Qt::UserRole, text_of(entry->id));
  values.set(kHierarchyStyleIdRole, text_of(key.style));
  values.set(Qt::UserRole + 1, QStringLiteral("appearance-entry"));
  values.set(Qt::AccessibleTextRole, fill ? QStringLiteral("Style Fill entry")
                                          : QStringLiteral("Style Stroke entry"));
  values.set(kHierarchyRowOwnerRole, text_of(key.owner));
  if (auto chips = mask_chip_values(document, key.owner, entry->id); !chips.isEmpty()) {
    values.shared = true;
    values.set(Qt::ToolTipRole, mask_chip_tooltip(chips));
    values.set(kHierarchyMaskChipsRole, std::move(chips));
  }
}

void effect_values(HierarchyRowValues& values, const core::EditorServices& editor,
                   const HierarchyRowKey& key) {
  const auto& document = editor.session.document();
  const auto* tag = document.appearance.find_style_tag(key.style);
  const auto* definition = tag ? document.appearance.find_style_definition(tag->definition) : nullptr;
  if (!definition) return;
  const auto found = std::ranges::find(definition->effects, key.id, &core::EffectEntry::id);
  if (found == definition->effects.end()) return;
  const auto& effect = *found;
  const auto index = found - definition->effects.begin();
  const auto owner_count = document.appearance.style_owner_count(tag->definition);
  // A mask names its source object, read from the sampled frame.
  values.shared = effect.type == core::EffectType::mask;
  const QString name = effect.type == core::EffectType::mask
      ? mask_row_label(editor.session.displayed_document(), definition->id, effect)
      : effect.type == core::EffectType::group ? QString::fromStdString(effect.group_name)
      : effect.type == core::EffectType::unknown
          ? QStringLiteral("Unsupported %1").arg(QString::fromStdString(effect.type_discriminator))
          : QString::fromStdString(std::string(core::effect_type_display_name(effect.type)));
  values.set(Qt::DisplayRole, QStringLiteral("%1  %2%3")
      .arg(effect.enabled ? QStringLiteral("●") : QStringLiteral("○"), name,
           effect.type == core::EffectType::unknown ? QStringLiteral("  ⚠") : QString{}));
  values.set(Qt::UserRole, text_of(effect.id));
  values.set(Qt::UserRole + 1, QStringLiteral("appearance-effect"));
  values.set(Qt::UserRole + 2, text_of(definition->id));
  values.set(kHierarchyFxRowsRole, true);
  values.set(kHierarchyStyleIdRole, text_of(tag->id));
  values.set(kHierarchyNameRole, name);
  values.set(kHierarchyEnabledRole, effect.enabled && tag->enabled);
  values.set(kHierarchyTagEnabledRole, effect.enabled);  // the effect's own switch
  values.flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled;
  // Read the sampled frame: an animated Iterations count decides whether the group repeats.
  const auto* sampled = editor.session.displayed_document().effects.effect_entries(definition->id);
  const auto sampled_effect = sampled ? std::ranges::find(*sampled, effect.id, &core::EffectEntry::id) : decltype(sampled->end()){};
  const bool struck = sampled && sampled_effect != sampled->end() && core::fx_bypassed_by_repeat(*sampled, *sampled_effect);
  values.set(kHierarchyStruckRole, struck);
  values.set(Qt::ToolTipRole, struck
      ? QStringLiteral("%1 is skipped inside a repeating FX Group: it keeps history across frames, so it cannot run once per pass.").arg(name)
      : effect.type == core::EffectType::step
      ? QStringLiteral("Steps take turns per pass of the repeating FX Group: with 3 Steps, the first runs passes 1, 4, 7. Drop effects here.")
      : core::effect_container(effect.type)
      ? attribute_tooltip(QStringLiteral("FxGroupHierarchy"))
      : effect.type == core::EffectType::fx_graph
      ? attribute_tooltip(QStringLiteral("FxGraphRow"))
      : QStringLiteral("%1 · %2 linked owner(s)").arg(name).arg(owner_count));
  values.set(kHierarchyRowOwnerRole, text_of(key.owner));
  if (auto chips = mask_chip_values(document, key.owner, effect.id); !chips.isEmpty()) {
    values.shared = true;
    values.set(Qt::ToolTipRole, mask_chip_tooltip(chips));
    values.set(kHierarchyMaskChipsRole, std::move(chips));
  }
  values.set(Qt::AccessibleTextRole, QStringLiteral("Effect %1, position %2, %3")
      .arg(name).arg(index + 1)
      .arg(effect.enabled ? QStringLiteral("enabled") : QStringLiteral("bypassed")));
}

void add_effect_values(HierarchyRowValues& values, const core::Document& document,
                       const HierarchyRowKey& key) {
  values.set(kHierarchyStyleIdRole, text_of(key.style));
  values.set(Qt::UserRole + 1, QStringLiteral("appearance-add-effect"));
  // A button row: clicking opens the effect catalog, never selects the row.
  values.flags = Qt::ItemIsEnabled | Qt::ItemIsDropEnabled;
  values.set(Qt::UserRole, text_of(key.id) + "/add-effect");
  if (key.id == key.style) {
    const auto* tag = document.appearance.find_style_tag(key.style);
    values.set(Qt::DisplayRole, QStringLiteral("+ Effect"));
    values.set(kHierarchyFxRowsRole, true);
    values.set(Qt::UserRole + 2, text_of(key.style));
    values.set(Qt::AccessibleTextRole, QStringLiteral("Add Effect to this Style stack"));
    values.set(Qt::ToolTipRole, QStringLiteral("Add Effect · edits this Style's %1 linked owner(s)")
        .arg(tag ? document.appearance.style_owner_count(tag->definition) : 0));
    return;
  }
  const auto* definition = document.appearance.find_style_definition(key.definition);
  const auto* group = definition ? effect_of(*definition, key.id) : nullptr;
  values.set(Qt::DisplayRole, group && group->type == core::EffectType::mask ? QStringLiteral("+ Mask FX")
      : group && group->type == core::EffectType::step ? QStringLiteral("+ Effect in Step") : QStringLiteral("+ Effect in Group"));
  values.set(Qt::UserRole + 2, text_of(key.definition));
  values.set(Qt::UserRole + 3, text_of(key.id));
}

// A button row after a repeating FX Group's children: clicking appends a Step.
void fx_add_step_values(HierarchyRowValues& values, const HierarchyRowKey& key) {
  values.set(Qt::DisplayRole, QStringLiteral("+ Step"));
  values.set(Qt::UserRole, text_of(key.id) + "/add-fx-step");
  values.set(Qt::UserRole + 1, QStringLiteral("fx-add-step"));
  values.set(Qt::UserRole + 2, text_of(key.definition));
  values.set(Qt::UserRole + 3, text_of(key.id));
  values.set(kHierarchyFxRowsRole, true);
  values.flags = Qt::ItemIsEnabled;
  values.set(Qt::AccessibleTextRole, QStringLiteral("Add Step to this FX Group"));
  values.set(Qt::ToolTipRole, QStringLiteral("Add a Step, then move effects into it. Steps take turns per pass: "
      "with 3 Steps, the first runs passes 1, 4, 7, the second 2, 5, 8 and the third 3, 6, 9."));
}

// A button row after a Repeat's children: clicking adds a Step, never selects the row.
void add_step_values(HierarchyRowValues& values, const HierarchyRowKey& key) {
  values.set(Qt::DisplayRole, QStringLiteral("+ Step"));
  values.set(Qt::UserRole, text_of(key.id) + "/add-step");
  values.set(Qt::UserRole + 1, QStringLiteral("repeat-add-step"));
  values.set(Qt::UserRole + 2, text_of(key.id));
  values.flags = Qt::ItemIsEnabled;
  values.set(Qt::AccessibleTextRole, QStringLiteral("Add Step to this Repeat"));
  values.set(Qt::ToolTipRole, QStringLiteral("Add a Step, then move modifiers into it. Steps take turns in order: "
      "with 3 Steps, the first runs iterations 1, 4, 7, the second 2, 5, 8 and the third 3, 6, 9."));
}

void node_graph_values(HierarchyRowValues& values, const core::Document& document,
                       const HierarchyRowKey& key) {
  const auto* object = document.object_of(key.owner);
  if (!object) return;
  const auto found = std::ranges::find(object->node_graphs, key.id, &core::NodeGraphTag::id);
  if (found == object->node_graphs.end()) return;
  const auto& graph = *found;
  const auto index = found - object->node_graphs.begin();
  const bool linked = !graph.instance_tag.empty();
  const bool available = core::graph_instance_source(document, graph) != nullptr;
  values.shared = linked;
  const auto name = QString::fromStdString(graph.name);
  values.set(Qt::DisplayRole, name);
  values.set(Qt::UserRole, text_of(graph.id));
  values.set(Qt::UserRole + 1, QStringLiteral("node-graph"));
  values.set(Qt::UserRole + 2, text_of(key.owner));
  values.set(Qt::UserRole + 3, !graph.preset.empty());
  values.set(kHierarchyStyleIdRole, hierarchy_node_rows_key(text_of(key.owner)));
  values.set(kHierarchyNameRole, linked ? name + (available ? QString{} : QStringLiteral("  ⚠")) : name);
  values.set(kHierarchyEnabledRole, graph.enabled && available);
  values.flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
  values.set(Qt::ToolTipRole, QStringLiteral("%1 · position %2 of %3%4\nDrag to reorder or move · Alt-drag to copy · Ctrl+Alt-drag to instance · Double-click to open")
      .arg(name).arg(index + 1).arg(object->node_graphs.size())
      .arg(linked ? (available ? QStringLiteral(" · linked instance")
                               : QStringLiteral(" · instance source missing"))
                  : QString{}));
  values.set(Qt::AccessibleTextRole, QStringLiteral("Node graph %1, position %2, %3")
      .arg(name).arg(index + 1)
      .arg(graph.enabled ? QStringLiteral("enabled") : QStringLiteral("disabled")));
}

void constraint_tag_values(HierarchyRowValues& values, const core::EditorServices& editor, const HierarchyRowKey& key) {
  const auto& document = editor.session.document();
  const auto* stack = document.object_constraints.find(key.owner);
  if (!stack) return;
  const auto found = std::ranges::find(stack->tags, key.id, &core::ConstraintTag::id);
  if (found == stack->tags.end()) return;
  const auto& tag = *found;
  const auto index = found - stack->tags.begin();
  const auto kind = QString::fromUtf8(core::object_constraint_kind_label(tag.kind).data());
  const auto name = tag.name.empty() ? kind : QString::fromStdString(tag.name);
  QString problem;
  for (const auto& state : editor.frame.constraint_tags())
    if (state.tag == tag.id) problem = QString::fromStdString(state.problem);
  values.set(Qt::DisplayRole, name);
  values.set(Qt::UserRole, text_of(tag.id));
  values.set(Qt::UserRole + 1, QStringLiteral("constraint-tag"));
  values.set(Qt::UserRole + 2, text_of(key.owner));
  // Badge glyph: the kind's Create menu icon.
  values.set(Qt::UserRole + 3, constraint_kind_icon(tag.kind).toString());
  values.set(kHierarchyNameRole, problem.isEmpty() ? name : name + QStringLiteral("  ⚠"));
  values.set(kHierarchyEnabledRole, tag.enabled);
  values.flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
  values.set(Qt::ToolTipRole, QStringLiteral("%1 constraint · position %2 of %3%4\nDrag to reorder or move · Alt-drag to copy")
      .arg(kind).arg(index + 1).arg(stack->tags.size())
      .arg(problem.isEmpty() ? (tag.enabled ? QString{} : QStringLiteral(" · disabled")) : QStringLiteral(" · ") + problem));
  values.set(Qt::AccessibleTextRole, QStringLiteral("%1 constraint %2, position %3, %4")
      .arg(kind, name).arg(index + 1)
      .arg(!problem.isEmpty() ? problem : tag.enabled ? QStringLiteral("enabled") : QStringLiteral("disabled")));
}

}  // namespace

std::vector<HierarchyRowKey> hierarchy_child_keys(const core::EditorServices& editor,
                                                  const HierarchyRow& parent) {
  const auto& document = editor.session.document();
  std::vector<HierarchyRowKey> keys;
  if (!parent.parent) {
    for (const auto& board : document.artboards())
      keys.push_back({Kind::artboard, board.id, {}, {}, {}, {}});
    return keys;
  }
  const auto& key = parent.key;
  switch (key.kind) {
  case Kind::artboard:
    if (const auto* board = document.find_artboard(key.id))
      for (const auto& child : display_siblings(board->children))
        if (document.node_kind(child) && !material_texture_image(document, child))
          keys.push_back({Kind::object, child, {}, {}, {}, {}});
    break;
  case Kind::object:
    object_child_keys(keys, editor, key.id);
    break;
  case Kind::style_tag:
    if (const auto* definition = definition_of(document, key.id)) {
      for (const auto& entry : definition->entries)
        keys.push_back({Kind::appearance_entry, entry.id, key.owner, key.id, {}, {}});
      append_effect_rows(keys, *definition, key.owner, key.id, {});
    } else {
      keys.push_back({Kind::appearance_warning, {}, key.owner, key.id, {}, {}});
    }
    break;
  case Kind::audio_fx_tag:
    append_audio_rows(keys, document, key.owner, key.id);
    break;
  case Kind::appearance_effect:
    if (const auto* definition = definition_of(document, key.style))
      if (const auto* effect = effect_of(*definition, key.id); effect && core::effect_container(effect->type))
        append_effect_rows(keys, *definition, key.owner, key.style, key.id);
    [[fallthrough]];
  case Kind::appearance_entry:
    // Masks aimed at this component list under its row.
    for (const auto& mask : component_masks(document, key.owner, key.id))
      keys.push_back({Kind::object, mask, {}, {}, {}, {}});
    break;
  default:
    break;
  }
  return keys;
}

HierarchyRowValues hierarchy_row_values(const core::EditorServices& editor, const HierarchyRow& row) {
  HierarchyRowValues values;
  const auto& document = editor.session.document();
  const auto& key = row.key;
  switch (key.kind) {
  case Kind::artboard: artboard_values(values, editor, key.id); break;
  case Kind::object: object_values(values, editor, key.id); break;
  case Kind::attachment_tag: attachment_values(values, document, key); break;
  case Kind::point_selection_tag: point_tag_values(values, editor, key); break;
  case Kind::selection_set_output:
  case Kind::member_selection_set: selection_set_values(values, editor, key); break;
  case Kind::style_tag: style_tag_values(values, document, key); break;
  case Kind::appearance_entry: entry_values(values, document, key); break;
  case Kind::appearance_effect: effect_values(values, editor, key); break;
  case Kind::appearance_add_effect: add_effect_values(values, document, key); break;
  case Kind::appearance_warning:
    values.set(Qt::DisplayRole, QStringLiteral("        ⚠ Missing definition"));
    values.set(Qt::UserRole + 1, QStringLiteral("appearance-warning"));
    break;
  case Kind::node_graph: node_graph_values(values, document, key); break;
  case Kind::material_tag: material_tag_values(values, editor, key); break;
  case Kind::constraint_tag: constraint_tag_values(values, editor, key); break;
  case Kind::audio_fx_tag:
  case Kind::audio_fx_effect:
  case Kind::audio_fx_add_effect: audio_fx_row_values(values, editor, key); break;
  case Kind::repeat_add_step: add_step_values(values, key); break;
  case Kind::fx_add_step: fx_add_step_values(values, key); break;
  case Kind::particle_actions:
  case Kind::particle_emitter: {
    // Rows of a just-deleted system are still refreshed before reconcile drops them.
    const auto* group = document.find_group(key.owner);
    const bool condition = group && group->particles_3d &&
                           group->particles_3d->role == core::Particle3DRole::condition;
    values.flags = Qt::ItemIsEnabled;
    values.set(Qt::UserRole + 1, QStringLiteral("particle-creation"));
    values.set(Qt::UserRole + 2, text_of(key.owner));
    values.set(Qt::UserRole + 3, key.kind == Kind::particle_emitter);
    values.set(Qt::UserRole + 4, key.kind == Kind::particle_emitter ? QStringList{"+ Emitter"} :
        condition ? QStringList{"+ Behavior", "+ Force", "+ Condition"} : QStringList{"+ Behavior", "+ Force"});
    break;
  }
  }
  return values;
}

}  // namespace vecto::ui::windows
