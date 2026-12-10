#include "vecto/core/constraint_commands.hpp"
#include "product_canvas.hpp"
#include "character_edit_state.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/rig_weight_overlay.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/retarget_map.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/object_constraint_pass.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/snapping.hpp"

#include <QGuiApplication>

#include <cmath>
#include <limits>
#include <numbers>

namespace vecto::ui::windows {
namespace {
double segment_distance(core::Point p, core::Point a, core::Point b) {
  const double dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
  const double t = length > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / length, 0.0, 1.0) : 0.0;
  return std::hypot(p.x - (a.x + dx * t), p.y - (a.y + dy * t));
}
std::optional<core::AffineTransform> parent_space(const core::Document& doc, const core::Uuid& id) {
  if (const auto parent = doc.parent_of(id)) return doc.world_matrix(*parent);
  const auto* board = doc.owning_artboard(id);
  return board ? std::optional{core::affine_from(board->transform)} : std::nullopt;
}
std::optional<core::Point> pivot_world(const core::Document& doc, const core::Uuid& id) {
  const auto world = doc.world_matrix(id);
  const auto* transform = doc.transform_of(id);
  return world && transform ? std::optional{core::transform_point(*world, transform->origin)} : std::nullopt;
}
// Node `id` and everything below it: what a posing drag of it carries along.
std::vector<core::Uuid> carried_by(const core::Document& doc, const core::Uuid& id) {
  std::vector<core::Uuid> nodes{id};
  for (std::size_t index = 0; index < nodes.size(); ++index)
    if (const auto* children = doc.children_of(nodes[index]))
      nodes.insert(nodes.end(), children->begin(), children->end());
  return nodes;
}
// Setup Mode: the Bones a joint of Bone `id` reshapes (it, the parent and children joined
// to it, and their Mirror Bones partners), whose old joints must not attract the joint.
std::vector<core::Uuid> reshaped_by_joint(const core::Document& doc, const core::Uuid& id) {
  std::vector<core::Uuid> bones{id};
  if (const auto parent = doc.parent_of(id); parent && core::bone_of(doc, *parent)) bones.push_back(*parent);
  if (const auto* children = doc.children_of(id))
    for (const auto& child : *children)
      if (core::bone_of(doc, child)) bones.push_back(child);
  const auto own = bones.size();
  for (std::size_t index = 0; index < own; ++index)
    if (const auto partner = doc.rig_symmetry.partner_of(bones[index])) bones.push_back(*partner);
  return bones;
}
// Bone `id` sits on its parent Bone's tip (the chain the Length edit keeps connected).
bool connected_bone(const core::Document& doc, const core::Uuid& id) {
  const auto parent = doc.parent_of(id);
  const auto* above = parent ? core::bone_of(doc, *parent) : nullptr;
  const auto* transform = doc.transform_of(id);
  if (!above || !transform || !core::bone_of(doc, id)) return false;
  const double tolerance = 1e-6 * std::max(1.0, std::abs(above->length));
  return std::abs(transform->position.x - above->length) <= tolerance && std::abs(transform->position.y) <= tolerance;
}
// No Bone is joined at Bone `id`'s tip.
bool free_tip(const core::Document& doc, const core::Uuid& id) {
  const auto* children = doc.children_of(id);
  return !children || std::ranges::none_of(*children, [&](const core::Uuid& child) { return connected_bone(doc, child); });
}
// The End Target posing Bone `id` drags: its IK chain's, while the chain is on Target.
template <class Frame>
std::optional<core::Uuid> chain_target(const core::Document& doc, const Frame& frame, const core::Uuid& id) {
  std::optional<core::Uuid> found;
  for (const auto& chain : frame.rig_chains())
    if (chain.problem.empty() && !chain.direct && std::ranges::find(chain.bones, id) != chain.bones.end())
      for (const auto& state : frame.constraint_tags())
        if (state.tag == chain.tag && state.strength > 0.5)
          if (const auto* tag = doc.object_constraints.tag(chain.tag)) found = tag->ik.end_target;
  return found;
}
double handedness(const core::AffineTransform& m) { return m.a * m.d - m.b * m.c < 0 ? -1 : 1; }

// Tints a Character chain's parts: its Bones take `color` (drawn stronger when `emphasized`); a chain of
// other parts is a line through their pivots.
void tint_character_chain(const core::Document& doc, std::vector<std::pair<core::Uuid, renderer::BoneOverlay>>& bones,
                          renderer::CanvasOverlay& overlay, const core::CharacterChain& chain, std::uint32_t color,
                          bool emphasized) {
  renderer::CharacterChainOverlay line{{}, color, emphasized};
  for (const auto& part : chain.parts) {
    const auto bone = std::ranges::find_if(bones, [&](const auto& entry) { return entry.first == part; });
    if (bone != bones.end()) {
      bone->second.tint = line.color;
      bone->second.emphasized = line.emphasized;
    } else if (!core::bone_of(doc, part)) {
      if (const auto at = pivot_world(doc, part)) line.pivots.push_back(*at);
    }
  }
  if (!line.pivots.empty()) overlay.character_chains.push_back(std::move(line));
}

// The Retarget window's map (character_edit_state.hpp): each paired source chain and its target chain in the
// pair row's colour, the hovered and the armed row stronger (an unpaired row only then). False while the
// window shows no map.
bool add_retarget_chains(const core::Document& doc, std::vector<std::pair<core::Uuid, renderer::BoneOverlay>>& bones,
                         renderer::CanvasOverlay& overlay) {
  const auto& state = retarget_canvas_state();
  if (state.source.empty()) return false;
  const auto* source = doc.characters.find(state.source);
  const auto* target = doc.characters.find(state.target);
  if (!source || !target) return false;
  const auto* map = core::find_retarget_map(doc, state.source, state.target);
  for (std::size_t index = 0; index < source->chains.size(); ++index) {
    const auto& chain = source->chains[index];
    const bool strong = chain.id == state.hovered || chain.id == state.armed;
    const core::CharacterChain* paired = nullptr;
    if (map)
      if (const auto pair = std::ranges::find(map->pairs, chain.id, &core::RetargetChainPair::source_chain);
          pair != map->pairs.end())
        if (const auto found = std::ranges::find(target->chains, pair->target_chain, &core::CharacterChain::id);
            found != target->chains.end())
          paired = &*found;
    if (!paired && !strong) continue;
    tint_character_chain(doc, bones, overlay, chain, character_chain_color(index), strong);
    if (paired) tint_character_chain(doc, bones, overlay, *paired, character_chain_color(index), strong);
  }
  return true;
}

// The Character section's active chain (character_edit_state.hpp): its Bones take the chain's colour and are
// drawn stronger; a chain of other parts is a line through their pivots. Other chains stay as they are.
// While the Retarget window shows a map, the map's chains show instead, unless the Character section picks.
void add_character_chains(const core::Document& doc, std::vector<std::pair<core::Uuid, renderer::BoneOverlay>>& bones,
                          renderer::CanvasOverlay& overlay) {
  if (!character_edit_state().picking && add_retarget_chains(doc, bones, overlay)) return;
  const auto* shown = shown_character_definition(doc);
  if (!shown) return;
  const auto& active = character_edit_state().active_chain;
  for (std::size_t index = 0; index < shown->chains.size(); ++index)
    if (shown->chains[index].id == active)
      tint_character_chain(doc, bones, overlay, shown->chains[index], character_chain_color(index), true);
}
}  // namespace

