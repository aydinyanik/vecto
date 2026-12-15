#include "vecto/core/base_paint.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/instance_overrides.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/text_effector.hpp"
#include "vecto/core/layout_channels.hpp"
#include "vecto/core/object_output.hpp"
#include "vecto/core/mobius_deformer.hpp"
#include "vecto/core/julia_deformer.hpp"
#include "vecto/core/grid_snap_deformer.hpp"
#include "vecto/core/inflate_deformer.hpp"
#include "vecto/core/angle_snap_deformer.hpp"
#include "vecto/core/spirograph_deformer.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/blend_alignment_animation.hpp"
#include "vecto/core/noise_animation.hpp"
#include "vecto/core/text_typography_edit.hpp"
#include "common_property_subset.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include <algorithm>
#include <cctype>
namespace vecto::core {
namespace {
#include "common_properties_helpers.inc"

} // namespace

std::vector<PropertyDescriptor>
PropertyCommands::common_properties(std::string_view search,
                                   std::span<const std::string_view> property_prefixes, const std::vector<Uuid>* explicit_targets) const {
  const auto& selected=explicit_targets?*explicit_targets:editor_.session_.selection.ordered;
  if (selected.empty()) return {};
  // Selected Instances show their sources' settings and their own transform (INSTANCE-002).
  const auto& views = editor_.inspected_selection().view_nodes;
  // Panels show these values. During continuous input they read the frame on screen, as the canvas
  // does, instead of waiting for the evaluation in flight; otherwise the latest evaluation.
  const Document& frame_document = editor_.evaluation_.continuous() ? editor_.session.displayed_document()
                                                                    : editor_.session.evaluated_document();
  const auto definitions = property_definitions();
  const auto needle = lower(search);
  const auto matches = [&](std::string_view text) {
    return std::search(text.begin(), text.end(), needle.begin(), needle.end(),
        [](unsigned char character, char lowered) {
          return static_cast<char>(std::tolower(character)) == lowered;
        }) != text.end();
  };
  const auto accepts_property = [&](std::string_view id) {
    return property_prefixes.empty() ||
        std::ranges::any_of(property_prefixes, [&](std::string_view prefix) {
          return id.starts_with(prefix);
        });
  };
  std::vector<PropertyDescriptor> result;
  for (const auto &definition : definitions) {
    // Inspector pages know their property families. Filter before computing
    // eligibility and sampled descriptors; do not cache authored/display values.
    if (!accepts_property(definition.id)) continue;
    if(definition.id=="packing.scale_field" || definition.id=="packing.mask_field")continue;
    if (!needle.empty() && !matches(definition.id) && !matches(definition.label))
      continue;
    const bool view = !explicit_targets && editor_.view_property(definition.id);
    const auto& targets = view ? editor_.inspected_selection().ordered : selected;
    const auto eligible = editor_.eligible_targets(definition.id, targets, &frame_document);
    const bool compatible_subset = partial_selection_property(definition.id);
    if (!compatible_subset && eligible.size() != targets.size())
      continue;
    if (eligible.empty())
      continue;
    PropertyDescriptor descriptor{
        std::string(definition.id), std::string(definition.label),
        definition.type, eligible.size(), targets.size()};
    descriptor.animatable = std::ranges::any_of(eligible, [&](const Uuid& id) {
      return animatable_property_type(editor_.session_.document, id, definition.id).has_value();
    });
    descriptor.keyed = std::ranges::count_if(eligible, [&](const Uuid& id) {
      return editor_.session_.document.find_container_animation_track(id, definition.id) != nullptr;
    });
    if (view)  // a view node's own animation is its override track
      descriptor.keyed = std::ranges::count_if(views, [&](const ViewNodeRef& node) {
        const auto* instance = editor_.session_.document.find_instance(node.instance);
        const auto* found = instance ? find_instance_override(*instance, node.path.back(), definition.id) : nullptr;
        return found && editor_.session_.document.find_container_animation_track(node.instance, instance_override_address(found->id));
      });
    if (!eligible.empty()) {
      const auto* first_primitive = editor_.session_.document.find_primitive(eligible.front());
      const bool one_primitive_kind = first_primitive &&
          std::ranges::all_of(eligible, [&](const Uuid& id) {
            const auto* candidate = editor_.session_.document.find_primitive(id);
            return candidate && candidate->kind == first_primitive->kind;
          });
      if (one_primitive_kind && first_primitive->kind == PrimitiveKind::barcode) {
        const auto* shown = frame_document.find_primitive(eligible.front());
        const bool same_symbology = shown && std::ranges::all_of(eligible, [&](const Uuid& id) {
          const auto* candidate = frame_document.find_primitive(id);
          return candidate && candidate->barcode.read().symbology == shown->barcode.read().symbology;
        });
        if (same_symbology) {
          const auto label = primitive_property_label(*shown, definition.id, definition.label);
          if (!label.empty()) {
            descriptor.label = label;
          }
        }
      } else if (one_primitive_kind) {
        descriptor.label = primitive_property_label(*first_primitive, definition.id, definition.label);
      }
    }
    if (read_text_typography_property(editor_, frame_document, eligible, descriptor)) {
      result.push_back(std::move(descriptor)); continue;
    }
    if (editor_.session_.text_edit &&
        editor_.session_.text_edit->selection_start() < editor_.session_.text_edit->selection_end() &&
        eligible.size() == 1 && eligible.front() == editor_.session_.text_edit->owner &&
        rich_text_property(definition.id)) {
      const auto *text = frame_document.find_text(editor_.session_.text_edit->owner);
      if (text) {
        std::vector<std::size_t> starts{editor_.session_.text_edit->selection_start()};
        for (const auto &span : text->spans) {
          if (span.start > editor_.session_.text_edit->selection_start() &&
              span.start < editor_.session_.text_edit->selection_end())
            starts.push_back(span.start);
          if (span.end > editor_.session_.text_edit->selection_start() &&
              span.end < editor_.session_.text_edit->selection_end())
            starts.push_back(span.end);
        }
        const auto fill = base_paint(frame_document, text->id).fill.color;
        const auto first =
            rich_text_value_at(*text, fill, definition.id, starts.front());
        descriptor.mixed = std::ranges::any_of(starts, [&](std::size_t start) {
          return rich_text_value_at(*text, fill, definition.id, start) != first;
        });
        if (!descriptor.mixed)
          descriptor.common_value = first;
        result.push_back(std::move(descriptor));
        continue;
      }
    }
    // A property with a descriptor reads through it on the displayed frame,
    // which holds the sampled values after every finalize pass (reordered
    // ranges, constrained gaps, normalized noise). value_for below covers the
    // structural properties without a descriptor.
    if (const auto binding = bind_authored_property(definition.id)) {
      std::optional<PropertyValue> first;
      for (std::size_t index = 0; index < eligible.size(); ++index) {
        auto value = bound_value(binding, frame_document, eligible[index]);
        // Constrained pattern gaps show X for both.
        if (definition.id == "primitive.pattern.gap_y")
          if (const auto* primitive = frame_document.find_primitive(eligible[index]);
              primitive && primitive->pattern_grid.constrain_gaps)
            value = primitive->pattern_grid.gap_x;
        auto shown = value ? presented_property_value(definition, *value) : std::nullopt;
        if (index == 0) first = std::move(shown);
        else if (shown != first) descriptor.mixed = true;
      }
      // Instances sharing a selected view node each show their own value (INSTANCE-002):
      // its override where it has one, else the source value it is linked to.
      if (view && !descriptor.mixed) {
        const auto& frame = editor_.evaluation_.frame().sampled;
        const Document& linked = frame && frame->id() == editor_.session_.document.id() ? *frame : editor_.session_.document;
        for (const auto& node : views) {
          const auto* instance = linked.find_instance(node.instance);
          const auto* found = instance ? find_instance_override(*instance, node.path.back(), definition.id) : nullptr;
          auto value = found ? std::optional{found->value} : bound_value(binding, linked, node.path.back());
          if ((value ? presented_property_value(definition, *value) : std::nullopt) != first) descriptor.mixed = true;
        }
      }
      if (!descriptor.mixed) descriptor.common_value = std::move(first);
      result.push_back(std::move(descriptor));
      continue;
    }
    // The structural properties without a descriptor.
    auto value_for = [&](const Uuid &id) -> PropertyValue {
      if (definition.id == kNodeGuide)  // GAME-034
        if (const auto* object = editor_.session_.document.object_of(id)) return object->guide;
      if (definition.id == "primitive.barcode.segments") {
        if (const auto* primitive = frame_document.find_primitive(id)) {
          return barcode_segments_json(primitive->barcode.read());
        }
      }
      if (const auto* selection = selection_object(editor_.session_.document, id); selection && definition.id.starts_with("selection."))
        return definition.id == "selection.include" ? selection->include : selection->exclude;
      if (definition.id == kParticle3DChangeTarget || definition.id == kParticle3DEventSource ||
          definition.id == kParticle3DSpawnCondition || definition.id == kParticle3DEmitterSource)
        if (const auto* group = frame_document.find_group(id); group && group->particles_3d) {
          const auto& reference = definition.id == kParticle3DSpawnCondition ? group->particles_3d->condition :
              definition.id == kParticle3DEmitterSource ? group->particles_3d->source : group->particles_3d->target;
          return reference.empty() ? std::string{} : reference.text();
        }
      if (layer_3d_export_property(definition.id))  // Export settings: stored values, not animated.
        if (const auto* layer = editor_.session_.document.layers_3d.find(id))
          if (auto value = layer_3d_export_value(layer->export_settings, definition.id))
            return std::visit([](auto&& stored) -> PropertyValue { return stored; }, std::move(*value));
      if (definition.id == kBoneLength)
        if (const auto length = bone_length_value(frame_document, id)) return *length;
      if (definition.id == kBaseStrokeWidth)
        if (const auto* appearance = frame_document.appearance.appearance_of(id)) {
          const auto stroke = std::ranges::find(appearance->base_entries, AppearanceEntryKind::stroke,
                                                &AppearanceEntry::kind);
          if (stroke != appearance->base_entries.end()) return stroke->stroke_width;
        }
      if (definition.id.starts_with("video."))
        return *video_timing_parameter(*editor_.session_.document.raster.find_image(id)->video, definition.id);
      if (definition.id == kBaseStrokeWidth || definition.id == kBaseStrokeCap) {
        const auto* appearance = editor_.session_.document.appearance.appearance_of(id);
        const auto entry = std::ranges::find(appearance->base_entries, AppearanceEntryKind::stroke,
                                             &AppearanceEntry::kind);
        if (definition.id == kBaseStrokeWidth) return entry->stroke_width;
        return std::string(stroke_cap_name(entry->stroke_cap));
      }
      if (const auto* field = editor_.session_.document.find_field(id); field && definition.id == kFieldDepthAiModel) return field->depth_ai_model;
      if (const auto* field = editor_.session_.document.find_field(id); field && definition.id == kFieldDataSourceSource)
        return field->data_source.source.text();
      if (const auto* field = editor_.session_.document.find_field(id); field && definition.id == kFieldDataSourceColumn)
        return field->data_source.column.title;
      if (const auto* field = editor_.session_.document.find_field(id); field && optical_flow_analysis_property(definition.id)) {
        const auto& analysis = field->optical_flow_analysis;
        if (definition.id == kFieldOpticalFlowSmoothness) return analysis.smoothness;
        if (definition.id == kFieldOpticalFlowReferenceFrame) return double(analysis.reference_frame);
        if (definition.id == kFieldOpticalFlowDriftCorrection) return std::string(optical_flow_name(analysis.drift_correction));
        if (definition.id == kFieldOpticalFlowQuality) return std::string(optical_flow_name(analysis.quality));
        return std::string(optical_flow_name(analysis.resolution));
      }
      if (const auto* effector = editor_.session_.document.find_effector(id); effector && definition.id == kEffectorKind)
        return std::string(effector_kind_name(effector->kind));
      if (const auto* blend = editor_.session_.document.find_blend(id)) {
        if (definition.id == kBlendIntermediateCount) return static_cast<double>(blend->intermediate_count);
        if (definition.id == kBlendDistance) return blend->distance;
        if (definition.id == kBlendRangeStart) return blend->range_start;
        if (definition.id == kBlendRangeEnd) return blend->range_end;
        if (definition.id == kBlendRangeOffset) return blend->range_offset;
        if (definition.id == kBlendSpine) return blend->spine ? blend->spine->text() : std::string{};
      }
      if (const auto* generate = editor_.session_.document.find_generate_modifier(id)) {
        if (definition.id == kGenerateKind) return std::string(generate_modifier_kind_name(generate->kind));
        if (definition.id == "particle.prototypes")
          return generate->particles.prototypes ? generate->particles.prototypes->text() : std::string{};
        if (definition.id == kHalftoneShapesProperty) return halftone_shape_list_text(generate->halftone.shapes);
      }
      if (const auto* group = editor_.session_.document.find_group(id); group && group->pattern)
        if (const auto value = pattern_base(*group->pattern, definition.id)) {
          if (const auto* number = std::get_if<double>(&*value)) return *number;
          if (const auto* text = std::get_if<std::string>(&*value)) return *text;
        }
      if (const auto* bend = editor_.session_.document.find_bend(id)) {
        if (definition.id == kWarpColumns) return static_cast<double>(bend->grid_columns);
        if (definition.id == kWarpRows) return static_cast<double>(bend->grid_rows);
      }
      if (const auto* text = editor_.session_.document.find_text(id); text && text->path_binding) {
        if (definition.id == kTextPathReference) return text->path_binding->path.text();
        if (definition.id == kTextPathContour) return static_cast<double>(text->path_binding->contour);
      }
      return base_paint(editor_.session_.document, id).fill.color;
    };
    const auto first = value_for(eligible.front());
    descriptor.mixed = std::ranges::any_of(
        eligible, [&](const auto &id) { return value_for(id) != first; });
    if (!descriptor.mixed)
      descriptor.common_value = first;
    result.push_back(std::move(descriptor));
  }
#include "transform_prefix_common_properties.inc"
#include "layout_common_properties.inc"
  return result;
}

} // namespace vecto::core
