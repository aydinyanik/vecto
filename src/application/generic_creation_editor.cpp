#include "vecto/core/editor_core.hpp"
#include "vecto/core/barcode_options.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/spatial.hpp"
#include "spatial_pose.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/solid_intent.hpp"
#include <numbers>
#include "vecto/core/perspective.hpp"
#include "vecto/core/blend_sources.hpp"
#include "point_generation_creation.hpp"
#include "creation_dispatch.hpp"
#include "layer_3d_authoring.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/primitive_creation.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/material_object.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "primitive_creation_editor.inc"

namespace vecto::core {
namespace {
ActionResult success(std::string message = {}) { return {true, std::move(message)}; }
ActionResult failure(std::string message) { return {false, std::move(message)}; }
}

ActionResult CreationCommands::create_rectangle(CreationMode mode) { return create_node(NodeKind::rectangle, mode); }
ActionResult CreationCommands::create_point_cloud(CreationMode mode) { return create_node(NodeKind::point_cloud, mode); }
ActionResult CreationCommands::create_group(CreationMode mode) { return create_node(NodeKind::group, mode); }
ActionResult CreationCommands::create_layer_3d(CreationMode mode) {
  return create_node(NodeKind::group, mode, ConstraintKind::hinge, nullptr,
      ForceKind::directional, false, nullptr, nullptr, nullptr, false, false, nullptr, nullptr, true);
}
ActionResult CreationCommands::create_filter_layer(CreationMode mode) {
  return create_node(NodeKind::group, mode, ConstraintKind::hinge, nullptr,
                     ForceKind::directional, true);
}
ActionResult CreationCommands::create_pattern(CreationMode mode) {
  // The tile starts at the selection's evaluated geometry size, so wrapped artwork repeats edge to edge.
  PatternIntent pattern;
  const auto& document = editor_.session_.document;
  std::optional<Rect> bounds;
  for (const auto& root : document.hierarchy_roots(editor_.session_.selection.ordered))
    for (const auto& item : editor_.evaluation_.evaluator().scene().items) {
      bool member{};
      for (std::optional<Uuid> cursor{item.owner}; cursor && !member; cursor = document.parent_of(*cursor))
        member = *cursor == root;
      if (member && item.paint_visible && !item.transformed_bounds.empty())
        bounds = bounds ? united(*bounds, item.transformed_bounds) : item.transformed_bounds;
    }
  if (bounds) {
    pattern.width = std::clamp(std::ceil(bounds->width), 1.0, 8192.0);
    pattern.height = std::clamp(std::ceil(bounds->height), 1.0, 8192.0);
  }
  return create_node(NodeKind::group, mode, ConstraintKind::hinge, nullptr, ForceKind::directional, false,
      nullptr, nullptr, nullptr, false, false, nullptr, nullptr, false, &pattern);
}
ActionResult CreationCommands::create_live_paint(CreationMode mode) {
  const LivePaintIntent paint;
  return create_node(NodeKind::group, mode, ConstraintKind::hinge, nullptr, ForceKind::directional, false,
      nullptr, nullptr, nullptr, false, false, nullptr, nullptr, false, nullptr, &paint);
}
ActionResult CreationCommands::create_blend(CreationMode mode) { return create_node(NodeKind::blend, mode); }
ActionResult CreationCommands::create_circle(CreationMode mode) { return create_node(NodeKind::circle, mode); }
ActionResult CreationCommands::create_arc(CreationMode mode) { return create_node(NodeKind::arc, mode); }
ActionResult CreationCommands::create_pie(CreationMode mode) { return create_node(NodeKind::pie, mode); }
ActionResult CreationCommands::create_star(CreationMode mode) { return create_node(NodeKind::star, mode); }
ActionResult CreationCommands::create_polygon(CreationMode mode) { return create_node(NodeKind::polygon, mode); }
ActionResult CreationCommands::create_donut(CreationMode mode) { return create_node(NodeKind::donut, mode); }
ActionResult CreationCommands::create_line(CreationMode mode) { return create_node(NodeKind::line, mode); }
ActionResult CreationCommands::create_arrow(CreationMode mode) { return create_node(NodeKind::arrow, mode); }
ActionResult CreationCommands::create_capsule(CreationMode mode) { return create_node(NodeKind::capsule, mode); }
ActionResult CreationCommands::create_cross(CreationMode mode) { return create_node(NodeKind::cross, mode); }
ActionResult CreationCommands::create_spiral(CreationMode mode) { return create_node(NodeKind::spiral, mode); }
ActionResult CreationCommands::create_gear(CreationMode mode) { return create_node(NodeKind::gear, mode); }
ActionResult CreationCommands::create_trapezoid(CreationMode mode) { return create_node(NodeKind::trapezoid, mode); }
ActionResult CreationCommands::create_parallelogram(CreationMode mode) {
  return create_node(NodeKind::parallelogram, mode);
}
ActionResult CreationCommands::create_speech_bubble(CreationMode mode) {
  return create_node(NodeKind::speech_bubble, mode);
}
ActionResult CreationCommands::create_heart(CreationMode mode) { return create_node(NodeKind::heart, mode); }
ActionResult CreationCommands::create_cloud(CreationMode mode) { return create_node(NodeKind::cloud, mode); }
ActionResult CreationCommands::create_crescent(CreationMode mode) {
  return create_node(NodeKind::crescent, mode);
}
ActionResult CreationCommands::create_teardrop(CreationMode mode) {
  return create_node(NodeKind::teardrop, mode);
}
ActionResult CreationCommands::create_grid(CreationMode mode) {
  return create_node(NodeKind::grid, mode);
}
ActionResult CreationCommands::create_tetromino(CreationMode mode) {
  return create_node(NodeKind::tetromino, mode);
}
ActionResult CreationCommands::create_rose(CreationMode mode) {
  return create_node(NodeKind::rose, mode);
}
ActionResult CreationCommands::create_maurer_rose(CreationMode mode) {
  return create_node(NodeKind::maurer_rose, mode);
}
ActionResult CreationCommands::create_lissajous(CreationMode mode) {
  return create_node(NodeKind::lissajous, mode);
}
ActionResult CreationCommands::create_hypocycloid(CreationMode mode) {
  return create_node(NodeKind::hypocycloid, mode);
}
ActionResult CreationCommands::create_fractal_curve(CreationMode mode) {
  return create_node(NodeKind::fractal_curve, mode);
}

ActionResult CreationCommands::create_particles_3d(Particle3DRole role, CreationMode mode) {
  if (!particle_3d_role_info(role)) return failure("Unknown 3D particle role");
  Particle3DIntent settings; settings.role = role;
  if(particle_3d_has_appearance(role))initialize_particle_3d_appearance(settings);
  if(role==Particle3DRole::trail)initialize_particle_3d_trail(settings);
  return create_node(NodeKind::group, mode, ConstraintKind::hinge, nullptr, ForceKind::directional,
      false, nullptr, nullptr, nullptr, false, false, nullptr, nullptr, false, nullptr, nullptr, nullptr, false, &settings);
}

ActionResult CreationCommands::create_node(NodeKind kind, CreationMode mode, ConstraintKind constraint,
                                           const ImageIntent* image, ForceKind force, bool filter_layer,
                                           const PerspectiveIntent* perspective, const ArtboardCompositionIntent* composition,
                                           const CameraIntent* camera, bool drawing_layer, bool bone,
                                           const PlaneIntent* plane, const AreaLightIntent* light, bool layer_3d,
                                            const PatternIntent* pattern, const LivePaintIntent* live_paint,
                                            const DimensionIntent* dimension, bool selection_object, const Particle3DIntent* particles_3d,
                                              const SelectionObjectIntent* selection_rules,
                                              const Parametric3DIntent* parametric_3d) {
  if (parametric_3d && (kind != NodeKind::parametric_3d || !valid_parametric_3d(*parametric_3d)))
    return failure("Invalid parametric 3D source");
  if (kind == NodeKind::image && !image) return failure("Place Image requires a prepared source");
  if (kind == NodeKind::boolean_compound) return create_boolean(mode);
  if (!editor_.session_.document_open) return failure("cannot create in a closed document");
  if (editor_.session_.transaction) return failure("cannot create while an edit transaction is active");
  if (kind == NodeKind::instance) return failure("linked instances require an explicit source");
  if (kind == NodeKind::text) return failure("point Text creation requires a canvas position");
  PhysicsConstraintIntent hinge_intent;
  if (kind == NodeKind::physics_constraint) {
    const auto result = editor_.physics.prepare_physics_constraint(constraint, mode, hinge_intent);
    if (!result.ok) return result;
  }
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  auto roots = candidate.hierarchy_roots(editor_.session_.selection.ordered);
  // A 3D Layer never goes inside a 3D Particle System: a selected Emitter or operator
  // stands for its whole System, so the Layer wraps (or sits beside) the System.
  if (layer_3d) {
    for (auto& root : roots) {
      for (auto ancestor = candidate.parent_of(root); ancestor; ancestor = candidate.parent_of(*ancestor)) {
        const auto* group = candidate.find_group(*ancestor);
        if (group && group->particles_3d && group->particles_3d->role == Particle3DRole::system)
          root = *ancestor;
      }
    }
    roots = candidate.hierarchy_roots(roots);
  }
  if (camera && mode == CreationMode::parent && !roots.empty()) return failure("Cameras cannot wrap child geometry");
  // A Sprite supplies an Emitter's or Group's appearance; it never wraps other particle objects.
  if (particles_3d && particles_3d->role == Particle3DRole::sprite && mode != CreationMode::normal &&
      std::ranges::any_of(roots,[&](const auto& root){
        const auto* group=candidate.find_group(root);
        return group && group->particles_3d && !particle_3d_has_appearance(group->particles_3d->role);}))
    return failure("Select an Emitter or Particle Group, or the artwork, to create a Sprite");
  const auto particle_role=[&](const Uuid& root)->std::optional<Particle3DRole> {
    const auto* group=candidate.find_group(root);
    return group && group->particles_3d?std::optional{group->particles_3d->role}:std::nullopt;
  };
  // A Condition wraps the selected operators, so they act only where it passes (4.3).
  if (particles_3d && particles_3d->role == Particle3DRole::condition && mode == CreationMode::selection_aware &&
      !roots.empty() && std::ranges::all_of(roots,[&](const auto& root){
        const auto role=particle_role(root);return role && particle_3d_operator(*role);}))
    mode = CreationMode::parent;
  if (particles_3d && particles_3d->role != Particle3DRole::system &&
      mode == CreationMode::selection_aware && !roots.empty() &&
      std::ranges::all_of(roots,[&](const auto& root){
        // A Sprite belongs inside the Emitter or Group whose appearance it supplies.
        if(particles_3d->role==Particle3DRole::sprite) {
          const auto* group=candidate.find_group(root);
          return group && group->particles_3d && particle_3d_has_appearance(group->particles_3d->role);
        }
        // Operators also go inside a selected Condition.
        return is_particle_3d_target(candidate,root) ||
            (particle_3d_operator(particles_3d->role) && particle_role(root)==Particle3DRole::condition);}))
    mode = CreationMode::child;
  // Another particle object selected inside a system (a Kaleidoscope, Trail, operator, Emitter):
  // the new object goes beside it in the same System or Group, never outside the system or
  // wrapping it.
  if (particles_3d && particles_3d->role != Particle3DRole::system && mode == CreationMode::selection_aware &&
      !roots.empty() && std::ranges::all_of(roots,[&](const auto& root){
        const auto role=particle_role(root);const auto parent=candidate.parent_of(root);
        return role && *role!=Particle3DRole::system && parent && particle_role(*parent);}))
    mode = CreationMode::sibling;
  if (selection_object && mode == CreationMode::selection_aware) mode = CreationMode::normal;
  if (camera && mode == CreationMode::selection_aware) mode = CreationMode::normal;
  if (plane && mode == CreationMode::selection_aware) mode = CreationMode::normal;
  if (light && mode == CreationMode::selection_aware) mode = CreationMode::normal;
  if (dimension && mode == CreationMode::selection_aware) mode = CreationMode::normal;
  if (composition && !roots.empty() && mode == CreationMode::parent)
    return failure("An Artboard Instance cannot contain children; use Create Artboard from Selection to wrap them");
  if (composition && mode == CreationMode::selection_aware) mode = CreationMode::normal;
  if (kind == NodeKind::blend) {
    if (roots.size() < 2 || mode != CreationMode::selection_aware)
      return failure("Blend requires at least two selected geometry objects");
    const auto supported_source = [&](const Uuid& id) {
      const auto source_kind = candidate.node_kind(id);
      return source_kind && is_blend_source_kind(*source_kind);
    };
    if (!std::ranges::all_of(roots, supported_source))
      return failure("Blend sources must be shapes, text, or groups of geometry");
    for (const auto& root : roots) {
      const auto source = collect_blend_source_items(
          editor_.session_.document, root, editor_.evaluation_.evaluator().scene().items);
      if (source.empty()) return failure("Blend source has no evaluated vector geometry");
      for (const auto* item : source) {
        std::string diagnostic;
        if (!infer_blend_correspondence(*item->path, *item->path, &diagnostic))
          return failure(diagnostic);
      }
    }
    mode = CreationMode::parent;
  } else {
    mode = creation_dispatch::resolve_mode(mode, !roots.empty(),
        (kind == NodeKind::group || kind == NodeKind::layout) ? CreationMode::parent
                                                              : CreationMode::normal);
  }
  // Child/Sibling derive the primary only from a selected root that is itself primary.
  creation_dispatch::CreatedNodes nodes{editor_.session_.selection.primary};
  const bool primitive_kind = kind >= NodeKind::rectangle && kind <= NodeKind::material;
  auto make = [&](const HierarchyTarget& target, TransformIntent transform = {}) {
    if (kind == NodeKind::physics_force) {
      PhysicsForceIntent value;value.transform=transform;value.noise.remap=default_noise_remap();
      value.kind=force;value.name=std::string(force_kind_name(value.kind));
      if(value.kind==ForceKind::acceleration||value.kind==ForceKind::turbulence||
          value.kind==ForceKind::attractor||value.kind==ForceKind::vortex)value.magnitude=1;
      if(value.kind==ForceKind::torque)value.magnitude=1;
      if(value.kind==ForceKind::impulse){value.magnitude=1;value.event_frame=editor_.timeline_.current_frame;}
      for(const auto& root:roots)if(const auto* body=candidate.physics.rigid_body(root);body&&body->enabled&&body->mode==RigidBodyMode::dynamic)
        value.targets.push_back({root});
      for(const auto& root:roots)if(const auto* rope=candidate.physics.rope(root);rope&&rope->enabled)value.targets.push_back({root});
      for(const auto& root:roots)if(const auto* generator=candidate.find_generate_modifier(root);
          generator&&generator->kind==GenerateModifierKind::particle_system&&
          std::ranges::none_of(value.targets,[&](const auto& target){return target.owner==root;}))value.targets.push_back({root});
      for(const auto& root:roots) {
        auto owner=std::optional{root};
        const auto* group=candidate.find_group(root);
        if(group && group->particles_3d && group->particles_3d->role==Particle3DRole::condition)
          while(owner && !is_particle_3d_target(candidate,*owner))owner=candidate.parent_of(*owner);
        if(owner && is_particle_3d_target(candidate,*owner) &&
            std::ranges::none_of(value.targets,[&](const auto& entry){return entry.owner==*owner;}))
          value.targets.push_back({*owner});
      }
      return candidate.physics.create_physics_force(target,std::move(value));
    }
    if (kind == NodeKind::physics_constraint) {
      if(hinge_intent.cloner&&!candidate.physics.rigid_body(*hinge_intent.cloner)) {
        RigidBodyIntent body;body.owner=*hinge_intent.cloner;body.collision_tolerance=2;
        if(!candidate.physics.set_rigid_body(body))return Uuid{};
      }
      auto value=hinge_intent; value.transform=transform;
      return candidate.physics.create_physics_constraint(target,std::move(value));
    }
    if (kind == NodeKind::image) {
      auto value = *image; value.transform = transform;
      if (value.gltf || value.splat) value.transform.spatial.enabled = true;
      if (value.splat) fit_splat_placement(value.transform, *value.splat);
      return candidate.raster.create_image(target, std::move(value));
    }
    if (kind == NodeKind::paint_layer) {
      PaintLayerIntent value; value.transform = transform;
      return candidate.raster.create_paint_layer(target, std::move(value));
    }
    // A 3D Spline starts empty; the Pen then draws into it (splines-3d.md 6). It is a
    // card from the start, so its points can leave the plane at once. Like any card it
    // needs no 3D Layer: it is not a traced participant.
    if (kind == NodeKind::spline_3d) {
      transform.spatial.enabled = true;
      return candidate.splines_3d.create(target, transform, {});
    }
    if (kind == NodeKind::layout) return candidate.create_layout(target, transform);
    if (kind == NodeKind::group) {
      double camera_distance{};
      if (camera) {
        const auto* board = candidate.find_artboard(target.artboard);
        if (!board) return Uuid{};
        // Frame the artboard from every insertion mode: place the default eye in the
        // parent's spatial frame instead of inheriting a sibling's or parent's pose.
        const CameraView framing{*camera, {}, board->width, board->height};
        camera_distance = framing.project({}).coefficients[4];
        // The eye looks straight at the artboard whatever the parent's orientation.
        transform = {};
        transform.spatial.enabled = true;
        transform.position = {board->width / 2, board->height / 2};
        transform.spatial.position_z = -camera_distance;
        if (target.parent) {
          const auto parent = spatial_world(candidate, *target.parent);
          const auto above = parent ? inverse(*parent) : std::nullopt;
          const auto local = above ? pose_in_parent(*above, transform) : std::nullopt;
          if (!local) return Uuid{};  // A sheared parent cannot hold the pose.
          transform = *local;
        }
      }
      if ((plane || light) && mode != CreationMode::normal) {
        // Child, sibling and wrapper creation keep the shared insertion transform
        // (identity, the selected root's transform and pivot, or the wrapper's).
        transform.spatial.enabled = true;
      } else if (plane || light) {
        // An artboard-spatial pose, expressed in the parent's frame (position and
        // orientation): a catcher lies flat on the artboard plane (z = 0) at its centre;
        // a light sits above and in front of the artboard, aimed at its centre.
        const auto* board = candidate.find_artboard(target.artboard);
        if (!board) return Uuid{};
        TransformIntent pose;
        pose.spatial.enabled = true;
        if (plane) {
          pose.position = {board->width / 2, board->height / 2};
        } else {
          const auto placement = area_light_default_placement(board->width, board->height);
          pose.position = {placement.x, placement.y};
          pose.spatial.position_z = placement.z;
          pose.spatial.rotation_x = placement.rotation_x;
        }
        transform = pose;
        if (target.parent) {
          const auto parent = spatial_world(candidate, *target.parent);
          const auto above = parent ? inverse(*parent) : std::nullopt;
          const auto local = above ? pose_in_parent(*above, pose) : std::nullopt;
          if (!local) return Uuid{};  // A sheared parent cannot hold the pose.
          transform = *local;
        }
      }
      const auto id = candidate.create_group(target, transform,
          particles_3d ? std::string(particle_3d_role_info(particles_3d->role)->name) : layer_3d ? "3D Layer" : camera ? "Camera" : plane ? "Shadow Catcher" : light ? "Area Light" : composition ? "Artboard Instance" : perspective ? std::string(perspective_role_name(perspective->role)) : filter_layer ? "FX layer" :
          selection_object ? "Selection Object" : dimension ? "Dimension" : pattern ? "Pattern" : live_paint ? "Live Fill" : "Null");
      if (particles_3d && !id.empty()) {
        auto group = *candidate.find_group(id); group.particles_3d = *particles_3d;
        group.transform.spatial.enabled = true;
        if (!candidate.replace_group(id, std::move(group))) return Uuid{};
        if (particles_3d->role == Particle3DRole::system) {
          const auto child = candidate.create_group({target.artboard, id, 0}, {}, "Emitter");
          auto emitter = *candidate.find_group(child); emitter.particles_3d.emplace();
          emitter.particles_3d->role = Particle3DRole::emitter;
          initialize_particle_3d_appearance(*emitter.particles_3d);
          emitter.transform.spatial.enabled = true;
          if (!candidate.replace_group(child, std::move(emitter))) return Uuid{};
        }
      }
      if (selection_object && !id.empty()) {
        auto group = *candidate.find_group(id); group.selection_object = selection_rules ? *selection_rules : SelectionObjectIntent{};
        group.transform = {};
        if (!candidate.replace_group(id, std::move(group))) return Uuid{};
      }
      if (layer_3d && !id.empty()) {
        auto group = *candidate.find_group(id);
        group.blend_mode = BlendMode::normal;
        Layer3DIntent settings; settings.owner = id;
        if (!candidate.replace_group(id, std::move(group)) || !candidate.layers_3d.set(settings)) return Uuid{};
      }
      if (camera && !id.text().empty()) {
        auto value = *candidate.find_group(id); value.camera = *camera;
        value.camera->orthographic_height = candidate.find_artboard(target.artboard)->height;
        // Focus starts on the framed artboard plane, so enabling depth of field keeps it sharp.
        value.camera->focus_distance = length_from_pixels(camera_distance, LengthUnit::centimeters);
        if (!candidate.replace_group(id, std::move(value)) || !valid_camera_scene(candidate)) return Uuid{};
      }
      if (plane && !id.text().empty()) {
        const auto* board = candidate.find_artboard(target.artboard);
        auto value = *plane; value.owner = id;
        value.width = board->width; value.height = board->height;
        if (!candidate.planes.set_plane(std::move(value))) return Uuid{};
      }
      if (light && !id.text().empty()) {
        auto value = *light; value.owner = id;
        if (!candidate.area_lights.set_area_light(std::move(value))) return Uuid{};
      }
      if (composition && !id.text().empty()) {
        auto value = *candidate.find_group(id); value.composition = *composition; value.blend_mode = BlendMode::normal;
        if (const auto* source = candidate.find_artboard(composition->source)) value.name = source->name;
        if (!candidate.replace_group(id, std::move(value))) return Uuid{};
      }
      if (perspective && !initialize_perspective_group(candidate, id, *perspective)) return Uuid{};
      if (filter_layer && !id.text().empty()) {
        auto value = *candidate.find_group(id);
        value.filter_layer = FilterLayerMode::combined;
        if (!candidate.replace_group(id, std::move(value))) return Uuid{};
      }
      if (pattern && !id.text().empty()) {
        auto value = *candidate.find_group(id);
        value.pattern = *pattern;
        if (!candidate.replace_group(id, std::move(value))) return Uuid{};
      }
      if (live_paint && !id.text().empty()) {
        auto value = *candidate.find_group(id);
        value.live_paint = *live_paint;
        if (!candidate.replace_group(id, std::move(value))) return Uuid{};
        // It fills the face under its position with its own Fill (or Stroke, once switched).
        candidate.appearance.add_default_appearance(id, FillIntent{make_uuid_v7()});
      }
      if (dimension && !id.empty()) {
        auto value = *candidate.find_group(id);
        value.dimension = *dimension; value.blend_mode = BlendMode::normal;
        if (!candidate.replace_group(id, std::move(value))) return Uuid{};
        candidate.appearance.add_default_appearance(id, FillIntent{make_uuid_v7(), {34, 34, 34, 255}});
      }
      return id;
    }
    if (kind == NodeKind::blend) return candidate.create_blend(target, transform);
    if (kind == NodeKind::point_generator) {
      const auto id = candidate.create_point_generator(target, transform);
      // A selected ancestor (child creation) cannot be its descendant's Reference: that is a cycle.
      bool ancestor = false;
      for (auto cursor = candidate.parent_of(id); cursor && editor_.session_.selection.primary && !ancestor; cursor = candidate.parent_of(*cursor))
        ancestor = *cursor == *editor_.session_.selection.primary;
      if (const auto* value = candidate.find_point_generator(id); value && editor_.session_.selection.primary && !ancestor) {
        auto copy = *value;
        initialize_point_region(copy,candidate,editor_.session_.selection.primary);
        if (!candidate.replace_point_generator(id, std::move(copy))) return Uuid{};
      }
      return id;
    }
    if (kind == NodeKind::point_cloud)
      return candidate.create_point_cloud(target, transform);
    if (kind == NodeKind::background || kind == NodeKind::material) {
      // Its frame is the artboard's, so the transform undoes the parent's and
      // the Background or Material covers the artboard in every insertion mode.
      transform = {};
      if (target.parent) {
        const auto* board = candidate.find_artboard(target.artboard);
        const auto parent_world = candidate.world_matrix(*target.parent);
        const auto inverse_parent = parent_world ? inverse(*parent_world) : std::nullopt;
        const auto local = board && inverse_parent
            ? decompose(compose(*inverse_parent, affine_from(board->transform))) : std::nullopt;
        if (!local) return Uuid{};
        transform = *local;
      }
    }
    if (kind == NodeKind::parametric_3d) {
      transform.spatial.enabled = true;
      const auto id = candidate.create_primitive(PrimitiveKind::parametric_3d, target, transform);
      if (id.empty()) return id;
      auto value = *candidate.find_primitive(id);
      value.parametric_3d = parametric_3d ? *parametric_3d : Parametric3DIntent{};
      value.name = std::string(parametric_3d_type(value.parametric_3d.kind)->label);
      if (!candidate.replace_primitive(id, std::move(value))) return Uuid{};
      SolidIntent solid;
      solid.owner = id;
      solid.direction = SolidDirection::both;
      if (!candidate.solids.set_solid(solid)) return Uuid{};
      return id;
    }
    if (primitive_kind) return candidate.create_primitive(
        static_cast<PrimitiveKind>(static_cast<unsigned>(kind) -
                                   static_cast<unsigned>(NodeKind::rectangle)),
        target, transform);
    return Uuid{};
  };
  const auto* active = candidate.find_artboard(editor_.session_.active_artboard_id);
  if (!active) return failure("the active artboard no longer exists");
  const auto dispatched = creation_dispatch::dispatch(mode, roots, nodes, [&](Uuid& id) {
    TransformIntent transform;
    const bool centered_without_selection = roots.empty() &&
        (bone || kind == NodeKind::physics_force ||
         (particles_3d && (particles_3d->role == Particle3DRole::system ||
                          particles_3d->role == Particle3DRole::emitter)));
    if (kind == NodeKind::image || kind == NodeKind::point_cloud || kind == NodeKind::point_generator ||
        primitive_kind || centered_without_selection)
      transform.position = {active->width * 0.5, active->height * 0.5};
    // A Background starts behind everything else in its parent.
    const bool at_back = kind == NodeKind::background;
    HierarchyTarget target{active->id, std::nullopt, at_back ? 0 : active->children.size()};
    // A Perspective Grid or empty Pattern starts centered, so its tile is visible.
    if ((perspective && perspective->role == PerspectiveRole::grid) || pattern)
      transform.position = {active->width * 0.5, active->height * 0.5};
    else if (perspective) {
      const auto anchor = editor_.perspective.drawing_plane().has_value() ? editor_.perspective.drawing_plane() : editor_.session_.selection.primary;
      const auto grid = anchor ? perspective_ancestor(candidate, *anchor, PerspectiveRole::grid) : std::nullopt;
      if (!grid) return failure("Select a Perspective Grid or one of its planes first");
      target.parent = grid; target.index = candidate.children_of(*grid)->size();
    } else if (const auto drawing = editor_.perspective.drawing_target(); drawing && drawing->parent &&
        editor_.perspective.drawing_plane() &&  // menu creation keeps its hierarchy rules on Drawing Layers
        (primitive_kind || kind == NodeKind::group ||
         kind == NodeKind::layout || kind == NodeKind::point_cloud || kind == NodeKind::image ||
         kind == NodeKind::paint_layer)) {
      target = *drawing;
      if (at_back) target.index = 0;
      transform.position = {};
    }
    if ((plane || light) && editor_.session_.selection.primary) {
      if (const auto layer = enclosing_layer_3d(candidate, *editor_.session_.selection.primary))
        target = {candidate.owning_artboard(*layer)->id, layer, candidate.children_of(*layer)->size()};
    }
    id = make(target, transform);
    return id.text().empty() ? failure("normal creation target is invalid") : success();
  }, [&](const Uuid& root, Uuid& id) {
    if (candidate.find_instance(root) || candidate.effective_lock(root, LockScope::hierarchy, true))
      return failure("selected node cannot accept children");
    const auto* board = candidate.owning_artboard(root);
    const auto* children = candidate.children_of(root);
    if (!board || !children) return failure("selected node cannot accept children");
    id = make({board->id, root, kind == NodeKind::background ? 0 : children->size()});
    return id.text().empty() ? failure("child creation failed atomically") : success();
  }, [&](const Uuid& root, Uuid& id) {
    if (candidate.effective_lock(root, LockScope::hierarchy)) return failure("hierarchy is locked");
    const auto* board = candidate.owning_artboard(root);
    const auto parent = candidate.parent_of(root);
    const auto* siblings = parent ? candidate.children_of(*parent) : &board->children;
    const auto found = std::ranges::find(*siblings, root);
    const auto index = static_cast<std::size_t>(found - siblings->begin()) + 1;
    id = make({board->id, parent, index}, *candidate.transform_of(root));
    return id.text().empty() ? failure("sibling creation failed atomically") : success();
  }, [&](Uuid& wrapper_id) {
    const auto* board = candidate.owning_artboard(roots.front());
    if (!board) return failure("selection has no owning artboard");
    for (const auto& root : roots) {
      const auto* owner = candidate.owning_artboard(root);
      if (!owner || owner->id != board->id)
        return failure("a shared parent cannot wrap roots from different artboards");
      if (candidate.effective_lock(root, LockScope::hierarchy)) return failure("hierarchy is locked");
    }
    const auto common_parent = candidate.parent_of(roots.front());
    const auto* siblings = common_parent ? candidate.children_of(*common_parent) : &board->children;
    std::size_t insertion = siblings->size();
    for (const auto& root : roots) {
      const auto found = std::ranges::find(*siblings, root);
      if (found != siblings->end()) insertion = std::min(insertion,
          static_cast<std::size_t>(found - siblings->begin()));
    }
    TransformIntent wrapper;
    if (roots.size() == 1) wrapper = *candidate.transform_of(roots.front());
    else {
      // The new Null sits at the average of the roots' pivots (their local
      // origins in world space), like a single-root wrap keeps that root's pivot.
      Point center{};
      for (const auto& root : roots) {
        const auto world = candidate.world_matrix(root);
        if (!world) return failure("wrapped root has no world transform");
        const auto pivot = transform_point(*world, Point{});
        center.x += pivot.x / static_cast<double>(roots.size());
        center.y += pivot.y / static_cast<double>(roots.size());
      }
      AffineTransform parent_world = affine_from(board->transform);
      if (common_parent) parent_world = *candidate.world_matrix(*common_parent);
      const auto inverse_parent = inverse(parent_world);
      if (!inverse_parent) return failure("wrapper parent transform is singular");
      wrapper.position = transform_point(*inverse_parent, center);
    }
    wrapper_id = make({board->id, common_parent, insertion}, wrapper);
    if (wrapper_id.text().empty() || !editor_.hierarchy.stage_hierarchy_move(candidate, roots, {board->id, wrapper_id, 0}, true))
      return failure("parent creation failed atomically");
    // A selection of vector shapes, text and geometry generators becomes the source of the
    // system's Emitter in Shape mode (particles-3d.md 4.1); simulations and other selections
    // stay direct children of the system.
    const auto vector_shape = [&](const Uuid& id) {
      const auto* group = candidate.find_group(id);
      const auto* generate = candidate.find_generate_modifier(id);
      return candidate.find_primitive(id) || candidate.find_path(id) || candidate.find_text(id) ||
          candidate.splines_3d.find(id) ||
          candidate.find_boolean(id) || candidate.find_blend(id) || (group && !group->particles_3d) ||
          (generate && generates_ordered_members(generate->kind) && generate->kind != GenerateModifierKind::trail &&
           generate->kind != GenerateModifierKind::automata);
    };
    if (particles_3d && particles_3d->role == Particle3DRole::system && std::ranges::all_of(roots, vector_shape)) {
      std::optional<Uuid> emitter;
      if (const auto* children = candidate.children_of(wrapper_id))
        for (const auto& id : *children)
          if (const auto* group = candidate.find_group(id);
              group && group->particles_3d && group->particles_3d->role == Particle3DRole::emitter) { emitter = id; break; }
      if (!emitter) return failure("3D Particle System has no Emitter to receive the shapes");
      const auto emitter_id = *emitter;
      if (!editor_.hierarchy.stage_hierarchy_move(candidate, roots, {board->id, emitter_id, 0}, true))
        return failure("Shape emitter source wrapping failed atomically");
      auto group = *candidate.find_group(emitter_id);
      group.particles_3d->emitter_shape = Particle3DEmitterShape::shape;
      if (!candidate.replace_group(emitter_id, std::move(group))) return failure("Shape emitter mode could not be set");
    }
    if (kind == NodeKind::blend) {
      const auto* children = candidate.children_of(wrapper_id);
      if (!children || children->size() < 2)
        return failure("Blend source wrapping failed atomically");
      if (editor_.session_.selection.primary &&
          std::ranges::find(*children, *editor_.session_.selection.primary) != children->end() &&
          children->back() != *editor_.session_.selection.primary &&
          !candidate.hierarchy.move_hierarchy(
              {*editor_.session_.selection.primary}, {board->id, wrapper_id, children->size()}))
        return failure("Blend source order could not make the primary object the final source");
      children = candidate.children_of(wrapper_id);
      const auto* left = candidate.find_path((*children)[0]);
      const auto* right = candidate.find_path((*children)[1]);
      const auto evaluated_geometry = [&](const Uuid& id) {
        const auto members = collect_blend_source_items(
            editor_.session_.document, id, editor_.evaluation_.evaluator().scene().items);
        return members.empty() ? std::shared_ptr<const CanonicalPath>{}
                               : members.front()->path;
      };
      const auto evaluated_left = evaluated_geometry((*children)[0]);
      const auto evaluated_right = evaluated_geometry((*children)[1]);
      if (!evaluated_left || !evaluated_right)
        return failure("Blend source geometry is unavailable");
      std::string correspondence_diagnostic;
      auto correspondence = infer_blend_correspondence(
          *evaluated_left, *evaluated_right, &correspondence_diagnostic);
      if (collect_blend_source_items(editor_.session_.document, (*children)[0], editor_.evaluation_.evaluator().scene().items).size() > 1 ||
          collect_blend_source_items(editor_.session_.document, (*children)[1], editor_.evaluation_.evaluator().scene().items).size() > 1)
        correspondence = BlendContourCorrespondence{};
      if (!correspondence)
        return failure(correspondence_diagnostic.empty()
            ? "Blend source correspondence failed" : correspondence_diagnostic);
      auto recipe = *candidate.find_blend(wrapper_id);
      recipe.source_a = (*children)[0];
      recipe.source_b = (*children)[1];
      recipe.start_index_a = static_cast<std::uint32_t>(
          correspondence->source_a_start);
      recipe.start_index_b = static_cast<std::uint32_t>(
          correspondence->source_b_start);
      recipe.reverse_a = correspondence->source_a_reversed;
      recipe.reverse_b = correspondence->source_b_reversed;
      if (left && right && left->contours.size() == 1 && right->contours.size() == 1) {
        const auto& a = left->contours[0];
        const auto& b = right->contours[0];
        recipe.start_anchor_a = a.anchors[recipe.start_index_a].id;
        recipe.start_anchor_b = b.anchors[recipe.start_index_b].id;
        recipe.segment_pairs.clear();
      }
      if (!candidate.replace_blend(wrapper_id, std::move(recipe)))
        return failure("Blend correspondence could not be committed");
    }
    return success();
  });
  if (!dispatched.ok) return dispatched;
  const auto& created = nodes.ids;
  // A Material starts with its channel graph; one Material per artboard
  // (procedural-materials.md 8).
  if (kind == NodeKind::material) {
    for (const auto& id : created)
      if (!attach_material_graph(candidate, id)) return failure("Material graph could not be attached");
    if (auto refusal = material_placement_refusal(editor_.session_.document, candidate); !refusal.empty())
      return failure(std::move(refusal));
  }
  if (drawing_layer)
    if (const auto result = editor_.drawing_layers.initialize_drawing_layers(candidate, created); !result.ok) return result;
  if (bone)
    if (const auto result = editor_.drawing_layers.initialize_bones(candidate, created); !result.ok) return result;
  const auto normalization = plan_layer_3d_normalization(editor_.session_.document, candidate, created,
      (plane || light || (kind == NodeKind::parametric_3d && mode == CreationMode::normal) ||
       (image && (image->gltf || image->splat) && mode == CreationMode::normal))
          ? Layer3DNormalizationPolicy::target_layer : Layer3DNormalizationPolicy::preserve_destination_slots,
      {}, &editor_.evaluation_.evaluator().scene());
  if (const auto result = Layer3DAuthoring(editor_.hierarchy).apply(candidate, normalization); !result.ok) return result;
  if (kind == NodeKind::parametric_3d)
    for (const auto& id : created) candidate.mutable_transform(id)->spatial.enabled = true;
  editor_.session_.document = std::move(candidate);
  if (perspective && perspective->role == PerspectiveRole::grid)
    editor_.tools_.drawing_plane = editor_.session_.document.children_of(created.front())->front();
  else if (perspective && perspective->role == PerspectiveRole::plane)
    editor_.tools_.drawing_plane = created.front();
  creation_dispatch::select_created(editor_.session_.selection, nodes);
  editor_.evaluate();
  const std::string label = layer_3d ? "Create 3D Layer" : camera ? "Create Camera" : plane ? "Create Shadow Catcher" : light ? "Create Area Light" : composition ? "Place Artboard" : perspective ? "Create " + std::string(perspective_role_name(perspective->role)) :
      kind == NodeKind::physics_force ? "Create Force" :
      kind == NodeKind::physics_constraint ? "Create Hinge" :
      kind == NodeKind::image ? "Place Image" :
      kind == NodeKind::paint_layer ? "Create Paint Layer" :
      kind == NodeKind::group ? (particles_3d ? "Create " + std::string(particle_3d_role_info(particles_3d->role)->name) :
          drawing_layer ? "Create Drawing Layer" : bone ? "Create Bone" : filter_layer ? "Create FX layer" :
          dimension ? "Create Dimension" : pattern ? "Create Pattern" : live_paint ? "Create Live Fill" : "Create Null") :
      kind == NodeKind::layout ? "Create Layout" :
      kind == NodeKind::blend ? "Create Blend" :
      kind == NodeKind::point_generator ? "Create Point Generator" :
        kind == NodeKind::point_cloud ? "Create Manual Point Cloud" :
      kind == NodeKind::spline_3d ? "Create 3D Spline" :
      "Create " + std::string(primitive_kind_name(static_cast<PrimitiveKind>(
          static_cast<unsigned>(kind) - static_cast<unsigned>(NodeKind::rectangle))));
  editor_.push_history(label, before);
  return success();
}

}  // namespace vecto::core