ProductCanvas::RigOverlayItems ProductCanvas::rig_overlay_items() const {
  RigOverlayItems items;
  const auto& doc = editor_.session.displayed_document();
  const auto& chains = editor_.frame.rig_chains();
  const auto& selection = editor_.session.selection().ordered;
  const auto selected = [&](const core::Uuid& id) { return std::ranges::find(selection, id) != selection.end(); };
  for (const auto& group : doc.groups()) {
    if (!group.bone || !canvas_visible(doc, group.id)) continue;
    const auto world = doc.world_matrix(group.id);
    if (!world) continue;
    double lambda = 1;
    bool solved = false;
    for (const auto& chain : chains) {
      if (!chain.problem.empty() || chain.direct) continue;
      const auto at = std::ranges::find(chain.bones, group.id);
      if (at == chain.bones.end() || chain.stretches.size() != chain.bones.size()) continue;
      lambda = chain.stretches[std::size_t(at - chain.bones.begin())];
      solved = true;
    }
    const double length = group.bone->length * group.bone->stretch * lambda;
    items.bones.push_back({group.id, {core::transform_point(*world, {}), core::transform_point(*world, {length, 0}),
                                      selected(group.id), solved}});
  }
  // IK Chain targets of visible root Bones.
  for (const auto& stack : doc.object_constraints.all()) {
    if (!core::bone_of(doc, stack.owner) || !canvas_visible(doc, stack.owner)) continue;
    for (const auto& tag : stack.tags) {
      if (tag.kind != core::ObjectConstraintKind::ik_chain) continue;
      const auto& ik = tag.ik;
      if (!ik.end_target.empty())
        if (const auto at = pivot_world(doc, ik.end_target)) items.targets.push_back({ik.end_target, {*at, selected(ik.end_target), false}});
      if (!ik.bend_target.empty())
        if (const auto at = pivot_world(doc, ik.bend_target)) items.targets.push_back({ik.bend_target, {*at, selected(ik.bend_target), true}});
    }
  }
  for (const auto& chain : chains)
    if (chain.problem.empty() && !chain.direct) items.links.push_back({chain.tip, chain.target, chain.residual <= 0.5});
  // Constraint links from a selected owner (or a selected tag) to its targets, red while the tag cannot apply.
  const auto tags = editor_.constraints.selected_tags();
  for (const auto& state : editor_.frame.constraint_tags()) {
    if (!selected(state.owner) && std::ranges::find(tags, state.tag) == tags.end()) continue;
    for (const auto& target : state.targets)
      if (target.valid) items.links.push_back({state.pivot, target.pivot, state.problem.empty()});
  }
  return items;
}

