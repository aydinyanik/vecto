#include "creation_actions.hpp"
#include "vecto/core/object_capabilities.hpp"

#include "../windows/hierarchy_animation_menu.hpp"
#include "../windows/attribute_tooltips.hpp"
#include "../windows/hierarchy_audio_fx.hpp"
#include "../windows/effect_menu.hpp"
#include "../windows/effect_menu_preview.hpp"
#include "../windows/composition_commands.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/rig_bake_dialog.hpp"
#include "../windows/ui_icons.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/camera_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/solid_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QHash>
#include <QtCore/QSettings>
#include <QtGui/QAction>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>

#include <algorithm>
#include <span>
#include <utility>

namespace vecto_desktop {

using namespace vecto::ui::windows;

void CreationActions::populate_objects_menu(QMenu& menu) {
  menu.setToolTipsVisible(true);
  menu.addAction(create_group_action_);
  menu.addAction(create_selection_object_action_);
  menu.addAction(create_dimension_action_);
  menu.addAction(create_layout_action_);
  menu.addAction(create_instance_action_);
  menu.addAction(place_artboard_action_);
  menu.addAction(create_paint_layer_action_);
  menu.addAction(create_drawing_layer_action_);
  menu.addAction(create_spline_3d_action_);
  auto* rig = menu.addMenu(ui_icon(u"bone", {18, 18}), QStringLiteral("Rig"));
  rig->setObjectName(QStringLiteral("RigMenu"));
  rig->addAction(create_bone_action_);
  rig->addSeparator();
  rig->addAction(add_rig_chain_action_);
  rig->addAction(add_bend_target_action_);
  rig->addAction(remove_rig_chain_action_);
  rig->addSeparator();
  rig->addAction(add_poses_action_);
  rig->addAction(mirror_rig_action_);
  rig->addAction(mirror_rig_in_place_action_);
  rig->addAction(make_symmetric_action_);
  rig->addAction(break_symmetry_action_);
  auto* presets = rig->addMenu(QStringLiteral("Presets"));
  presets->setObjectName(QStringLiteral("RigPresetsMenu"));
  for (auto* action : rig_preset_actions_) {
    if (action) presets->addAction(action);
    else presets->addSeparator();
  }
  rig->addSeparator();
  rig->addAction(bind_to_bones_action_);
  rig->addAction(bind_hierarchy_action_);
  auto* bind_with = rig->addMenu(QStringLiteral("Bind With"));
  bind_with->setObjectName(QStringLiteral("RigBindWithMenu"));
  bind_with->addAction(bind_mesh_action_);
  bind_with->addAction(bind_weighted_action_);
  bind_with->addAction(bind_curve_action_);
  rig->addAction(rebind_rig_action_);
  rig->addAction(reset_rig_weights_action_);
  rig->addAction(mirror_rig_weights_right_action_);
  rig->addAction(mirror_rig_weights_left_action_);
  rig->addAction(transfer_rig_weights_action_);
  rig->addAction(replace_bound_artwork_action_);
  rig->addAction(bake_rig_paths_action_);
  rig->addSeparator();
  rig->addAction(switch_to_target_action_);
  rig->addAction(switch_to_direct_action_);
  rig->addAction(match_direct_action_);
  rig->addAction(match_target_action_);
  rig->addAction(bake_rig_action_);
  rig->addSeparator();
  rig->addAction(capture_bone_rest_action_);
  rig->addAction(reset_bone_pose_action_);
  menu.addSeparator();
  auto* primitives = menu.addMenu(QStringLiteral("Primitives"));
  primitives->setObjectName(QStringLiteral("PrimitivesMenu"));
  // Indices follow PrimitiveKind order in primitive_actions_; -1 separates groups.
  primitives->addAction(create_rectangle_action_);
  primitives->addAction(create_background_action_);
  for (const int index : {0, 4, 3, 6, 7, 1, 2, 5, 8, 9, 12, 13, -1, 15, 16, 14, 17, 18, 11, 19, -1,
                          10, 20, 21, 22, 23, 24, -1, 25, 27, 26}) {
    if (index < 0) primitives->addSeparator();
    else primitives->addAction(primitive_actions_[static_cast<std::size_t>(index)]);
  }
#if defined(__linux__) || defined(VECTO_HAS_PARTICLES_3D)
  auto* particles = menu.addMenu(QStringLiteral("3D Particles"));
  particles->setToolTipsVisible(true);
  for (const auto& info : vecto::core::kParticle3DRoles) {
    const auto role = info.role;
    auto* action = particles->addAction(QString::fromUtf8(info.name.data(), info.name.size()));
    action->setObjectName(QString::fromUtf8(info.action.data(), info.action.size()));
    action->setToolTip(vecto::ui::windows::attribute_tooltip(action->objectName()));
    connect(action, &QAction::triggered, this, [this, role] {
      const auto result = editor_.creation.create_particles_3d(role, current_creation_mode());
      if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
      canvas().submit_scene(); sync_panels();
    });
  }
#endif
  auto* perspective = menu.addMenu(ui_icon(u"grid", {18, 18}), QStringLiteral("Perspective"));
  const auto create = [&](const char* name, const char* object_name,
                          vecto::core::ActionResult (vecto::core::PerspectiveCommands::*command)(vecto::core::CreationMode)) {
    auto* action = perspective->addAction(QString::fromLatin1(name));
    action->setObjectName(QString::fromLatin1(object_name));
    connect(action, &QAction::triggered, this, [this, command] {
      auto mode = current_creation_mode();
      if (command == &vecto::core::PerspectiveCommands::create_perspective_plane && mode == vecto::core::CreationMode::normal)
        mode = vecto::core::CreationMode::selection_aware;
      const auto result = (editor_.perspective.*command)(mode);
      if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
      canvas().submit_scene(); sync_panels();
    });
  };
  create("Linked Perspective Grid", "CreatePerspectiveGrid", &vecto::core::PerspectiveCommands::create_perspective_grid);
  create("Linked Plane", "CreatePerspectivePlane", &vecto::core::PerspectiveCommands::create_perspective_plane);
  create("Linked Face Group", "CreatePerspectiveAssembly", &vecto::core::PerspectiveCommands::create_perspective_assembly);
  perspective->addSeparator();
  editor_.perspective.set_perspective_guides_visible(QSettings().value(QStringLiteral("view/perspectiveGuides"), true).toBool());
  editor_.perspective.set_perspective_guide_extent(QSettings().value(QStringLiteral("view/perspectiveExtent"), 480.0).toDouble());
  editor_.perspective.set_perspective_guide_height(QSettings().value(QStringLiteral("view/perspectiveHeight"), 480.0).toDouble());
  editor_.perspective.set_perspective_grid_size(QSettings().value(QStringLiteral("view/perspectiveGridSize"), 24.0).toDouble());
  auto* guides = perspective->addAction(QStringLiteral("Show Perspective Guides"));
  guides->setCheckable(true); guides->setChecked(editor_.perspective.perspective_guides_visible());
  connect(guides, &QAction::toggled, this, [this](bool visible) {
    editor_.perspective.set_perspective_guides_visible(visible); canvas().submit_scene();
    QSettings().setValue(QStringLiteral("view/perspectiveGuides"), visible);
  });
  auto* grid_size = perspective->addMenu(QStringLiteral("Grid Size"));
  for (const double units : {12.0, 24.0, 48.0}) {
    auto* action = grid_size->addAction(QStringLiteral("%1 units").arg(units));
    action->setObjectName(QStringLiteral("PerspectiveGridSize%1").arg(units));
    action->setProperty("hotkeyTitle", QStringLiteral("Perspective Grid Size: %1 units").arg(units));
    connect(action, &QAction::triggered, this, [this, units] {
      editor_.perspective.set_perspective_grid_size(units);
      QSettings().setValue(QStringLiteral("view/perspectiveGridSize"), units); canvas().submit_scene(); sync_panels();
    });
  }
  auto* extent = perspective->addMenu(QStringLiteral("Guide Extent"));
  for (const double units : {240.0, 480.0, 960.0, 1920.0}) {
    auto* action = extent->addAction(QStringLiteral("%1 units").arg(units));
    action->setObjectName(QStringLiteral("PerspectiveGuideExtent%1").arg(units));
    action->setProperty("hotkeyTitle", QStringLiteral("Perspective Guide Extent: %1 units").arg(units));
    connect(action, &QAction::triggered, this, [this, units] {
      editor_.perspective.set_perspective_guide_extent(units);
      QSettings().setValue(QStringLiteral("view/perspectiveExtent"), units); canvas().submit_scene(); sync_panels();
    });
  }
  auto* draw = perspective->addAction(QStringLiteral("Draw on Selected Plane"));
  connect(draw, &QAction::triggered, this, [this] {
    const auto result = editor_.perspective.set_drawing_plane(editor_.session.selection().primary);
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    canvas().submit_scene(); sync_panels();
  });
  auto* leave = perspective->addAction(QStringLiteral("Draw on Artboard"));
  connect(leave, &QAction::triggered, this, [this] {
    const auto result = editor_.perspective.set_drawing_plane(std::nullopt);
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    canvas().submit_scene(); sync_panels();
  });
  auto* cameras = menu.addMenu(ui_icon(u"camera", {18, 18}), QStringLiteral("Camera / 3D"));
  cameras->setToolTipsVisible(true);
  auto* primitives_3d = cameras->addMenu(QStringLiteral("Primitives"));
  auto* abstract_3d = cameras->addMenu(QStringLiteral("Abstract Shapes"));
  primitives_3d->setToolTipsVisible(true);
  abstract_3d->setToolTipsVisible(true);
  for (const auto& type : vecto::core::parametric_3d_types()) {
    auto* action = (type.abstract ? abstract_3d : primitives_3d)->addAction(
        QString::fromUtf8(type.label.data(), static_cast<qsizetype>(type.label.size())));
    action->setObjectName(QStringLiteral("CreatePrimitive3D_") +
        QString::fromUtf8(type.id.data(), static_cast<qsizetype>(type.id.size())));
    action->setToolTip(attribute_action_tooltip(action->objectName()));
    connect(action, &QAction::triggered, this, [this, kind = type.kind] {
      const auto result = editor_.creation.create_primitive_3d(kind, current_creation_mode());
      if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
      canvas().submit_scene();
      sync_panels();
    });
  }
  auto* create_layer = cameras->addAction(ui_icon(u"layers", {18, 18}), QStringLiteral("3D Layer"));
  create_layer->setObjectName(QStringLiteral("CreateLayer3D"));
  create_layer->setToolTip(QStringLiteral("Create an isolated 3D Layer, or wrap selected objects together"));
  connect(create_layer, &QAction::triggered, this, [this] {
    const auto result = editor_.creation.create_layer_3d(current_creation_mode());
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    canvas().submit_scene(); sync_panels();
  });
#ifdef VECTO_ALEMBIC
  auto* import_alembic = cameras->addAction(QStringLiteral("Import Alembic…"));
  import_alembic->setObjectName(QStringLiteral("ImportAlembic"));
  connect(import_alembic, &QAction::triggered, this, [this] { hooks_.import_alembic(current_creation_mode()); });
#endif
  auto* create_camera = cameras->addAction(QStringLiteral("Camera"));
  create_camera->setObjectName(QStringLiteral("CreateCamera"));
  connect(create_camera, &QAction::triggered, this, [this] {
    const auto result = editor_.cameras.create_camera(current_creation_mode());
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    canvas().submit_scene(); sync_panels();
  });
  auto* spatial = cameras->addAction(QStringLiteral("Enable 3D for Selection"));
  spatial->setObjectName(QStringLiteral("EnableSpatialSelection"));
  connect(spatial, &QAction::triggered, this, [this] {
    const auto result = editor_.properties.set_properties({{std::string(vecto::core::kSpatialEnabled), true}}, "Enable 3D");
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    canvas().submit_scene(); sync_panels();
  });
  auto* make_3d = cameras->addAction(QStringLiteral("Make 3D"));
  make_3d->setObjectName(QStringLiteral("Make3DSelection"));
  make_3d->setToolTip(QStringLiteral("Turn the selected filled shapes into 3D solids for the path tracer"));
  connect(make_3d, &QAction::triggered, this, [this] {
    const auto result = editor_.solids.make_3d();
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    canvas().submit_scene(); sync_panels();
  });
  auto* remove_3d = cameras->addAction(QStringLiteral("Remove 3D"));
  remove_3d->setObjectName(QStringLiteral("Remove3DSelection"));
  remove_3d->setToolTip(QStringLiteral("Remove the 3D solid from the selected objects. Their 2D artwork and 3D placement stay."));
  connect(remove_3d, &QAction::triggered, this, [this] {
    const auto result = editor_.solids.remove_3d();
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    canvas().submit_scene(); sync_panels();
  });
  auto* shadow_catcher = cameras->addAction(QStringLiteral("Shadow Catcher"));
  shadow_catcher->setObjectName(QStringLiteral("CreateShadowCatcher"));
  shadow_catcher->setToolTip(QStringLiteral(
      "Add a plane that catches the shadows of 3D objects in the path tracer. It covers the artboard; "
      "use its placement presets to fit it around the objects"));
  connect(shadow_catcher, &QAction::triggered, this, [this] {
    const auto result = editor_.solids.create_shadow_catcher(current_creation_mode());
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    canvas().submit_scene(); sync_panels();
  });
  auto* area_light = cameras->addAction(QStringLiteral("Area Light"));
  area_light->setObjectName(QStringLiteral("CreateAreaLight"));
  area_light->setToolTip(QStringLiteral(
      "Add a rectangular light for the path tracer. It starts above and in front of the artboard, aimed "
      "at its centre; move and rotate it like any object"));
  connect(area_light, &QAction::triggered, this, [this] {
    const auto result = editor_.solids.create_area_light(current_creation_mode());
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    canvas().submit_scene(); sync_panels();
  });
  cameras->addSeparator();
  auto* activate = cameras->addAction(QStringLiteral("Make Selected Camera Active Output"));
  activate->setObjectName(QStringLiteral("MakeOutputCamera"));
  connect(activate, &QAction::triggered, this, [this] {
    if (!editor_.session.selection().primary) return;
    const auto result = editor_.cameras.make_output_camera(editor_.session.selection().primary);
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    else canvas().return_to_output_camera();
    canvas().submit_scene(); sync_panels();
  });
  auto* implicit = cameras->addAction(QStringLiteral("Use Implicit Front Output Camera"));
  connect(implicit, &QAction::triggered, this, [this] {
    const auto result = editor_.cameras.make_output_camera(std::nullopt);
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    else canvas().return_to_output_camera();
    canvas().submit_scene(); sync_panels();
  });
  auto* output_view = cameras->addAction(QStringLiteral("Return to Output Camera View"));
  output_view->setObjectName(QStringLiteral("ReturnToOutputCameraView"));
  connect(output_view,&QAction::triggered,this,[this] { canvas().return_to_output_camera(); });
}

QAction* CreationActions::modifier_menu_action(std::string_view id) const {
  const std::pair<std::string_view, QAction*> singles[]{
      {"modifier.generate.transform", create_transform_action_}, {"modifier.deformer.bend", create_bend_action_},
      {"modifier.generate.edge-highlight", create_edge_highlight_action_}, {"modifier.generate.cloner", create_cloner_action_},
      {"modifier.generate.repeat", create_repeat_action_}, {"modifier.generate.packing", create_packing_action_},
      {"modifier.generate.circle-packing", create_circle_packing_action_}, {"object.boolean", create_boolean_action_},
      {"object.live-paint", create_live_paint_action_}, {"object.blend", create_blend_action_},
      {"modifier.generate.morph", create_morph_action_}, {"object.point-cloud", create_point_cloud_action_},
      {"object.point-generator", create_point_generator_action_}, {"modifier.generate.point-loom", create_point_loom_action_},
      {"object.pattern", create_pattern_action_}, {"modifier.generate.halftone", create_halftone_action_},
      {"modifier.generate.speed-lines", create_speed_lines_action_}, {"modifier.generate.image_trace", create_image_trace_action_},
      {"modifier.generate.automata", create_automata_action_}, {"modifier.generate.particle-system", create_particle_system_action_},
      {"modifier.generate.trail", create_trail_action_}, {"modifier.generate.maze", create_maze_action_},
      {"modifier.generate.maze-solution", create_maze_solution_action_},
      {"modifier.generate.puzzle", create_puzzle_action_}};
  for (const auto& [key, action] : singles)
    if (key == id) return action;
  const auto tagged = QString::fromUtf8(id.data(), static_cast<qsizetype>(id.size()));
  for (const auto& actions : {std::span<QAction* const>(additional_deformer_actions_), std::span<QAction* const>(generate_actions_),
           std::span<QAction* const>(growth_actions_)})
    for (auto* action : actions)
      if (action->property(kModifierMenuEntryProperty).toString() == tagged) return action;
  return nullptr;
}

void CreationActions::populate_modifier_menu_section(QMenu& menu, vecto::core::ModifierMenuSection section) {
  hierarchy_menus_.push_back(&menu);
  for (const auto& group : vecto::core::kModifierMenuGroups) {
    if (group.section != section) continue;
    auto title = QString::fromUtf8(group.title.data(), static_cast<qsizetype>(group.title.size()));
    auto* submenu = menu.addMenu(title.replace(u'&', QStringLiteral("&&")));
    submenu->setObjectName(QString::fromUtf8(group.object_name.data(), static_cast<qsizetype>(group.object_name.size())));
    for (const auto& entry : vecto::core::kModifierMenuEntries) {
      if (entry.group != group.id) continue;
      if (entry.separator_before) submenu->addSeparator();
      if (auto* action = modifier_menu_action(entry.id)) submenu->addAction(action);
    }
  }
}

void CreationActions::populate_modifiers_menu(QMenu& menu) {
  populate_modifier_menu_section(menu, vecto::core::ModifierMenuSection::modifiers);
}

void CreationActions::populate_generators_menu(QMenu& menu) {
  populate_modifier_menu_section(menu, vecto::core::ModifierMenuSection::generators);
}

void CreationActions::populate_fields_menu(QMenu& menu) {
  QHash<QString, QMenu*> categories;
  for (std::size_t index = 0; index < kFieldCreationCatalog.size(); ++index) {
    const auto title = QString::fromLatin1(kFieldCreationCatalog[index].category);
    auto*& category = categories[title];
    if (!category) category = menu.addMenu(title);
    category->addAction(field_actions_[index]);
  }
}

void CreationActions::populate_fx_menu(QMenu& menu, const QString& action_prefix, const QString& menu_prefix) {
  fx_menus_.push_back(&menu);
  const auto add_effect = [this](vecto::core::EffectType type, bool preview) {
    auto target = hooks_.effect_target();
    if (!target) target = editor_.session.selection().primary;
    const auto visual = [&](const auto& id) {
      const auto* image = editor_.session.document().raster.find_image(id);
      return !image || !vecto::core::is_editorial_audio(*image);
    };
    if (target && !visual(*target)) target.reset();
    if (!target) for (const auto& id : editor_.session.selection().ordered)
      if (visual(id)) { target = id; break; }
    if (!target) return vecto::core::ActionResult{false, "Select a drawable before adding an effect"};
    std::size_t insertion = static_cast<std::size_t>(-1);
    const auto& document = editor_.session.document();
    if (const auto selected = editor_.session.selected_effect(); selected &&
        document.effects.effect_entries(selected->definition, selected->effect) == document.effects.effect_entries(*target)) {
      if (const auto* effects = document.effects.effect_entries(*target)) {
        const auto found = std::ranges::find(*effects, selected->effect, &vecto::core::EffectEntry::id);
        if (found != effects->end()) insertion = static_cast<std::size_t>(found - effects->begin()) + 1;
      }
    }
    auto selection = hooks_.effect_selection ? hooks_.effect_selection() : std::vector<vecto::core::EffectSelection>{};
    if (selection.empty() && editor_.session.selected_effect()) selection.push_back(*editor_.session.selected_effect());
    return preview ? editor_.effects.begin_effect_preview(*target, type, insertion, selection, true)
                   : editor_.effects.add_effect(*target, type, insertion, selection, true);
  };
  populate_effect_menu(&menu, [this, add_effect](vecto::core::EffectType type) {
    const auto result = add_effect(type, false);
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    else hooks_.inspect_added_effect();
  }, action_prefix, menu_prefix, effect_menu_preview(editor_, [add_effect](vecto::core::EffectType type) {
    return add_effect(type, true);
  }, [this] { canvas().submit_scene(); }));
  configure_audio_category(menu, &window_, editor_,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this](const QString& message) { shell_.show_warning(message); });
  menu.addSeparator();
  menu.addAction(create_filter_layer_action_);
}

