#include "data_source_codec.hpp"
#include "layer_3d_export_codec.hpp"
#include "saved_pixel_selection_codec.hpp"
#include "surface_material_codec.hpp"
#include "vecto/core/surface_material.hpp"
#include "particle_look_codec.hpp"
#include "vecto/core/document_codec.hpp"
#include "audio_fx_codec.hpp"
#include "semantic_selection_encoding.hpp"
#include "authored_records.hpp"
#include "motion_tracking_codec.hpp"
#include "object_constraint_track_codec.hpp"
#include "custom_property_codec.hpp"
#include "rig_pose_codec.hpp"
#include "group_geometry_codec.hpp"
#include "instance_override_codec.hpp"
#include "paint_field_tile_codec.hpp"
#include "paint_layer_tile_codec.hpp"
#include "icc_profile_codec.hpp"
#include "lens_flare_codec.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include "vecto/core/layout_channels.hpp"
#include "vecto/core/modifier_input.hpp"
#include "vecto/core/mobius_deformer.hpp"
#include "vecto/core/julia_deformer.hpp"
#include "vecto/core/grid_snap_deformer.hpp"
#include "vecto/core/inflate_deformer.hpp"
#include "vecto/core/angle_snap_deformer.hpp"
#include "vecto/core/spirograph_deformer.hpp"
#include "vecto/core/rig_binding_weights.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/graph_profiles.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/particle_physics.hpp"
#include "vecto/core/stroke_animation.hpp"
#include "vecto/core/brush_image_codec.hpp"
#include "vecto/core/attachment.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/physics_bake_intent.hpp"
#include "vecto/core/physics_constraint.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/proof_setup.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/solid_intent.hpp"
#include "vecto/core/swatch.hpp"
#include "document_view_settings_codec.hpp"
#include <array>
#include <charconv>
#include <iomanip>
#include <map>
#include <sstream>
#include <stdexcept>