void ProductCanvas::append_rig_overlay(renderer::CanvasOverlay& overlay) const {
  auto items = rig_overlay_items();
  add_character_chains(editor_.session.displayed_document(), items.bones, overlay);
  // A selected Rig Binding (or its artwork) colors the Bones it follows, each in its own
  // color; a selected Weighted binding also shows its weights.
  const auto& doc = editor_.session.displayed_document();
  std::vector<core::Uuid> bindings;
  for (const auto& id : editor_.session.selection().ordered) {
    if (const auto* bend = doc.find_bend(id); bend && bend->kind == core::DeformerKind::rig_binding) bindings.push_back(id);
    else if (const auto* children = doc.children_of(id))
      for (const auto& child : *children)
        if (const auto* bound = doc.find_bend(child); bound && bound->kind == core::DeformerKind::rig_binding)
          bindings.push_back(child);
  }
  for (const auto& id : bindings) {
    const auto* bend = doc.find_bend(id);
    const auto& selected = editor_.session.selection().ordered;
    if (bend->rig_binding.method == core::RigBindingMethod::weighted && std::ranges::find(selected, id) != selected.end()) {
      // While its weights are painted only the picked Bone's weight shows, as a rainbow.
      const auto target = paint_field_tool_active_ ? rig_weight_target() : std::nullopt;
      const auto active = target && target->binding == id ? std::optional{target->bone} : std::nullopt;
      for (auto& mesh : core::rig_weight_overlay(doc, editor_.frame.scene(), id, active, rig_weight_overlay_opacity()))
        overlay.rig_weights.push_back(std::move(mesh));
    }
    for (std::size_t index = 0; index < bend->rig_binding.route.size(); ++index)
      for (auto& [bone_id, bone] : items.bones)
        if (bone_id == bend->rig_binding.route[index].bone) bone.tint = core::rig_weight_bone_color(index);
  }
  const bool setup = editor_.drawing_layers.rig_setup_mode();
  const auto point = rig_drag_ ? rig_drag_->point : hovered_rig_point_;
  for (auto& [id, bone] : items.bones) {
    // Posing: a free tip turns into the orange triangle, any other rig point an orange dot.
    if (!setup && point && point->bone == id) {
      if (point->tip && free_tip(editor_.session.document(), id)) bone.tip_active = true;
      else overlay.rig_joints.push_back({point->tip ? bone.tip : bone.pivot, rig_drag_.has_value(), true});
    }
    overlay.bones.push_back(bone);
  }
  for (auto& [id, target] : items.targets) overlay.rig_targets.push_back(target);
  overlay.rig_links = std::move(items.links);
  // Mirror Bones: the mirror line of the selected Bone's rig, across the whole view.
  if (editor_.drawing_layers.rig_mirror_bones())
    if (const auto primary = editor_.session.selection().primary; primary && core::bone_of(editor_.session.document(), *primary))
      if (const auto line = editor_.drawing_layers.rig_mirror_line(*primary)) {
        const auto projection = current_projection();
        const auto a = projection.view_to_world({0, 0}), b = projection.view_to_world({double(width()), double(height())});
        const double reach = std::hypot(b.x - a.x, b.y - a.y) * 2;
        const double dx = line->second.x - line->first.x, dy = line->second.y - line->first.y, length = std::hypot(dx, dy);
        if (length > 0) {
          const core::Point unit{dx / length, dy / length}, c = line->first;
          overlay.rig_mirror_line = std::array{core::Point{c.x - unit.x * reach, c.y - unit.y * reach},
                                               core::Point{c.x + unit.x * reach, c.y + unit.y * reach}};
        }
      }
  append_rig_weight_mirror_overlay(overlay);
  // Setup Mode: joint handles, labelled for a template fitted to artwork (Stage 11d).
  if (!setup) return;
  const auto* guide = editor_.drawing_layers.rig_guide();
  for (const auto& joint : editor_.drawing_layers.rig_joints()) {
    const auto at = editor_.drawing_layers.rig_joint_world(joint);
    if (!at) continue;
    const RigPointId id{joint.bone, joint.tip};
    overlay.rig_joints.push_back({*at, rig_drag_ && rig_drag_->point == id, !rig_drag_ && hovered_rig_point_ == id});
    if (!guide) continue;
    for (const auto& label : guide->labels)
      if (label.joint == joint)
        overlay.labels.push_back({*at, {9, -9}, rig_labels_.image(QString::fromStdString(label.text), devicePixelRatioF())});
  }
}

std::optional<core::RigJoint> ProductCanvas::rig_joint_at(QPointF view) const {
  if (!editor_.drawing_layers.rig_setup_mode()) return std::nullopt;
  const auto projection = current_projection();
  const auto& selection = editor_.session.selection().ordered;
  // Where joints meet (branches on one base, a branch on a joined parent's base), the
  // selected Bone's joint wins, else the base of the Bone starting there: moving a
  // branch's root moves that Bone, not its parent. Bones joined on a tip share it.
  const auto rank = [&](const core::RigJoint& joint) {
    return (std::ranges::find(selection, joint.bone) != selection.end() ? 0 : 2) + (joint.tip ? 1 : 0);
  };
  std::optional<core::RigJoint> found;
  double best = 8;
  for (const auto& joint : editor_.drawing_layers.rig_joints())
    if (const auto at = editor_.drawing_layers.rig_joint_world(joint)) {
      const auto p = projection.world_to_view(*at);
      const double distance = std::hypot(p.x - view.x(), p.y - view.y());
      if (distance > 8) continue;
      const bool same_place = found && std::abs(distance - best) <= 1.5;
      if ((!same_place && distance < best) || (same_place && rank(joint) < rank(*found)) || !found) {
        best = distance;
        found = joint;
      }
    }
  return found;
}