void CreationActions::sync_selection() {
  using namespace vecto::core;
  const auto& document = editor_.session.document();
  const auto& selection = editor_.session.selection();
  const bool ready = editor_.session.document_open() && !editor_.session.transaction_active() &&
      !editor_.session.text_edit() &&
      !editor_.point_tags.active_point_selection_tag() && !editor_.timeline.timeline_selection().inspect_tracks;
  const auto* board = selection.primary ? document.owning_artboard(*selection.primary) : nullptr;
  const auto drawable = [&](const Uuid& id) {
    return object_capabilities(document, id).image_effects;
  };
  const auto unlocked = [&](const Uuid& id) {
    return document.contains_node(id) && !document.effective_lock(id, LockScope::hierarchy);
  };
  const bool hierarchy = ready && !editor_.session.selected_effect() &&
      (selection.ordered.empty() || (board && std::ranges::all_of(selection.ordered, [&](const Uuid& id) {
        const auto* owner = document.owning_artboard(id);
        return unlocked(id) && owner && owner->id == board->id &&
            (drawable(id) || document.find_bend(id) || document.find_boolean(id) ||
             document.find_blend(id) || document.find_instance(id) || document.point_source(id));
      })));
  bool fx = ready && selection.primary && !selection.ordered.empty() &&
      std::ranges::any_of(selection.ordered, [&](const Uuid& id) {
        return unlocked(id) && drawable(id);
      });
  if (fx) {
    if (const auto target = hooks_.effect_target()) {
      const auto* tag = document.appearance.find_style_tag(*target);
      const auto owners = document.appearance.style_owners(tag ? tag->definition : *target);
      fx = !owners.empty() && std::ranges::all_of(owners, unlocked);
    }
  }
  const auto enable = [](QMenu* menu, bool enabled) {
    menu->setEnabled(enabled);
    menu->menuAction()->setEnabled(enabled);
  };
  for (auto* menu : hierarchy_menus_) enable(menu, hierarchy);
  // Effect commands need a target; the FX menu and independent FX layer do not.
  // Visual categories follow the same rule, so an audio-only selection shows them disabled;
  // the Audio category keeps its own audio-clip rule (configure_audio_category).
  for (auto* menu : fx_menus_) {
    for (auto* action : menu->findChildren<QAction*>())
      if (action->data().isValid()) action->setEnabled(fx);
    for (auto* action : menu->actions())
      if (auto* category = action->menu(); category && category->title() != QStringLiteral("Audio")) action->setEnabled(fx);
  }
}

}  // namespace vecto_desktop
