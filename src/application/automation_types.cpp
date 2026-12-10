#include "vecto/core/automation_types.hpp"

#include "vecto/core/automation_commands.hpp"
#include "vecto/core/automation_dimensions.hpp"
#include "vecto/core/automation_media.hpp"
#include "vecto/core/automation_particles.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/editor.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/layer_3d_family.hpp"
#include "vecto/core/particles_3d.hpp"
#include "vecto/core/property_definitions.hpp"

#include <algorithm>
#include <array>
#include <optional>

// Python SDK-1: precise node type tokens and the per-type property catalog, both read-only.
namespace vecto::core {
namespace {
// Family of a `modifier.generate.*` token: the generator catalog's entries are generators, the Generate menu's are
// modifiers (docs/plans/vecto-python-sdk.md class tree).
std::string generate_family(std::string_view token) {
  const auto generators = AutomationCommands::generator_catalog();
  return std::ranges::any_of(generators, [&](const auto& entry) { return entry.id == token; }) ? "generator"
                                                                                                 : "modifier";
}

AutomationNodeType group_type(const Document& document, const Uuid& id, const GroupIntent& group) {
  if (group.particles_3d)
    if (const auto* info = particle_3d_role_info(group.particles_3d->role))
      return {"particles." + std::string(info->id), "particles"};
  if (group.layout) return {"layout", "generator"};
  // API-043: FX layers, Selection Objects and Live Dimensions are Groups with their own creation kinds.
  if (group.filter_layer) return {"fx_layer", "group"};
  if (group.selection_object) return {"selection_object", "group"};
  if (group.dimension) return {"dimension", "group"};
  if (group.pattern) return {"pattern", "group"};
  if (group.live_paint) return {"live_paint", "group"};
  if (group.bone) return {"bone", "rig"};
  if (group.drawing_sheet) return {"drawing_layer", "media"};
  if (group.alembic) return {"alembic", "media"};  // API-035: an ABC Reference (the media describe's kind)
  if (document.layers_3d.find(id)) return {"layer_3d", "group"};
  if (group.camera || group.perspective) return {{}, "object"};
  return {"group", "group"};
}
}  // namespace

AutomationNodeType automation_node_type(const Document& document, const Uuid& id) {
  if (const auto* primitive = document.find_primitive(id); primitive && primitive->kind == PrimitiveKind::parametric_3d)
    return {"shape." + std::string(parametric_3d_type(primitive->parametric_3d.kind)->id) + "_3d", "primitive"};
  if (const auto* primitive = document.find_primitive(id); primitive && primitive->kind == PrimitiveKind::material)
    return {"material", "primitive"};
  if (const auto* primitive = document.find_primitive(id))
    for (const auto& type : kPrimitiveTypes)
      if (type.kind == primitive->kind) return {"shape." + std::string(type.id), "primitive"};
  if (const auto* generate = document.find_generate_modifier(id)) {
    if (generate->kind == GenerateModifierKind::cloner) return {"cloner", "generator"};
    auto token = "modifier.generate." + std::string(generate_modifier_kind_name(generate->kind));
    auto family = generate_family(token);
    return {std::move(token), std::move(family)};
  }
  if (const auto* bend = document.find_bend(id))
    return {"modifier.deformer." + std::string(deformer_kind_name(bend->kind)), "deformer"};
  if (const auto* field = document.find_field(id)) return {"field." + std::string(field_kind_name(field->kind)), "field"};
  if (const auto* effector = document.find_effector(id))
    return {"effector." + std::string(effector_kind_name(effector->kind)), "effector"};
  if (document.find_boolean(id)) return {"live_boolean", "boolean"};
  if (document.find_blend(id)) return {"blend", "generator"};
  if (document.find_point_generator(id)) return {"point_generator", "generator"};
  if (document.find_point_cloud(id)) return {"point_cloud", "generator"};
  if (document.find_text(id)) return {"text", "text"};
  if (document.find_path(id)) return {"path", "path"};
  if (document.find_instance(id)) return {"instance", "instance"};
  if (document.motion_tracking.find(id)) return {"motion_tracker", "tracker"};
  if (const auto* group = document.find_group(id)) return group_type(document, id, *group);
  switch (document.node_kind(id).value_or(NodeKind::group)) {
    case NodeKind::image: {
      // SDK-2b: the media describe's kind (image, video, audio, scene, scan, splat) picks the Media class.
      static constexpr std::array kMediaTypes{"image", "video", "audio", "scene", "scan", "alembic", "splat"};
      const auto* image = document.raster.find_image(id);
      return {image ? kMediaTypes[static_cast<std::size_t>(media_object_kind(*image))] : "image", "media"};
    }
    case NodeKind::paint_layer: return {"paint_layer", "media"};
    case NodeKind::mask: return {"mask", "mask"};
    case NodeKind::spline_3d: return {"spline_3d", "spline_3d"};
    case NodeKind::physics_force: return {"physics_force", "physics"};
    case NodeKind::physics_constraint: return {"physics_joint", "physics"};
    default: return {{}, "object"};
  }
}

std::vector<TypeSeed> automation_type_seeds() {
  std::vector<TypeSeed> seeds;
  for (const auto& entry : AutomationCommands::creation_catalog())
    seeds.push_back({entry.id, entry.label, TypeCreateMethod::create});
  for (const auto& entry : AutomationCommands::generator_catalog())
    seeds.push_back({entry.id, entry.label, TypeCreateMethod::generator_create});
  for (const auto& kind : automation_particle_kinds()) {
    std::string label = kind;
    for (const auto& info : kParticle3DRoles)
      if (kind == "particles." + std::string(info.id)) label = std::string(info.name);
    seeds.push_back({kind, std::move(label), TypeCreateMethod::particles_create});
  }
  seeds.push_back({"dimension", "Dimension", TypeCreateMethod::dimension_create});
  return seeds;
}

TypeCatalog automation_type_catalog(std::span<const TypeSeed> seeds) {
  TypeCatalog catalog;
  Editor editor;
  auto& automation = editor.automation;
  // Kinds that need sources (Blend) wrap two fresh rectangles, as their selection-aware desktop command does.
  const auto sources = [&] {
    std::vector<std::string> ids;
    for (int i = 0; i < 2; ++i) {
      const auto made = automation.create(automation.state(), {"shape.rectangle", CreationMode::normal, {}, {}, {}});
      if (made.committed && !made.created.empty()) ids.emplace_back(made.created.front().text());
    }
    return ids;
  };
  const auto create = [&](const TypeSeed& seed, CreationMode mode, std::vector<std::string> references) {
    const CreateRequest request{seed.kind, mode, std::move(references), {}, {}};
    switch (seed.method) {
      case TypeCreateMethod::create: return automation.create(automation.state(), request);
      case TypeCreateMethod::generator_create: return automation.create_generator(automation.state(), request);
      case TypeCreateMethod::field_create: return automation.create_field(automation.state(), request, {});
      case TypeCreateMethod::particles_create: return automation.create_particle_object(automation.state(), request);
      case TypeCreateMethod::dimension_create: {  // between the first points of two fresh rectangles
        const auto ends = sources();
        if (ends.size() != 2) return HierarchyReceipt{};
        DimensionCreateRequest dimension;
        dimension.context.mode = mode;
        dimension.start = {ends[0], {}, {}, 1};
        dimension.end = {ends[1], {}, {}, 1};
        return automation.create_dimension(automation.state(), dimension);
      }
    }
    return HierarchyReceipt{};
  };
  for (const auto& seed : seeds) {
    auto receipt = create(seed, CreationMode::normal, {});
    if (!receipt.committed) receipt = create(seed, CreationMode::selection_aware, sources());
    if (!receipt.committed || receipt.created.empty()) {
      catalog.undescribed.emplace_back(seed.kind, receipt.refusal ? receipt.refusal->code : std::string("not_created"));
    } else {
      const auto id = receipt.created.front();
      auto node = automation_node_type(editor.session.document(), id);
      if (node.type.empty()) node.type = seed.kind;
      // A creation shortcut (boolean.difference) names an already listed type (live_boolean): first seed wins.
      if (std::ranges::none_of(catalog.types, [&](const auto& entry) { return entry.type == node.type; })) {
        TypeCatalogEntry entry{node.type, node.family, node.type == seed.kind ? seed.label : node.type, seed, {}};
        // Inspector eligibility on the authored prototype (a default-created instance), never on a user document.
        const auto& authored = editor.session.document();
        const std::vector<Uuid> prototype{id};
        for (const auto& definition : property_definitions())
          if (definition.id != "packing.scale_field" && definition.id != "packing.mask_field" &&
              !editor.eligible_targets(definition.id, prototype, &authored).empty())
            entry.properties.push_back(&definition);
        catalog.types.push_back(std::move(entry));
      }
    }
    // Back to the empty document, so each creation evaluates only its own prototype.
    while (editor.session.undo().ok) {}
  }
  return catalog;
}
}  // namespace vecto::core