std::optional<ProductCanvas::RigPoint> ProductCanvas::rig_point_at(QPointF view) const {
  if (editor_.drawing_layers.rig_setup_mode()) {
    const auto joint = rig_joint_at(view);
    const auto at = joint ? editor_.drawing_layers.rig_joint_world(*joint) : std::nullopt;
    return at ? std::optional{RigPoint{{joint->bone, joint->tip}, *at, *at}} : std::nullopt;
  }
  const auto& doc = editor_.session.document();
  const auto items = rig_overlay_items();
  const auto projection = current_projection();
  std::optional<RigPoint> found, grip;
  double best = std::numeric_limits<double>::infinity();
  for (auto it = items.bones.rbegin(); it != items.bones.rend(); ++it) {
    const auto& [id, bone] = *it;
    const auto a = projection.world_to_view(bone.pivot), b = projection.world_to_view(bone.tip);
    const double dx = b.x - a.x, dy = b.y - a.y, length = std::hypot(dx, dy);
    if (!(length > 0)) continue;
    // Short Bones keep most of their body for rotating.
    const double limit = length * 0.35, radius = std::min(8.0, limit);
    const bool free = free_tip(doc, id);
    const auto offer = [&](core::Point p, bool tip) {
      if (const double d = std::hypot(p.x - view.x(), p.y - view.y()); d <= radius && d < best) {
        best = d;
        found = RigPoint{{id, tip}, tip ? bone.tip : bone.pivot, bone.pivot, tip && free};
      }
    };
    offer(b, true);
    if (!connected_bone(doc, id)) offer(a, false);
    // A free tip also grips along the bone's end, the orange triangle.
    const double along = ((view.x() - a.x) * dx + (view.y() - a.y) * dy) / length;
    const double across = std::abs((view.y() - a.y) * dx - (view.x() - a.x) * dy) / length;
    if (free && !grip && length - along >= 0 && length - along <= std::min(renderer::kBoneTipGripFar, limit) && across <= 6)
      grip = RigPoint{{id, true}, bone.tip, bone.pivot, true};
  }
  return found ? found : grip;
}

bool ProductCanvas::update_rig_point_hover(std::optional<QPointF> view) {
  const auto hit = view && !rig_chain_pick_ && !canvas_part_picking() ? rig_point_at(*view) : std::nullopt;
  const auto next = hit ? std::optional{hit->joint} : std::nullopt;
  if (next != hovered_rig_point_) { hovered_rig_point_ = next; submit_scene(); }
  if (!hit) return false;
  if (!hit->free) { setCursor(system_cursor(Qt::SizeAllCursor)); return true; }
  // A free tip stretches along its Bone: a resize cursor along it, as on the transform handles.
  const auto projection = current_projection();
  const auto a = projection.world_to_view(hit->base), b = projection.world_to_view(hit->at);
  double degrees = std::atan2(b.y - a.y, b.x - a.x) * 180.0 / std::numbers::pi;
  if (degrees < 0.0) degrees += 180.0;
  constexpr Qt::CursorShape shapes[]{Qt::SizeHorCursor, Qt::SizeFDiagCursor, Qt::SizeVerCursor, Qt::SizeBDiagCursor};
  setCursor(system_cursor(shapes[std::lround(degrees / 45.0) % 4]));
  return true;
}

