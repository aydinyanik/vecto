#include "automation_physics_solvers.hpp"

#include "vecto/core/action_result.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/generated_selection_outputs.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/rope.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

// API-041 (docs/slices/API-041-granular-liquid-rope.md): Rope and FLIP Fluid/Granular tags through the desktop's
// PhysicsCommands: Physics › Add Rope / Add FLIP Fluid / Add Granular, the Rope inspector (settings, Use Current
// Stroke Thickness, Create Endpoint Pin Set, World pin sets, body attachments and their offsets) and the tags'
// removal. FLIP Fluid/Granular settings are API-004 properties (`fluid.*`) of the owner and are not repeated here.
namespace vecto::core::physics_solvers {
namespace {
using Kind = PhysicsEditKind;
constexpr std::array<std::string_view, 3> kSides{"both", "before", "after"};
constexpr std::array<std::string_view, 2> kRopeFlags{"rope.enabled", "rope.self_collision"};

LifecycleRefusal refuse(std::string code, std::string message) { return {std::move(code), std::move(message)}; }
bool locked(const Document& document, const Uuid& id) {
  return document.effective_lock(id, LockScope::full_branch) || document.effective_lock(id, LockScope::transform);
}
std::optional<std::string> text_of(const std::optional<Uuid>& id) {
  return id ? std::optional<std::string>(std::string(id->text())) : std::nullopt;
}
const PointSelectionTag* point_set(const Document& document, const std::optional<Uuid>& owner, std::string_view id) {
  const auto* path = owner ? document.find_path(*owner) : nullptr;
  if (!path) return nullptr;
  const auto found = std::ranges::find_if(path->point_selection_tags, [&](const auto& tag) { return tag.id.text() == id; });
  return found == path->point_selection_tags.end() ? nullptr : &*found;
}
// The attachment panel's "target null": a childless Group below the target body.
bool target_null(const Document& document, const Uuid& body, const Uuid& id) {
  const auto* group = document.find_group(id);
  if (!group || !group->children.empty()) return false;
  auto parent = group->parent;
  while (parent && *parent != body) parent = document.parent_of(*parent);
  return parent.has_value();
}
// A World pin set the Rope inspector's picker accepts: a Point Selection tag of the rope Curve, or an enabled
// generated selection of a Point Loom.
bool valid_pin(const Document& document, const Uuid& owner, const std::string& key) {
  if (key.starts_with("points/")) return point_set(document, owner, std::string_view(key).substr(7)) != nullptr;
  const auto* loom = document.find_generate_modifier(owner);
  return key.starts_with("generated/") && loom && loom->kind == GenerateModifierKind::point_loom &&
         generated_selection_enabled(*loom, key);
}

PhysicsRopeView rope_view(const RopeIntent& rope) {
  PhysicsRopeView view;
  view.id = rope.id.text();
  view.owner = rope.owner.text();
  view.enabled = rope.enabled;
  view.self_collision = rope.self_collision;
  for (const auto& number : kRopeNumbers) view.numbers.emplace_back(number.id, rope.*number.member);
  for (const auto& tag : rope.pin_tags) view.pins.push_back("points/" + std::string(tag.text()));
  for (const auto& key : rope.pin_outputs) view.pins.push_back(key);
  for (const auto& a : rope.attachments) {
    PhysicsRopeAttachmentView item;
    item.id = a.id.text();
    item.source_tag = a.source_tag.text();
    item.body = a.target.owner ? std::string(a.target.owner->text()) : std::string{};
    item.location_tag = text_of(a.target.tag);
    item.location_null = text_of(a.target.location);
    item.offset = a.target.offset;
    item.each_member = a.each_member;
    item.captured_side = std::ranges::any_of(a.members, [](const auto& m) { return m.segment.has_value(); });
    item.members = a.members.size();
    view.attachments.push_back(std::move(item));
  }
  view.settings_link = text_of(rope.settings_link);
  return view;
}
PhysicsFluidView fluid_view(const FluidIntent& fluid) {
  PhysicsFluidView view;
  view.id = fluid.id.text();
  view.owner = fluid.owner.text();
  view.material = fluid_material_name(fluid.material);
  view.display = fluid_display_name(fluid.display);
  view.enabled = fluid.enabled;
  view.record_data = fluid.record_data;
  view.source = text_of(fluid.source);
#define VECTO_FLUID_NUMBER(M, L, LOW, HIGH, D) view.numbers.emplace_back("fluid." #M, fluid.M);
#include "vecto/core/fluid_numbers.inc"
#undef VECTO_FLUID_NUMBER
  return view;
}
}  // namespace

bool solver_kind(PhysicsEditKind kind) noexcept {
  switch (kind) {
    case Kind::add_ropes: case Kind::remove_ropes: case Kind::rope_values: case Kind::rope_stroke_thickness:
    case Kind::rope_endpoint_pins: case Kind::rope_pins: case Kind::rope_attach: case Kind::rope_detach:
    case Kind::rope_offset: case Kind::add_fluids: case Kind::remove_fluids:
      return true;
    default: return false;
  }
}

void describe(const Document& document, const std::function<bool(const Uuid&)>& listed, const std::function<bool()>& room,
              PhysicsDescribeResult& result) {
  for (const auto& rope : document.physics.ropes())
    if (listed(rope.owner) && room()) result.ropes.push_back(rope_view(rope));
  for (const auto& fluid : document.physics.fluids())
    if (listed(fluid.owner) && room()) result.fluids.push_back(fluid_view(fluid));
}

std::optional<LifecycleRefusal> plan(EditorCore& editor, const PhysicsEditRequest& request, const std::vector<Uuid>& ids,
                                     std::vector<PropertyTargetRefusal>& refused, std::vector<Step>& steps) {
  const auto& document = editor.session_.document;
  auto& physics = editor.physics;
  const auto kind = request.kind;
  const auto per = [&](const Uuid& id, const char* code) { refused.push_back({std::string(id.text()), {}, code}); };
  const auto bad = [&](const std::string& name, const char* code) { refused.push_back({{}, name, code}); };
  const bool single = kind == Kind::rope_pins || kind == Kind::rope_attach || kind == Kind::rope_detach ||
                      kind == Kind::rope_offset;
  if (single && request.targets.size() != 1) return refuse("limit_exceeded", "Name exactly one Rope");
  if (kind == Kind::rope_values && request.values.empty()) return refuse("limit_exceeded", "Name 1 to 32 values");
  std::optional<FluidMaterial> material;
  if (kind == Kind::add_fluids && !(material = parse_fluid_material(request.material)))
    return refuse("invalid_request", "material is liquid or granular");

  for (const auto& id : ids) {
    const auto* rope = document.physics.rope(id);
    switch (kind) {
      case Kind::add_ropes: {
        RopeIntent candidate;
        candidate.owner = id;
        if (locked(document, id)) per(id, "locked");
        else if (!document.physics.rope(id) && !rope_eligibility(document, candidate).empty()) per(id, "not_eligible");
        break;
      }
      case Kind::add_fluids: {
        const auto* fluid = document.physics.fluid(id);
        if (locked(document, id)) per(id, "locked");
        else if (!document.physics.fluid_owner_kind(id) || document.physics.rigid_body(id) || rope ||
                 (fluid && fluid->material != *material))
          per(id, "not_eligible");
        break;
      }
      case Kind::remove_fluids:
        if (!document.physics.fluid(id)) per(id, "not_fluid");
        else if (locked(document, id)) per(id, "locked");
        break;
      default:  // every Rope edit
        if (!rope) per(id, "not_rope");
        else if (locked(document, id)) per(id, "locked");
        break;
    }
  }
  if (!refused.empty()) return std::nullopt;
  const auto edit_ropes = [&](std::function<void(RopeIntent&)> edit) {
    steps.push_back([&physics, edit = std::move(edit)] { return physics.edit_ropes(edit); });
  };

  switch (kind) {
    case Kind::add_ropes: steps.push_back([&physics] { return physics.add_ropes(); }); break;
    case Kind::remove_ropes: steps.push_back([&physics] { return physics.remove_ropes(); }); break;
    case Kind::add_fluids:
      steps.push_back([&physics, granular = *material == FluidMaterial::granular] {
        return granular ? physics.add_granular() : physics.add_fluids();
      });
      break;
    case Kind::remove_fluids: steps.push_back([&physics] { return physics.remove_fluids(); }); break;
    case Kind::rope_endpoint_pins: steps.push_back([&physics] { return physics.create_rope_endpoint_pins(); }); break;
    case Kind::rope_stroke_thickness: {
      // Use Current Stroke Thickness: an object without one constant stroke width refuses natively.
      auto& session = editor.session_;
      edit_ropes([&session](RopeIntent& r) { r.diameter = rope_stroke_diameter(session.document, r.owner).value_or(-1.); });
      break;
    }
    case Kind::rope_values:
      for (const auto& [name, value] : request.values) {
        const auto* number = std::get_if<double>(&value);
        const auto* flag = std::get_if<bool>(&value);
        if (const auto index = std::ranges::find(kRopeFlags, std::string_view(name)); index != kRopeFlags.end()) {
          if (!flag) { bad(name, "invalid_value"); continue; }
          const bool enabled = index == kRopeFlags.begin();
          edit_ropes([enabled, v = *flag](RopeIntent& r) { (enabled ? r.enabled : r.self_collision) = v; });
        } else if (const auto found = std::ranges::find(kRopeNumbers, std::string_view(name), &RopeNumber::id);
                   found != kRopeNumbers.end()) {
          if (!number || !std::isfinite(*number) || *number < found->low || *number > found->high) {
            bad(name, "invalid_value");
            continue;
          }
          if (name == kRopeStretchiness)  // animatable: the inspector edits it as a property (keying rule)
            steps.push_back([&editor, v = *number] {
              return editor.properties.set_properties({{std::string(kRopeStretchiness), v}}, "Rope Attributes");
            });
          else edit_ropes([member = found->member, v = *number](RopeIntent& r) { r.*member = v; });
        } else bad(name, "unknown_property");
      }
      break;
    case Kind::rope_pins: {
      const auto& owner = ids.front();
      std::vector<Uuid> tags;
      std::vector<std::string> outputs;
      for (const auto& key : request.items) {
        const bool repeated = std::ranges::count(request.items, key) > 1;
        if (repeated || !valid_pin(document, owner, key)) { bad(key, repeated ? "duplicate" : "invalid_value"); continue; }
        if (key.starts_with("points/")) tags.push_back(point_set(document, owner, std::string_view(key).substr(7))->id);
        else outputs.push_back(key);
      }
      edit_ropes([tags, outputs](RopeIntent& r) { r.pin_tags = tags; r.pin_outputs = outputs; });
      break;
    }
    case Kind::rope_attach: {
      const auto& owner = ids.front();
      const auto* source = point_set(document, owner, request.source);
      if (!source) bad("source", "invalid_value");
      std::optional<Uuid> body;
      for (const auto& candidate : document.visible_order())
        if (candidate.text() == request.body) body = candidate;
      if (!body || !document.physics.rigid_body(*body)) bad("body", "not_body");
      const auto side = std::ranges::find(kSides, std::string_view(request.side));
      if (side == kSides.end()) bad("side", "invalid_value");
      if (!refused.empty()) break;
      AttachmentReference target;
      target.owner = body;
      if (!request.location.empty()) {
        const auto* tag = point_set(document, body, request.location);
        std::optional<Uuid> null;
        for (const auto& candidate : document.visible_order())
          if (candidate.text() == request.location && target_null(document, *body, candidate)) null = candidate;
        if (tag) target.tag = tag->id;
        else if (null) target.location = null;
        else { bad("location", "invalid_value"); break; }
      }
      steps.push_back([&physics, tag = source->id, target, each = request.flag,
                       side = static_cast<RopeAttachmentSide>(side - kSides.begin())] {
        return physics.attach_rope(tag, target, side, each);
      });
      break;
    }
    case Kind::rope_detach: {
      const auto* rope = document.physics.rope(ids.front());
      std::vector<Uuid> removed;
      for (const auto& id : request.items) {
        const auto found = std::ranges::find_if(rope->attachments, [&](const auto& a) { return a.id.text() == id; });
        if (found == rope->attachments.end()) bad(id, "not_found");
        else if (std::ranges::find(removed, found->id) != removed.end()) bad(id, "duplicate");
        else removed.push_back(found->id);
      }
      if (request.items.empty()) return refuse("limit_exceeded", "Name 1 to 64 attachments");
      edit_ropes([removed](RopeIntent& r) {
        std::erase_if(r.attachments, [&](const auto& a) { return std::ranges::find(removed, a.id) != removed.end(); });
      });
      break;
    }
    case Kind::rope_offset: {
      const auto* rope = document.physics.rope(ids.front());
      const auto found = std::ranges::find_if(rope->attachments, [&](const auto& a) { return a.id.text() == request.attachment; });
      if (found == rope->attachments.end()) { bad(request.attachment, "not_found"); break; }
      const auto finite = [](double v) { return std::isfinite(v) && std::abs(v) <= 1e6; };
      if (!finite(request.offset.x) || !finite(request.offset.y)) { bad("offset", "invalid_value"); break; }
      edit_ropes([id = found->id, offset = request.offset](RopeIntent& r) {
        for (auto& a : r.attachments)
          if (a.id == id) a.target.offset = offset;
      });
      break;
    }
    default: break;
  }
  return std::nullopt;
}
}  // namespace vecto::core::physics_solvers