namespace vecto::core {
namespace {

std::string escaped(std::string_view value) {
  std::string result;
  for (const unsigned char character : value) {
    switch (character) {
    case '"':
      result += "\\\"";
      break;
    case '\\':
      result += "\\\\";
      break;
    case '\b':
      result += "\\b";
      break;
    case '\f':
      result += "\\f";
      break;
    case '\n':
      result += "\\n";
      break;
    case '\r':
      result += "\\r";
      break;
    case '\t':
      result += "\\t";
      break;
    default:
      if (character < 0x20) {
        std::ostringstream hex;
        hex << "\\u" << std::hex << std::setw(4) << std::setfill('0')
            << static_cast<unsigned>(character);
        result += hex.str();
      } else
        result.push_back(static_cast<char>(character));
    }
  }
  return result;
}

std::string decimal(double value) {
  std::array<char, 64> buffer{};
  const auto result =
      std::to_chars(buffer.data(), buffer.data() + buffer.size(), value,
                    std::chars_format::general, 17);
  return std::string(buffer.data(), result.ptr);
}

// [start, end, drawing] plus, for a tween span, {id, ease_out, ease_in, step, easing links}.
void write_drawing_exposure(std::ostream& stream, const DrawingExposure& exposure) {
  stream << "[" << exposure.start << "," << exposure.end << ",\"" << exposure.drawing.text() << '"';
  if (const auto& tween = exposure.tween)
    stream << ",{\"id\":\"" << tween->id.text() << "\",\"ease_out\":" << decimal(tween->ease_out)
           << ",\"ease_in\":" << decimal(tween->ease_in) << ",\"step\":" << tween->step << ",\"easing_layer\":\""
           << tween->easing_layer.text() << "\",\"easing_source\":\"" << tween->easing_source.text() << "\"}";
  stream << ']';
}

#include "serialization_profile_encode.inc"
#include "serialization_authored_records_encode.inc"
#include "serialization_animation_track_encode.inc"

void write_gradient_sampling(std::ostream& stream,
                             const std::optional<SampledGradientIntent>& sampling) {
  if (!sampling) { stream << "null"; return; }
  stream << "{\"color_count\":" << sampling->color_count << ",\"raw_stops\":[";
  for (std::size_t index = 0; index < sampling->raw_stops.size(); ++index) {
    if (index) stream << ',';
    const auto& stop = sampling->raw_stops[index];
    stream << "{\"offset\":" << decimal(stop.offset) << ",\"color\":\""
           << color_serialized(stop.color) << "\"}";
  }
  stream << "]}";
}

#include "serialization_field_layers_encode.inc"

// Each assignment's strength is a field of its Effector assignment record.
void write_effector_assignments(
    std::ostream& stream, const Document& document, const Uuid& owner,
    const std::vector<EffectorAssignment>& assignments) {
  stream << '[';
  for (std::size_t index = 0; index < assignments.size(); ++index) {
    if (index) stream << ',';
    const auto& assignment = assignments[index];
    stream << "{\"effector\":\"" << escaped(assignment.effector_id.text()) << '"';
    bool first = false;
    write_authored_record(stream, document, AuthoredRecord::effector_assignment, owner, {assignment.effector_id}, ",",
                          first);
    stream << ",\"selection\":";
    if (assignment.selection_id)
      stream << '"' << escaped(assignment.selection_id->text()) << '"';
    else
      stream << "null";
    stream << ",\"weight_map\":";
    if (assignment.weight_map_id)
      stream << '"' << escaped(assignment.weight_map_id->text()) << '"';
    else
      stream << "null";
    stream << ",\"member_anchor\":\""
           << generated_member_anchor_name(assignment.member_anchor)
           << "\",\"text_grouping\":\""
           << text_effector_grouping_name(assignment.text_grouping) << "\"}";
  }
  stream << ']';
}

#include "serialization_appearance_entry_encode.inc"

#include "serialization_effect_encode.inc"

#include "serialization_layout_encode.inc"
#include "serialization_editorial_encode.inc"
#include "serialization_render_settings_encode.inc"
#include "serialization_icc_profiles_encode.inc"
#include "serialization_swatches_encode.inc"
#include "serialization_graph_values_encode.inc"
#include "serialization_node_graph_encode.inc"
} // namespace

std::string semantic_entry_encoding(const Document& document, const Uuid& owner,
                                    const AppearanceEntry& entry, std::uint32_t hint) {
  std::ostringstream stream;
  write_appearance_entry(stream, document, owner, entry, hint);
  return stream.str();
}

std::string semantic_effect_encoding(const Document& document, const Uuid& owner,
                                     const EffectEntry& effect, std::uint32_t hint) {
  std::ostringstream stream;
  write_effect_entry(stream, document, owner, effect, hint);
  return stream.str();
}

std::string DocumentCodec::encode(const Document &document, const DocumentViewSettings &view_settings) {
  std::ostringstream stream;
  encode_to(stream, document, view_settings);
  return stream.str();
}

std::size_t DocumentCodec::encoded_size(const Document& document, std::size_t limit) {
  class Counter final : public std::streambuf {
   public:
    std::size_t size{}, limit;
    explicit Counter(std::size_t cap) : limit(cap) {}
    std::streamsize xsputn(const char*, std::streamsize count) override {
      if (count < 0 || static_cast<std::size_t>(count) > limit - size)
        throw std::length_error("Output capture exceeds the serialized intent limit");
      size += static_cast<std::size_t>(count); return count;
    }
    int_type overflow(int_type value) override {
      if (!traits_type::eq_int_type(value, traits_type::eof())) (void)xsputn(nullptr, 1);
      return traits_type::not_eof(value);
    }
  } counter(limit);
  std::ostream stream(&counter);
  stream.exceptions(std::ios::badbit | std::ios::failbit);
  encode_to(stream, document, {});
  return counter.size;
}

void DocumentCodec::encode_to(std::ostream& stream, const Document &document, const DocumentViewSettings &view_settings) {
  if (!document.finite())
    throw std::invalid_argument(
        "cannot serialize invalid document intent or ownership order");
  const auto color = document.color.color_intent();
  stream << "{\n  \"schema_version\": " << Document::schema_version
         << ",\n  \"color_policy\": \"" << color.policy << ':' << color.working_space << ':'
         << color.authored_space << ':' << color.config << "\""
         << ",\n  \"color_config_sha256\": \"" << color.config_sha256 << "\"";
  const auto& manager = view_settings.object_manager;
  if (view_settings.transparency_background || !manager.collapsed_rows.empty() || !manager.collapsed_tags.empty() ||
      view_settings.material_preview) {
    stream << ",\n  \"view_settings\": {";
    if (view_settings.transparency_background) {
      const auto name = transparency_background_name(*view_settings.transparency_background);
      if (name.empty()) throw std::invalid_argument("cannot serialize invalid transparency background");
      stream << "\"transparency_background\": \"" << name << "\", ";
    }
    if (view_settings.material_preview) {
      stream << "\"material_preview\": ";
      write_material_preview_view_settings(stream, *view_settings.material_preview);
      stream << ", ";
    }
    const auto write_keys = [&](const auto& keys) {
      stream << '[';
      bool emitted = false;
      for (const auto& key : keys) {
        stream << (emitted ? ", " : "") << '"' << escaped(key) << '"';
        emitted = true;
      }
      stream << ']';
    };
    stream << "\"object_manager\": {\"collapsed_rows\": ";
    write_keys(manager.collapsed_rows);
    stream << ", \"collapsed_tags\": ";
    write_keys(manager.collapsed_tags);
    stream << "}}";
  }
  stream << ",\n  \"surface_materials\":" << encode_surface_materials(document.surface_materials.all(),[&](std::ostream& out,const SurfaceMaterialTag& tag) {write_field_assignments(out,document,tag.owner,tag.fields,&tag.id,0,true);},
      [&](std::ostream& out,const SurfaceMaterial& material) {write_node_graphs(out,document,{*material.graph},&material.id,"graph");});
  if (document.artboard_columns_ != kDefaultArtboardColumns)
    stream << ",\n  \"artboard_columns\": " << document.artboard_columns_;
  if (document.blend_mode_space_ != BlendModeSpace::perceptual)
    stream << ",\n  \"blend_mode_space\": \"" << blend_mode_space_name(document.blend_mode_space_) << "\"";
  if (document.compositing_precision_ != CompositingPrecision::half)
    stream << ",\n  \"compositing_precision\": \"" << compositing_precision_name(document.compositing_precision_) << "\"";
  if (document.overwrite_sequences_without_asking_)
    stream << ",\n  \"overwrite_sequences_without_asking\": true";
  if (document.rendering_space_ != RenderingSpace::acescg)
    stream << ",\n  \"rendering_space\": \"" << rendering_space_name(document.rendering_space_) << "\"";
  write_icc_profiles(stream, document.artboards_, document.proof_setup_.get(), document.cmyk_profile_.get());
  write_swatches(stream, document, *document.swatches_);
  write_data_sources(stream, document.data_sources_.values());
  write_node_graphs(stream, document, document.node_groups_, nullptr, "node_groups");
#include "serialization_references_encode.inc"
#include "vecto/core/property_graph_node_kind.hpp"
  if (!document.saved_pixel_selections_.empty())
    stream << ",\n  \"saved_pixel_selections\": "
           << encode_saved_pixel_selections(document.saved_pixel_selections_.values());
  stream << ",\n  \"document_id\": \"" << escaped(document.id_.text())
         << "\",\n  \"artboards\": [";
  bool emitted_artboard = false;
  for (const auto &artboard : document.artboards_) {
    stream << (emitted_artboard ? ",\n" : "\n") << "    {\n"
           << "      \"id\": \"" << escaped(artboard.id.text()) << "\",\n"
           << "      \"name\": \"" << escaped(artboard.name) << "\",\n"
           << "      \"batch_selected\": " << (artboard.batch_selected ? "true" : "false") << ",\n"
           << "      \"visibility\": \"" << visibility_name(artboard.visibility)
           << "\",\n"
           << "      \"locks\": " << static_cast<unsigned>(artboard.locks.bits)
           << ",\n";
    if (artboard.seamless != ArtboardSeamless::off)
      stream << "      \"seamless\": \"" << artboard_seamless_name(artboard.seamless) << "\",\n";
    write_artboard_render_values(stream, artboard_render_values(artboard));
    if (artboard.editorial) write_editorial(stream, *artboard.editorial);
    if (!artboard.markers.empty()) write_editorial_markers(stream, artboard.markers);
    stream << ",\n";
    write_render_settings(stream, artboard); stream << ",\n";
    stream << "      \"audio_output\": {\"limiter\":" << (artboard.audio_output.limiter ? "true" : "false")
           << ",\"ceiling_db\":" << decimal(artboard.audio_output.ceiling_db) << "},\n";
    if (artboard.output_camera) stream << "\"output_camera\":\"" << escaped(artboard.output_camera->text()) << "\",\n";
    stream << "      \"properties\": {\n";
    write_plain_transform(stream, artboard.transform, "        ");
    stream << "\n      },\n      \"children\": [";
    for (std::size_t index = 0; index < artboard.children.size(); ++index) {
      if (index)
        stream << ", ";
      stream << '"' << escaped(artboard.children[index].text()) << '"';
    }
    stream << "]\n    }";
    emitted_artboard = true;
  }
  stream << "\n  ],\n  \"nodes\": [";
  bool emitted_node = false;
  const auto write_common = [&](std::string_view type, const auto &node) {
    stream << (emitted_node ? ",\n" : "\n") << "    {\n"
           << "      \"type\": \"" << type << "\",\n"
           << "      \"id\": \"" << escaped(node.id.text()) << "\",\n"
           << "      \"name\": \"" << escaped(node.name) << "\",\n"
           << "      \"parent\": ";
    if (node.parent)
      stream << '"' << escaped(node.parent->text()) << '"';
    else
      stream << "null";
    write_node_graphs(stream, document, node.node_graphs, &node.id);
    stream << ",\n      \"locks\": " << static_cast<unsigned>(node.locks.bits);
    if (node.fill_reference) stream << ",\n      \"fill_reference\": true";
    if (node.guide) stream << ",\n      \"guide\": true";
    if (node.precision) stream << ",\n      \"precision\": \"" << compositing_precision_name(*node.precision) << '"';
    // Structural Input rows: id and name patterns; the animated members come from
    // each row's input row record.
    if (const auto* input = modifier_input(document, node.id); input && !input->rows.empty()) {
      stream << ",\n      \"input_rows\": [";
      for (std::size_t index = 0; index < input->rows.size(); ++index) {
        const auto& row = input->rows[index];
        stream << (index ? "," : "") << "{\"id\":\"" << escaped(row.id.text()) << "\",\"set\":\""
               << escaped(row.set_pattern) << "\",\"objects\":\"" << escaped(row.object_pattern) << '"';
        bool first_field = false;
        write_authored_record(stream, document, AuthoredRecord::input_row, node.id, {row.id}, ",", first_field);
        stream << '}';
      }
      stream << ']';
    }
    stream << ",\n      \"properties\": {\n        ";
    bool first = true;
    write_authored_record(stream, document, node_record<std::remove_cvref_t<decltype(node)>>(), node.id, {},
                          ",\n        ", first);
    write_transform_state(stream, document, node.id, node.transform, ",\n        ");
    if (node.layout_item.initialized) write_layout_item(stream, document, node.id, node.layout_item);
  };
  const auto write_children = [&](const std::vector<Uuid> &children) {
    stream << "\n      },\n      \"children\": [";
    for (std::size_t index = 0; index < children.size(); ++index) {
      if (index)
        stream << ", ";
      stream << '"' << escaped(children[index].text()) << '"';
    }
  };
#include "serialization_force_encode.inc"
#include "serialization_hinge_encode.inc"
  const auto write_optional_id = [&](std::string_view key, const std::optional<Uuid>& id) {
    stream << ",\n      \"" << key << "\": ";
    if (id) stream << '"' << escaped(id->text()) << '"'; else stream << "null";
  };
  for (const auto& mask : document.masks_) {
    write_common("mask", mask);
    write_children(mask.children);
    stream << "]";
    write_optional_id("component", mask.component);
    write_optional_id("link", mask.link);
    const auto& m = mask.anchor;
    stream << ",\n      \"anchor\": [" << decimal(m.a) << ", " << decimal(m.b) << ", " << decimal(m.c) << ", "
           << decimal(m.d) << ", " << decimal(m.tx) << ", " << decimal(m.ty) << "]";
    stream << "\n    }";
    emitted_node = true;
  }
  // Field layers of a primitive; written only when it has any.
  const auto write_shape_fields = [&](const auto& shape) {
    if (shape.field_assignments.empty()) return;
    stream << ",\n      \"field_assignments\": ";
    write_field_assignments(stream, document, shape.id, shape.field_assignments);
  };
#include "serialization_primitive_path_encode.inc"
#include "serialization_image_encode.inc"
#include "serialization_paint_layer_encode.inc"
#include "serialization_point_sources_encode.inc"
#include "serialization_text_encode_helpers.inc"
  for (const auto &text : document.texts_) {
    write_common("text", text);
    // Font, size, spacing, alignment, the unranged typography, the area frame and
    // the path binding's channels are fields of the text record.
    stream << ",\n        \"" << kTextLayoutMode << "\": \"" << text_layout_mode_name(text.layout_mode) << '"';
    write_children(text.children);
    stream << "]"
           << ",\n      \"content\": \"" << escaped(text.content) << "\",\n"
           << "      \"path_binding\": ";
    if (text.path_binding)
      stream << "{\"path\":\"" << escaped(text.path_binding->path.text())
             << "\",\"contour\":" << text.path_binding->contour << '}';
    else
      stream << "null";
#include "serialization_font_links_encode.inc"
    stream << ",\n      \"spans\": [";
    for (std::size_t index = 0; index < text.spans.size(); ++index) {
      const auto &span = text.spans[index];
      if (index)
        stream << ',';
      stream << "{\"start\":" << span.start << ",\"end\":" << span.end;
      if (span.style.font) {
        stream << ",\"font\":";
        write_text_font_override(*span.style.font);
      }
      stream << ",\"typography\":";
      write_text_values(span.style.typography);
      if (span.style.size)
        stream << ",\"size\":" << decimal(*span.style.size);
      if (span.style.color)
        stream << ",\"color\":\"" << color_serialized(*span.style.color) << '"';
      if (span.style.glyph_transform) {
        stream << ",\"glyph_transform\":[";
        for (std::size_t component = 0; component < 6; ++component) {
          if (component)
            stream << ',';
          stream << decimal((*span.style.glyph_transform)[component]);
        }
        stream << ']';
      }
      stream << '}';
    }
    stream << ']';
    write_text_ranges(text);
    stream << ",\n      \"effector_assignments\": ";
    write_effector_assignments(stream, document, text.id, text.effectors);
    write_shape_fields(text);
    stream << "\n    }";
    emitted_node = true;
  }
#include "serialization_group_encode.inc"
#include "serialization_deformer_encode.inc"
  for (const auto& blend : document.blends_) {
    write_common("blend", blend);
    // The modes and reversals are fields of the record.
    stream << ",\n        \"" << kBlendIntermediateCount << "\": " << blend.intermediate_count
           << ",\n        \"" << kBlendDistance << "\": " << decimal(blend.distance)
           << ",\n        \"" << kBlendSpine << "\": \"" << (blend.spine ? escaped(blend.spine->text()) : "") << '"'
           << ",\n        \"blend.start_index_a\": " << blend.start_index_a
            << ",\n        \"blend.start_index_b\": " << blend.start_index_b;
    stream << ",\n        \"blend.fill_profile\": ";
    write_profile(stream, document, blend.id, "profile.blend-fill.point.*.", {}, blend.fill_profile);
    stream << ",\n        \"blend.stroke_profile\": ";
    write_profile(stream, document, blend.id, "profile.blend-stroke.point.*.", {}, blend.stroke_profile);
    stream << ",\n        \"blend.shape_profile\": ";
    write_profile(stream, document, blend.id, "profile.blend-shape.point.*.", {}, blend.shape_profile);
    write_children(blend.children);
    stream << "]"
           << ",\n      \"source_a\": \""
           << (blend.source_a ? escaped(blend.source_a->text()) : "")
           << "\",\n      \"source_b\": \""
           << (blend.source_b ? escaped(blend.source_b->text()) : "")
           << "\",\n      \"start_anchor_a\": \""
           << (blend.start_anchor_a ? escaped(blend.start_anchor_a->text()) : "")
           << "\",\n      \"start_anchor_b\": \""
           << (blend.start_anchor_b ? escaped(blend.start_anchor_b->text()) : "")
           << "\",\n      \"segment_pairs\": [";
    for (std::size_t index = 0; index < blend.segment_pairs.size(); ++index) {
      if (index) stream << ',';
      stream << "{\"source_a\":\""
             << escaped(blend.segment_pairs[index].source_a.text())
             << "\",\"source_b\":\""
             << escaped(blend.segment_pairs[index].source_b.text()) << "\"}";
    }
    stream << "],\n      \"effector_assignments\": ";
    write_effector_assignments(stream, document, blend.id, blend.effectors);
    stream << "\n    }";
    emitted_node = true;
  }
  for (const auto &boolean : document.booleans_) {
    write_common("boolean", boolean);
    write_children(boolean.children);
    stream << "]" << "\n    }";
    emitted_node = true;
  }
#include "serialization_generate_encode.inc"
#include "serialization_effector_field_encode.inc"
  for (const auto &instance : document.instances_) {
    write_common("instance", instance);
    write_children(instance.children);
    stream << "]";
    if (!instance.overrides.empty()) stream << ",\n      \"overrides\": " << encode_instance_overrides(instance.overrides);
    stream << "\n    }";
    emitted_node = true;
  }
  stream << "\n  ],\n  \"style_definitions\": [";
  for (std::size_t definition_index = 0;
       definition_index < document.style_definitions_.size();
       ++definition_index) {
    const auto &definition = document.style_definitions_[definition_index];
    if (definition_index)
      stream << ',';
    stream << "\n    {\"id\":\"" << escaped(definition.id.text())
           << "\",\"name\":\"" << escaped(definition.name)
           << "\",\"entries\":[";
    for (std::size_t entry_index = 0; entry_index < definition.entries.size();
         ++entry_index) {
      if (entry_index)
        stream << ',';
      write_appearance_entry(stream, document, definition.id, definition.entries[entry_index],
                             static_cast<std::uint32_t>(definition_index));
    }
    stream << "],\"effects\":[";
    for (std::size_t effect_index = 0; effect_index < definition.effects.size();
         ++effect_index) {
      if (effect_index)
        stream << ',';
      write_effect_entry(stream, document, definition.id, definition.effects[effect_index],
                         static_cast<std::uint32_t>(definition_index));
    }
    stream << "]";
    write_audio_fx(stream, definition.audio_fx, [&](const AudioEffect& effect) {
      write_field_assignments(stream, document, definition.id, effect.fields, &effect.id,
                              static_cast<std::uint32_t>(definition_index));
    });
    stream << "}";
  }
  stream << "\n  ],\n  \"appearances\": [";
  for (std::size_t appearance_index = 0;
       appearance_index < document.appearances_.size(); ++appearance_index) {
    const auto &appearance = document.appearances_[appearance_index];
    if (appearance_index)
      stream << ',';
    stream << "\n    {\"owner\":\"" << escaped(appearance.owner.text())
           << "\",\"base_entries\":[";
    for (std::size_t entry_index = 0;
         entry_index < appearance.base_entries.size(); ++entry_index) {
      if (entry_index)
        stream << ',';
      write_appearance_entry(stream, document, appearance.owner, appearance.base_entries[entry_index]);
    }
    stream << "],\"style_tags\":[";
    for (std::size_t tag_index = 0; tag_index < appearance.style_tags.size();
         ++tag_index) {
      if (tag_index)
        stream << ',';
      const auto *tag =
          document.appearance.find_style_tag(appearance.style_tags[tag_index]);
      if (!tag)
        throw std::invalid_argument(
            "appearance references an absent Style tag");
      stream << "{\"id\":\"" << escaped(tag->id.text()) << "\",\"definition\":\""
             << escaped(tag->definition.text())
             << "\",\"enabled\":" << (tag->enabled ? "true" : "false");
      stream << '}';
    }
    stream << "]}";
  }
  stream << "\n  ],";
  // Only documents with layers carry the member, so ordinary documents encode unchanged.
  if (!document.animation_layers().empty()) {
    stream << "\n  \"animation_layers\": [";
    for (std::size_t layer_index = 0; layer_index < document.animation_layers().size(); ++layer_index) {
      const auto& layer = document.animation_layers()[layer_index];
      if (layer_index) stream << ',';
      stream << "\n    {\"id\":\"" << layer.id.text() << "\",\"root\":\"" << layer.root.text()
             << "\",\"name\":\"" << escaped(layer.name) << "\",\"enabled\":" << (layer.enabled ? "true" : "false")
             << ",\"weight\":" << decimal(layer.weight) << ",\"blend\":\"" << animation_layer_blend_name(layer.blend)
             << "\",\"mask\":[";
      for (std::size_t index = 0; index < layer.mask.size(); ++index) {
        const auto& entry = layer.mask[index];
        if (index) stream << ',';
        stream << "{\"owner\":\"" << entry.owner.text() << "\",\"children\":" << (entry.children ? "true" : "false")
               << ",\"families\":" << static_cast<int>(entry.families) << '}';
      }
      stream << "],\"references\":[";
      for (std::size_t index = 0; index < layer.references.size(); ++index) {
        const auto& reference = layer.references[index];
        if (index) stream << ',';
        stream << "{\"owner\":\"" << reference.owner.text() << "\",\"property\":\"" << escaped(reference.property)
               << "\",\"value\":" << decimal(reference.value) << '}';
      }
      stream << "],\"tracks\":[";
      for (std::size_t index = 0; index < layer.tracks.size(); ++index) {
        if (index) stream << ',';
        write_animation_track(stream, layer.tracks[index]);
      }
      stream << "]}";
    }
    stream << "\n  ],";
  }
  // Only documents with clips carry the member.
  if (!document.animation_sources().empty() || !document.animation_clips().empty() ||
      !document.retarget_maps().empty()) {
    stream << "\n  \"animation_clips\": {\"sources\":[";
    for (std::size_t source_index = 0; source_index < document.animation_sources().size(); ++source_index) {
      const auto& source = document.animation_sources()[source_index];
      if (source_index) stream << ',';
      stream << "\n    {\"id\":\"" << source.id.text() << "\",\"name\":\"" << escaped(source.name)
             << "\",\"capture_fps\":" << decimal(source.capture_fps) << ",\"range_start\":"
             << decimal(source.range_start) << ",\"range_end\":" << decimal(source.range_end);
      // Action metadata (GAME-003): always written, so a source of no character stays one.
      if (source.character) stream << ",\"character\":\"" << source.character->text() << '"';
      else stream << ",\"character\":null";
      stream << ",\"loop\":" << (source.loop ? "true" : "false") << ",\"references\":[";
      for (std::size_t index = 0; index < source.references.size(); ++index) {
        const auto& reference = source.references[index];
        if (index) stream << ',';
        stream << "{\"owner\":\"" << reference.owner.text() << "\",\"property\":\"" << escaped(reference.property)
               << "\",\"value\":" << decimal(reference.value) << '}';
      }
      stream << "],\"tracks\":[";
      for (std::size_t index = 0; index < source.tracks.size(); ++index) {
        if (index) stream << ',';
        write_animation_track(stream, source.tracks[index]);
      }
      stream << ']';
      // Drawing Layer exposures in source frames, only when the source carries some.
      if (!source.sheets.empty()) {
        stream << ",\"sheets\":[";
        for (std::size_t index = 0; index < source.sheets.size(); ++index) {
          const auto& sheet = source.sheets[index];
          if (index) stream << ',';
          stream << "{\"layer\":\"" << sheet.layer.text() << "\",\"exposures\":[";
          for (std::size_t exposure = 0; exposure < sheet.exposures.size(); ++exposure) {
            if (exposure) stream << ',';
            write_drawing_exposure(stream, sheet.exposures[exposure]);
          }
          stream << "]}";
        }
        stream << ']';
      }
      // GAME-031: the Action's events in source frames, only when the source carries some.
      if (!source.events.empty()) {
        stream << ",\"events\":[";
        for (std::size_t index = 0; index < source.events.size(); ++index) {
          const auto& event = source.events[index];
          if (index) stream << ',';
          stream << "{\"id\":\"" << event.id.text() << "\",\"name\":\"" << escaped(event.name)
                 << "\",\"frame\":" << decimal(event.frame) << ",\"integer\":" << event.integer
                 << ",\"number\":" << decimal(event.number) << ",\"text\":\"" << escaped(event.text) << "\"}";
        }
        stream << ']';
      }
      stream << '}';
    }
    stream << "],\"clips\":[";
    for (std::size_t clip_index = 0; clip_index < document.animation_clips().size(); ++clip_index) {
      const auto& clip = document.animation_clips()[clip_index];
      if (clip_index) stream << ',';
      stream << "\n    {\"id\":\"" << clip.id.text() << "\",\"source\":\"" << clip.source.text() << '"';
      if (clip.layer) stream << ",\"layer\":\"" << clip.layer->text() << '"';
      stream << ",\"root\":\"" << clip.root.text() << "\",\"bindings\":[";
      for (std::size_t index = 0; index < clip.bindings.size(); ++index) {
        if (index) stream << ',';
        stream << "{\"slot\":\"" << clip.bindings[index].slot.text() << "\",\"target\":\""
               << clip.bindings[index].target.text() << "\"}";
      }
      stream << ']';
      if (!clip.embedded.empty()) {
        stream << ",\"embedded\":[";
        for (std::size_t index = 0; index < clip.embedded.size(); ++index) {
          if (index) stream << ',';
          stream << "{\"slot\":\"" << clip.embedded[index].slot.text() << "\",\"target\":\""
                 << clip.embedded[index].target.text() << "\"}";
        }
        stream << ']';
      }
      if (clip.retarget_map) stream << ",\"retarget_map\":\"" << clip.retarget_map->text() << '"';
      if (clip.root_motion) stream << ",\"root_motion\":\"" << root_motion_name(*clip.root_motion) << '"';
      stream << ",\"cycle_start\":" << decimal(clip.cycle_start) << ",\"cycle_end\":" << decimal(clip.cycle_end)
             << ",\"origin\":" << decimal(clip.origin) << ",\"cycle_length\":" << decimal(clip.cycle_length)
             << ",\"start\":" << decimal(clip.start) << ",\"end\":" << decimal(clip.end)
             << ",\"repeat\":" << (clip.repeat ? "true" : "false") << ",\"before\":\""
             << animation_clip_policy_name(clip.before) << "\",\"after\":\"" << animation_clip_policy_name(clip.after)
             << "\",\"blend_in\":" << decimal(clip.blend_in) << ",\"blend_out\":" << decimal(clip.blend_out) << '}';
    }
    stream << ']';
    if (!document.retarget_maps().empty()) {
      stream << ",\"maps\":[";
      for (std::size_t map_index = 0; map_index < document.retarget_maps().size(); ++map_index) {
        const auto& map = document.retarget_maps()[map_index];
        if (map_index) stream << ',';
        stream << "\n    {\"id\":\"" << map.id.text() << "\",\"source\":\"" << map.source.text()
               << "\",\"target\":\"" << map.target.text() << "\",\"pairs\":[";
        for (std::size_t index = 0; index < map.pairs.size(); ++index) {
          const auto& pair = map.pairs[index];
          if (index) stream << ',';
          stream << "{\"source_chain\":\"" << pair.source_chain.text() << "\",\"target_chain\":\""
                 << pair.target_chain.text() << "\",\"transfer\":\"" << retarget_transfer_name(pair.transfer)
                 << "\",\"translation\":\"" << retarget_translation_name(pair.translation) << '"';
          if (pair.ratio) stream << ",\"ratio\":" << decimal(*pair.ratio);
          stream << '}';
        }
        stream << "],\"skipped\":[";
        for (std::size_t index = 0; index < map.skipped.size(); ++index) {
          if (index) stream << ',';
          stream << '"' << map.skipped[index].text() << '"';
        }
        stream << "],\"skip_later\":" << (map.skip_later ? "true" : "false") << ",\"root_motion\":\""
               << root_motion_name(map.root_motion) << "\",\"facing\":\"" << retarget_facing_name(map.facing) << '"';
        if (map.size_ratio) stream << ",\"size_ratio\":" << decimal(*map.size_ratio);
        stream << '}';
      }
      stream << ']';
    }
    stream << "},";
  }
  stream << "\n  \"timeline\": {\"fps\":"
         << decimal(document.timeline().fps) << ",\"start\":"
         << document.timeline().playback_start << ",\"end\":"
         << document.timeline().playback_end << ",\"shutter_angle\":"
         << decimal(document.timeline().shutter_angle) << "},\n  \"animation_tracks\": [";
  for (std::size_t track_index = 0;
       track_index < document.base_animation_tracks().size(); ++track_index) {
    const auto& track = document.base_animation_tracks()[track_index];
    if (track_index) stream << ',';
    write_animation_track(stream,track);
  }
#include "serialization_physics_encode.inc"
  // A solid tag is its owner and the fields of its solid record.
  stream << "],\n  \"solids\": [";
  for (std::size_t i = 0; i < document.solids_.size(); ++i) {
    const auto& solid = document.solids_[i];
    if (i) stream << ',';
    stream << "{\"owner\":\"" << solid.owner.text() << '"';
    bool first = false;
    write_authored_record(stream, document, AuthoredRecord::solid, solid.owner, {}, ",", first);
    stream << '}';
  }
  // A shadow catcher is its Null owner and the fields of its plane record.
  stream << "],\n  \"planes\": [";
  for (std::size_t i = 0; i < document.planes_.size(); ++i) {
    const auto& plane = document.planes_[i];
    if (i) stream << ',';
    stream << "{\"owner\":\"" << plane.owner.text() << '"';
    bool first = false;
    write_authored_record(stream, document, AuthoredRecord::plane, plane.owner, {}, ",", first);
    stream << '}';
  }
  // An area light is its Null owner and the fields of its light record.
  stream << "],\n  \"area_lights\": [";
  for (std::size_t i = 0; i < document.area_lights_.size(); ++i) {
    const auto& light = document.area_lights_[i];
    if (i) stream << ',';
    stream << "{\"owner\":\"" << light.owner.text() << '"';
    bool first = false;
    write_authored_record(stream, document, AuthoredRecord::area_light, light.owner, {}, ",", first);
    stream << '}';
  }
  // A layer's path tracer settings: the owner, the environment image reference
  // and the fields of its settings record.
  stream << "],\n  \"layers_3d\": [";
  for (std::size_t i = 0; i < document.layers_3d_.size(); ++i) {
    const auto& settings = document.layers_3d_[i];
    if (i) stream << ',';
    stream << "{\"owner\":\"" << settings.owner.text() << '"';
    if (settings.environment_image)
      stream << ",\"environment_image\":\"" << settings.environment_image->text() << '"';
    write_layer_3d_export(stream, settings.export_settings);
    bool first = false;
    write_authored_record(stream, document, AuthoredRecord::layer_3d, settings.owner, {}, ",", first);
    stream << '}';
  }
  // Constraint tags: per owner, each tag's structure and record fields, its targets
  // (structure and record fields) and the record's own Field layers.
  stream << "],\n  \"object_constraints\": [";
  for (std::size_t i = 0; i < document.object_constraints_.size(); ++i) {
    const auto& stack = document.object_constraints_[i];
    if (i) stream << ',';
    stream << "{\"owner\":\"" << stack.owner.text() << "\",\"tags\":[";
    for (std::size_t t = 0; t < stack.tags.size(); ++t) {
      const auto& tag = stack.tags[t];
      if (t) stream << ',';
      stream << "{\"id\":\"" << tag.id.text() << "\",\"name\":\"" << escaped(tag.name) << "\",\"kind\":\""
             << object_constraint_kind_name(tag.kind) << '"';
      bool first = false;
      write_authored_record(stream, document, AuthoredRecord::constraint_tag, stack.owner, {tag.id}, ",", first);
      if (constraint_kind_is_chain(tag.kind))
        stream << ",\"ik\":{\"end_bone\":\"" << tag.ik.end_bone.text() << "\",\"end_target\":\""
               << tag.ik.end_target.text() << "\",\"bend_target\":\"" << tag.ik.bend_target.text() << "\"}";
      stream << ",\"targets\":[";
      for (std::size_t n = 0; n < tag.targets.size(); ++n) {
        const auto& target = tag.targets[n];
        if (n) stream << ',';
        stream << "{\"id\":\"" << target.id.text() << "\",\"object\":\"" << target.object.text() << '"';
        if (!target.selection.empty()) stream << ",\"selection\":\"" << target.selection.text() << '"';
        if (target.pin)
          stream << ",\"pin\":{\"part\":\"" << target.pin->part.text() << "\",\"x\":" << decimal(target.pin->point.x)
                 << ",\"y\":" << decimal(target.pin->point.y) << '}';
        encode_constraint_track(stream, target);
        bool first_target = false;
        write_authored_record(stream, document, AuthoredRecord::constraint_target, stack.owner, {tag.id, target.id}, ",",
                              first_target);
        stream << '}';
      }
      stream << "]}";
    }
    stream << "],\"fields\":";
    write_field_assignments(stream, document, stack.owner, stack.fields);
    stream << '}';
  }
  stream << "\n  ]";
  if (!document.motion_tracking.all().empty()) stream << ",\n  \"motion_tracking\":" << encode_motion_trackers(document);
  if (!document.custom_properties.all().empty())
    stream << ",\n  \"custom_properties\":" << encode_custom_properties(document);
  stream << encode_rig_records(document);
  stream << "\n}\n";
}

} // namespace vecto::core