bool ProductCanvas::begin_rig_point_drag(const RigPoint& point, QPointF view) {
  if (snap_preferences_.enabled) snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
  RigDrag drag;
  drag.id = point.joint.bone;
  drag.point = point.joint;
  drag.press = view;
  // The Bone starting at a joint between Bones: the selected one of them, else the first.
  if (point.joint.tip && !point.free)
    if (const auto* children = editor_.session.document().children_of(point.joint.bone)) {
      const auto& selected = editor_.session.selection().ordered;
      for (const auto& child : *children)
        if (connected_bone(editor_.session.document(), child) &&
            (!drag.starts_here || std::ranges::find(selected, child) != selected.end()))
          drag.starts_here = child;
    }
  // Setup Mode: a joint moves (its Bone turns and sizes; mirrored across symmetric pairs).
  if (editor_.drawing_layers.rig_setup_mode()) {
    if (const auto result = editor_.drawing_layers.begin_rig_joint_move({point.joint.bone, point.joint.tip}); !result.ok) {
      status_changed_(QString::fromStdString(result.message));
      return true;
    }
    drag.joint = true;
    drag.tip = point.joint.tip;
    const auto world = current_projection().view_to_world({view.x(), view.y()});
    drag.offset = {point.at.x - world.x, point.at.y - world.y};
    // Setup Mode keeps the artwork in place, so a joint may snap to the artwork it carries,
    // but not to the Bones it reshapes.
    drag.snap_origin = point.at;
    drag.snap_excluded = reshaped_by_joint(editor_.session.document(), point.joint.bone);
    rig_drag_ = drag;
    grabMouse();
    submit_scene(); changed_();
    return true;
  }
  // Posing, as in Harmony, keeps every length: a joint turns the Bone ending there (FK)
  // and the Bones after it follow; the root's tip turns the root to follow the pointer
  // while its other limbs stay (a shrug); a free base moves its Bone (the root's: the whole
  // character) and a free tip stretches.
  const auto& doc = editor_.session.displayed_document();
  const auto world = current_projection().view_to_world({view.x(), view.y()});
  const bool joint = point.joint.tip && !point.free;
  const auto above = doc.parent_of(drag.id);
  const bool root = !(above && core::bone_of(doc, *above));
  // A joint of Bones an IK chain poses drags the chain's End Target instead.
  const auto target = joint ? chain_target(doc, editor_.frame, drag.id) : std::nullopt;
  std::vector<core::Uuid> selection{drag.id};
  const char* label = "Rotate Bone";
  if (joint && root && !target) {
    drag.root_follow = true;
    drag.offset = {point.at.x - world.x, point.at.y - world.y};
    drag.snap_origin = point.at;
    drag.snap_excluded = carried_by(doc, drag.id);
    if (const auto* children = editor_.session.document().children_of(drag.id))
      for (const auto& child : *children) {
        selection.push_back(child);
        if (drag.limb.text().empty() && connected_bone(editor_.session.document(), child)) drag.limb = child;
      }
    label = "Move Limb";
  } else if (target || !point.joint.tip) {
    const auto moved = target ? *target : drag.id;
    const auto parent = parent_space(doc, moved);
    const auto inverse = parent ? core::inverse(*parent) : std::nullopt;
    const auto pivot = pivot_world(doc, moved);
    if (!inverse || !pivot) return false;
    drag.id = moved;
    drag.parent_inverse = *inverse;
    drag.offset = {pivot->x - world.x, pivot->y - world.y};
    drag.snap_origin = *pivot;
    drag.snap_excluded = carried_by(doc, moved);
    selection = {moved};
    label = target ? "Move Target" : "Move Bone";
  } else if (point.free) {
    const auto bone_world = doc.world_matrix(drag.id);
    const auto inverse = bone_world ? core::inverse(*bone_world) : std::nullopt;
    const auto* bone = core::bone_of(doc, drag.id);
    if (!inverse || !bone || !(bone->stretch > 0)) return false;
    // The tip follows the pointer along the Bone; the ratio holds in any bone-space scale.
    const double shown = core::transform_point(*inverse, point.at).x;
    drag.stretch = true;
    drag.parent_inverse = *inverse;
    drag.offset = {shown - core::transform_point(*inverse, world).x, 0};
    drag.unit = shown > 0 ? shown / bone->stretch : bone->length;
    label = "Stretch Bone";
  } else {
    // The Bone ending at the joint aims its tip at the pointer; the Bones after it follow.
    const auto parent = parent_space(doc, drag.id);
    const auto* transform = doc.transform_of(drag.id);
    if (!parent || !transform) return false;
    drag.pivot = point.base;
    drag.rotation = transform->rotation;
    drag.mirror = handedness(*parent);
    drag.rotate = true;
    drag.angle = std::atan2(world.y - point.base.y, world.x - point.base.x);
  }
  if (!editor_.session.set_selection(selection, drag.id).ok) return false;
  if (const auto result = editor_.session.begin_transaction(label); !result.ok) {
    status_changed_(QString::fromStdString(result.message));
    return true;
  }
  rig_drag_ = drag;
  grabMouse();
  submit_scene(); changed_();
  return true;
}

std::optional<core::Uuid> ProductCanvas::bone_at(QPointF view) const {
  const auto items = rig_overlay_items();
  const auto projection = current_projection();
  const core::Point mouse{view.x(), view.y()};
  for (auto it = items.bones.rbegin(); it != items.bones.rend(); ++it)
    if (segment_distance(mouse, projection.world_to_view(it->second.pivot), projection.world_to_view(it->second.tip)) <= 6)
      return it->first;
  // Carried artwork picks the Bone that carries it.
  const auto& doc = editor_.session.document();
  for (auto node = object_reference_at_global(mapToGlobal(view.toPoint())); node; node = doc.parent_of(*node))
    if (core::bone_of(doc, *node)) return node;
  return std::nullopt;
}

bool ProductCanvas::handle_character_pick(QPointF view) {
  const auto& doc = editor_.session.document();
  if (!retarget_canvas_state().armed.empty()) {
    status_changed_(pick_retarget_part(doc, {bone_at(view), object_reference_at_global(mapToGlobal(view.toPoint()))}));
    submit_scene();
    changed_();
    return true;
  }
  auto part = character_part_for(doc, bone_at(view));
  if (!part) part = character_part_for(doc, object_reference_at_global(mapToGlobal(view.toPoint())));
  if (!part) {
    status_changed_(QStringLiteral("Click a part of the character · Escape ends picking"));
    return false;
  }
  status_changed_(pick_character_part(editor_, *part));
  submit_scene();
  changed_();
  return true;
}

void ProductCanvas::activate_rig_chain_pick() {
  activate_move_tool();
  std::vector<core::Uuid> picked;
  const auto& selected = editor_.session.selection().ordered;
  if (selected.size() == 1 && core::bone_of(editor_.session.document(), selected.front())) picked = selected;
  rig_chain_pick_ = std::move(picked);
  setCursor(system_cursor(Qt::CrossCursor));
  setFocus(Qt::ShortcutFocusReason);
  status_changed_(rig_chain_pick_->empty()
      ? QStringLiteral("Add IK · click the root Bone, then the end Bone below it · Escape cancels")
      : QStringLiteral("Add IK · click the end Bone below the selected Bone, or a Bone above it · Escape cancels"));
  update_overlays();
}

bool ProductCanvas::handle_rig_chain_pick(QPointF view) {
  const auto bone = bone_at(view);
  if (!bone) { status_changed_(QStringLiteral("Add IK · click a Bone (or artwork it carries) · Escape cancels")); return false; }
  auto& picked = *rig_chain_pick_;
  if (picked.empty() || picked.front() == *bone) {
    picked = {*bone};
    (void)editor_.session.set_selection(*bone);
    status_changed_(QStringLiteral("Add IK · now click the end Bone below it, or a Bone above it · Escape cancels"));
    submit_scene(); changed_();
    return true;
  }
  const auto pair = core::rig_chain_pair(editor_.session.document(), picked.front(), *bone);
  if (!pair) {
    status_changed_(QStringLiteral("Add IK · pick two Bones of one parent-to-child line of Bones"));
    return false;
  }
  const auto result = editor_.drawing_layers.add_rig_chain(pair->first, pair->second);
  if (!result.ok) { status_changed_(QString::fromStdString(result.message)); return false; }
  rig_chain_pick_.reset();
  unsetCursor();
  status_changed_(QStringLiteral("IK added · drag the End Target or a chain Bone to pose"));
  submit_scene(); changed_();
  return true;
}

double ProductCanvas::snap_distance() const {
  // Ten logical pixels, in world units.
  const auto projection = current_projection();
  const auto a = projection.view_to_world({0, 0}), b = projection.view_to_world({10, 0});
  return std::hypot(b.x - a.x, b.y - a.y);
}

core::Point ProductCanvas::snap_rig_point(core::Point target, std::optional<core::Point> origin,
                                          const std::vector<core::Uuid>& excluded, bool angles) {
  const bool orthogonal = QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier) &&
                          (!snap_preferences_.enabled || snap_preferences_.orthogonal);
  if (origin && orthogonal) {
    // As the Move tool constrains: the offset from `origin` keeps only its larger axis, so
    // the point stays under the pointer along that axis.
    const auto delta = core::orthogonal_delta_in_local_axes({target.x - origin->x, target.y - origin->y}, {});
    core::SnapResult constrained;
    constrained.target_class = core::SnapClass::orthogonal_constraint;
    constrained.input_world = *origin;
    constrained.snapped_world = {origin->x + delta.x, origin->y + delta.y};
    constrained.overlays.push_back({core::SnapOverlayPrimitive::Kind::line, *origin, constrained.snapped_world, "ORT"});
    active_snap_ = constrained;
    return constrained.snapped_world;
  }
  // Otherwise the same preferences as the Pen's anchors (update_pen_snap).
  const auto projection = current_projection();
  core::SnapQuery query;
  query.moving_world = target;
  query.world_to_view_scale = projection.scale;
  query.toolkit_scale = devicePixelRatioF();
  query.grid_size = snap_preferences_.grid_size;
  query.excluded_sources = excluded;
  query.enabled_classes = snap_preferences_.enabled ? core::enabled_snap_classes(snap_preferences_) : 0;
  if (origin && angles && snap_preferences_.enabled && snap_preferences_.angles) {
    query.gesture_origin_world = origin;
    query.angle_constraint = core::AngleConstraint::configured;
    query.angle_increment_degrees = snap_preferences_.angle_increment_degrees;
    query.enabled_classes = 0;
  }
  const bool active = query.enabled_classes != 0 || query.angle_constraint != core::AngleConstraint::none;
  active_snap_ = active ? perspective_snap(query) : std::nullopt;
  return active_snap_ ? active_snap_->snapped_world : target;
}

void ProductCanvas::arm_bone_draw(core::CreationMode mode) {
  // The drag belongs to the Move tool's canvas, whatever tool was active.
  if (!move_tool_active()) activate_move_tool();
  bone_draw_mode_ = mode;
  setCursor(system_cursor(Qt::CrossCursor));
  status_changed_(QStringLiteral("Drag on the canvas to draw the Bone from its base to its tip · Shift keeps it horizontal or vertical · Esc cancels"));
  setFocus(Qt::ShortcutFocusReason);
}

bool ProductCanvas::begin_armed_bone_draw(QPointF view) {
  if (!bone_draw_mode_) return false;
  const auto mode = *bone_draw_mode_;
  bone_draw_mode_.reset();
  unsetCursor();
  // Another tool taken since cancels the drawing.
  if (!move_tool_active()) return false;
  if (snap_preferences_.enabled) snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
  // The base snaps like any placed point; the tip snaps while dragging (update_rig_drag).
  const auto world = snap_rig_point(current_projection().view_to_world({view.x(), view.y()}), std::nullopt, {}, false);
  // Drawing Bones is rigging: Setup Mode places them in the rest pose.
  auto result = editor_.drawing_layers.set_rig_setup_mode(true);
  if (result.ok) result = editor_.drawing_layers.begin_bone_draw(mode, world, snap_distance());
  const auto drawn = editor_.session.selection().primary;
  if (!result.ok || !drawn) {
    active_snap_.reset();
    status_changed_(QString::fromStdString(result.message));
    submit_scene(); changed_();
    return true;
  }
  RigDrag drag;
  drag.id = *drawn;
  drag.extrude = drag.extruding = true;
  drag.press = view;
  rig_drag_ = drag;
  grabMouse();
  submit_scene(); changed_();
  return true;
}

bool ProductCanvas::begin_rig_drag(QPointF view, Qt::KeyboardModifiers modifiers) {
  // Shift held from the press constrains a dragged joint (snap_rig_point); a Shift-click
  // on anything else keeps its selection meaning.
  const bool shift = modifiers.testFlag(Qt::ShiftModifier);
  modifiers.setFlag(Qt::ShiftModifier, false);
  if (modifiers != Qt::NoModifier && modifiers != Qt::AltModifier) return false;
  if (shift && !rig_point_at(view)) return false;
  if (!shift && modifiers == Qt::NoModifier && begin_null_control_drag(view)) return true;
  // Alt on a joint extrudes a child Bone from it, before the selection's own handles
  // (which would Alt-copy the selection) claim the press: from a tip, or from the base
  // of a Bone joined to its parent's tip, a child of the Bone ending there; from a free
  // base (a root's), a branch of that Bone from its base.
  if (modifiers == Qt::AltModifier)
    if (const auto point = rig_point_at(view)) {
      const auto& doc = editor_.session.document();
      auto parent = point->joint.bone;
      bool at_base = false;
      if (!point->joint.tip) {
        // A base on its parent Bone's tip or base belongs to that parent's joint.
        const auto above = doc.parent_of(parent);
        const auto* transform = doc.transform_of(parent);
        const bool on_parent_base = above && core::bone_of(doc, *above) && transform &&
                                    std::hypot(transform->position.x, transform->position.y) < 1e-6;
        if (connected_bone(doc, parent) && above) parent = *above;
        else if (on_parent_base) parent = *above, at_base = true;
        else at_base = true;
      }
      if (!editor_.session.set_selection(parent).ok) return false;
      if (snap_preferences_.enabled) snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
      RigDrag drag;
      drag.id = parent;
      drag.extrude = true;
      drag.extrude_base = at_base;
      drag.press = view;
      rig_drag_ = drag;
      grabMouse();
      submit_scene(); changed_();
      return true;
    }
  // The selection's own handles win over the Bones beneath them, except the move
  // handle: it sits on a rig point, which wins.
  const auto handle = hit_transform_handle(view);
  if (handle && !(*handle == TransformHandle::pivot && origin_circle())) return false;
  if (const auto point = modifiers == Qt::NoModifier ? rig_point_at(view) : std::nullopt)
    return begin_rig_point_drag(*point, view);
  if (handle) return false;
  const auto items = rig_overlay_items();
  const auto projection = current_projection();
  const core::Point mouse{view.x(), view.y()};
  std::optional<core::Uuid> target, bone;
  for (auto it = items.targets.rbegin(); it != items.targets.rend() && !target; ++it) {
    const auto p = projection.world_to_view(it->second.at);
    if (std::hypot(p.x - mouse.x, p.y - mouse.y) <= 9) target = it->first;
  }
  for (auto it = items.bones.rbegin(); it != items.bones.rend() && !target && !bone; ++it)
    if (segment_distance(mouse, projection.world_to_view(it->second.pivot), projection.world_to_view(it->second.tip)) <= 6)
      bone = it->first;
  if (modifiers == Qt::AltModifier) {
    // Alt-drag on a Bone's body copies its chain (the Bone and everything below it) and
    // moves the copy, like any Alt-drag copy; Alt on a joint (above) grows a Bone instead.
    if (!bone || !editor_.session.set_selection(*bone).ok) return false;
    submit_scene(); changed_();
    return begin_selection_move(view, modifiers, false);
  }
  if (!target && !bone) return false;
  const auto& doc = editor_.session.displayed_document();
  const auto world = projection.view_to_world({view.x(), view.y()});
  RigDrag drag;
  // Posing an IK-driven bone drags its chain's End Target so the tip follows.
  if (bone)
    if (const auto end = chain_target(doc, editor_.frame, *bone)) { target = end; bone.reset(); }
  const auto id = target ? *target : *bone;
  const auto parent = parent_space(doc, id);
  const auto inverse = parent ? core::inverse(*parent) : std::nullopt;
  const auto* transform = doc.transform_of(id);
  const auto pivot = pivot_world(doc, id);
  if (!inverse || !transform || !pivot) return false;
  drag.id = id;
  drag.parent_inverse = *inverse;
  if (target) {
    drag.offset = {pivot->x - world.x, pivot->y - world.y};
    drag.snap_origin = *pivot;
    drag.snap_excluded = carried_by(doc, id);
    if (snap_preferences_.enabled) snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
  } else {
    drag.rotate = true;
    drag.pivot = *pivot;
    drag.angle = std::atan2(world.y - pivot->y, world.x - pivot->x);
    drag.rotation = transform->rotation;
    drag.mirror = parent->a * parent->d - parent->b * parent->c < 0 ? -1 : 1;
  }
  if (!editor_.session.set_selection(id).ok) return false;
  if (const auto result = editor_.session.begin_transaction(target ? "Move Target" : "Rotate Bone"); !result.ok) {
    status_changed_(QString::fromStdString(result.message));
    return true;
  }
  rig_drag_ = drag;
  grabMouse();
  submit_scene(); changed_();
  return true;
}

void ProductCanvas::update_rig_drag(QPointF view) {
  if (!rig_drag_) return;
  const auto world = current_projection().view_to_world({view.x(), view.y()});
  core::ActionResult result;
  // The grabbed point under the pointer, snapped (snap_rig_point).
  const auto grabbed = [&] {
    return snap_rig_point({world.x + rig_drag_->offset.x, world.y + rig_drag_->offset.y},
                          rig_drag_->snap_origin, rig_drag_->snap_excluded, false);
  };
  if (rig_drag_->joint) {
    result = editor_.drawing_layers.update_rig_joint_move(grabbed());
  } else if (rig_drag_->root_follow) {
    result = editor_.drawing_layers.stream_rig_root_follow(rig_drag_->id, grabbed());
  } else if (rig_drag_->stretch) {
    const double along = core::transform_point(rig_drag_->parent_inverse, world).x + rig_drag_->offset.x;
    const auto* spec = core::bone_number("bone.stretch");
    result = editor_.properties.stream_properties({{std::string(spec->id),
        std::clamp(along / rig_drag_->unit, spec->minimum, spec->maximum)}});
  } else if (rig_drag_->extrude) {
    if (!rig_drag_->extruding) {
      if ((view - rig_drag_->press).manhattanLength() < 4) return;
      // Drawing Bones is rigging: Setup Mode places them in the rest pose.
      result = editor_.drawing_layers.set_rig_setup_mode(true);
      if (result.ok) result = editor_.drawing_layers.begin_bone_extrude(rig_drag_->id, rig_drag_->extrude_base);
      rig_drag_->extruding = result.ok;
    }
    if (rig_drag_->extruding) {
      // The new Bone's tip turns around its base: Shift keeps the Bone horizontal or vertical.
      const auto drawn = editor_.session.selection().primary;
      const auto base = drawn ? pivot_world(editor_.session.displayed_document(), *drawn) : std::nullopt;
      result = editor_.drawing_layers.update_bone_extrude(snap_rig_point(world, base, {}, true), snap_distance());
    }
  } else if (rig_drag_->control) {
    const auto local = core::transform_point(rig_drag_->parent_inverse, world);
    const auto values = core::null_control_values_at(*rig_drag_->control, rig_drag_->pivot,
        {local.x + rig_drag_->offset.x, local.y + rig_drag_->offset.y});
    std::vector<core::PropertyEdit> edits{{std::string(core::kNullControlX), values[0]}};
    if (rig_drag_->control->shape == core::NullShape::region)
      edits.push_back({std::string(core::kNullControlY), values[1]});
    result = editor_.properties.stream_properties(edits);
  } else if (rig_drag_->rotate) {
    // Unwrap so a full turn keeps accumulating instead of jumping at +-180.
    const double angle = std::atan2(world.y - rig_drag_->pivot.y, world.x - rig_drag_->pivot.x);
    rig_drag_->turn += std::remainder(angle - rig_drag_->angle, 2 * std::numbers::pi);
    rig_drag_->angle = angle;
    result = editor_.properties.stream_properties({{std::string(core::kTransformRotation),
        rig_drag_->rotation + rig_drag_->mirror * rig_drag_->turn * 180 / std::numbers::pi}});
  } else {
    const auto local = core::transform_point(rig_drag_->parent_inverse, grabbed());
    result = editor_.properties.stream_properties({{std::string(core::kTransformPositionX), local.x},
                                        {std::string(core::kTransformPositionY), local.y}});
  }
  if (!result.ok) status_changed_(QString::fromStdString(result.message));
  submit_scene(); changed_();
}

void ProductCanvas::finish_rig_drag(bool commit) {
  rig_drag_updates_.discard();
  rig_drag_updates_.begin_gesture();
  if (!rig_drag_) return;
  // Selection at release belongs to the gesture. Changing it after commit adds a
  // separate "Select Objects" entry, so Undo appears not to undo the moved joint.
  if (commit && editor_.session.transaction_active()) {
    if (rig_drag_->root_follow && !rig_drag_->limb.text().empty())
      (void)editor_.session.set_selection(rig_drag_->limb);
    if (rig_drag_->starts_here && (rig_drag_->joint || !rig_drag_->moved))
      (void)editor_.session.set_selection(*rig_drag_->starts_here);
  }
  // An Alt-click that never moved added nothing and opened no transaction.
  if (!rig_drag_->extrude || rig_drag_->extruding) {
    const auto result = commit ? editor_.session.commit_transaction() : editor_.session.cancel_transaction();
    if (!result.ok) status_changed_(QString::fromStdString(result.message));
  }
  rig_drag_.reset();
  active_snap_.reset();
  releaseMouse();
  submit_scene(); changed_();
}
}  // namespace vecto::ui::windows
