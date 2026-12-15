#include "vecto/core/graph_shader.hpp"
#include "saved_pixel_selection_codec.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/document_codec.hpp"
#include "document_view_settings_codec.hpp"
#include "layer_3d_export_codec.hpp"
#include "authored_records.hpp"
#include "audio_fx_codec.hpp"
#include "spectral_refraction_codec.hpp"
#include "lens_flare_codec.hpp"
#include "motion_tracking_codec.hpp"
#include "object_constraint_track_codec.hpp"
#include "custom_property_codec.hpp"
#include "document_color_decode.hpp"
#include "surface_material_codec.hpp"
#include "vecto/core/surface_material.hpp"
#include "rig_pose_codec.hpp"
#include "group_geometry_codec.hpp"
#include "serialization_json_value.hpp"
#include "paint_field_tile_codec.hpp"
#include "paint_layer_tile_codec.hpp"
#include "project_paint.hpp"
#include "icc_profile_codec.hpp"
#include "data_source_codec.hpp"
#include "vecto/core/modifier_input.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include "vecto/core/mobius_deformer.hpp"
#include "vecto/core/julia_deformer.hpp"
#include "vecto/core/grid_snap_deformer.hpp"
#include "vecto/core/inflate_deformer.hpp"
#include "vecto/core/angle_snap_deformer.hpp"
#include "vecto/core/spirograph_deformer.hpp"
#include "vecto/core/rig_binding_weights.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/graph_profiles.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/node_graph_primitives.hpp"
#include "vecto/core/particle_physics.hpp"
#include "vecto/core/text_typography.hpp"
#include "vecto/core/layout_channels.hpp"
#include "vecto/core/stroke_animation.hpp"
#include "vecto/core/transform_prefix.hpp"
#include <charconv>
#include <cmath>
#include "vecto/core/brush_image_codec.hpp"
#include <limits>
#include <map>
#include <memory>
#include <set>
#include "vecto/core/cmyk_conversion.hpp"
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <unordered_set>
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
#include "vecto/core/solid_color.hpp"
#include "vecto/core/solid_intent.hpp"
#include "vecto/core/swatch.hpp"
#include "vecto/core/attachment.hpp"
#ifdef _WIN32
#include <windows.h>
#endif
namespace vecto::core {
namespace {
#include "serialization_json.hpp"
#include "serialization_color_remap.inc"
bool expect_kind(const Json *value, Json::Kind kind, std::string_view label, std::string &error) {
  if (value == nullptr || value->kind != kind) {
    error = std::string(label) + " has the wrong type or is absent";
    return false;
  }
  return true;
}
bool read_number(const Json &object, std::string_view key, double &output, std::string &error) {
  const auto *value = object.member(key);
  if (!expect_kind(value, Json::Kind::number, key, error) ||
      !is_finite(value->number)) {
    return false;
  }
  output = value->number;
  return true;
}
bool portable_font_axis(double value) noexcept {
  return value >= 1.0 && value <= 1000.0 && std::floor(value) == value;
}
bool serialized_size_offset(double value) noexcept {
  return value >= 0.0 && std::floor(value) == value &&
         value < std::ldexp(1.0, std::numeric_limits<std::size_t>::digits);
}
bool read_bool(const Json &object, std::string_view key, bool &output, std::string &error) {
  const auto *value = object.member(key);
  if (!expect_kind(value, Json::Kind::boolean, key, error))
    return false;
  output = value->boolean;
  return true;
}
bool read_string(const Json &object, std::string_view key, std::string &output, std::string &error) {
  const auto *value = object.member(key);
  if (!expect_kind(value, Json::Kind::string, key, error))
    return false;
  output = value->string;
  return true;
}
bool read_string(const Json& object, std::string_view key, Uuid& output, std::string& error) {
  std::string text;
  if (!read_string(object, key, text, error)) return false;
  output = Uuid{text};
  return true;
}
// policy:working:editing-profile:config; only the editing profile varies.
bool read_color_policy(const Json& root, ColorProfile& profile, std::string& error) {
  std::string policy;
  constexpr std::string_view prefix = "linear-rgb-v1:linear-srgb:", suffix = ":vecto-srgb-v1";
  if (!read_string(root, "color_policy", policy, error) || !policy.starts_with(prefix) ||
      !policy.ends_with(suffix) || policy.size() < prefix.size() + suffix.size())
    return false;
  const auto parsed = parse_color_profile(std::string_view(policy).substr(
      prefix.size(), policy.size() - prefix.size() - suffix.size()));
  if (!parsed) return false;
  profile = *parsed;
  std::string config_hash;
  if (!read_string(root,"color_config_sha256",config_hash,error) ||
      config_hash != DocumentColorIntent{}.config_sha256)
    return false;
  return true;
}
#include "serialization_output_decode.inc"
#include "serialization_icc_profiles_decode.inc"
#include "serialization_render_settings_decode.inc"
#include "serialization_authored_records_decode.inc"
// [start, end, drawing] and an optional tween {id, ease_out, ease_in, step}.
std::optional<DrawingExposure> read_drawing_exposure(const Json& entry) {
  if (entry.kind != Json::Kind::array || entry.array.size() < 3 || entry.array.size() > 4 ||
      entry.array[0].kind != Json::Kind::number || entry.array[1].kind != Json::Kind::number ||
      entry.array[2].kind != Json::Kind::string)
    return std::nullopt;
  const auto frame = [](double v) { return std::isfinite(v) && std::floor(v) == v && std::abs(v) <= kDrawingFrameLimit; };
  if (!frame(entry.array[0].number) || !frame(entry.array[1].number)) return std::nullopt;
  DrawingExposure exposure{std::int32_t(entry.array[0].number), std::int32_t(entry.array[1].number),
                           Uuid{entry.array[2].string}};
  if (entry.array.size() == 4) {
    const auto& value = entry.array[3];
    const auto* id = value.kind == Json::Kind::object ? value.member("id") : nullptr;
    const auto* step = value.kind == Json::Kind::object ? value.member("step") : nullptr;
    auto& tween = exposure.tween.emplace();
    for (const auto& [key, target] : {std::pair{"easing_layer", &tween.easing_layer}, std::pair{"easing_source", &tween.easing_source}})
      if (const auto* link = value.member(key)) { if (link->kind != Json::Kind::string) return std::nullopt; *target = Uuid{link->string}; }
    std::string error;
    if (!id || id->kind != Json::Kind::string || !step || step->kind != Json::Kind::number ||
        std::floor(step->number) != step->number || step->number < 1 || step->number > kMaximumTweenStep ||
        !read_number(value, "ease_out", tween.ease_out, error) || !read_number(value, "ease_in", tween.ease_in, error))
      return std::nullopt;
    tween.id = Uuid{id->string};
    tween.step = std::int32_t(step->number);
  }
  return exposure;
}

ActionResult invalid(std::string error) {
  return {false, "invalid .vecto document: " + error};
}
#include "serialization_layout_decode.inc"
#include "serialization_editorial_decode.inc"
#include "serialization_group_decode.inc"
#include "serialization_node_graph_decode.inc"
} // namespace
ActionResult DocumentCodec::decode(std::string_view text, Document &output, DocumentViewSettings *view_settings) {
  Json root;
  std::string error;
  if (!JsonParser(text).parse(root, error))
    return invalid(error);
  if (root.kind != Json::Kind::object)
    return invalid("root must be an object");
  DocumentViewSettings decoded_view;
  if (!read_document_view_settings(root.member("view_settings"), decoded_view, error)) return invalid(error);
  double schema{};
  if (!read_number(root, "schema_version", schema, error) ||
      (schema < 65 || schema > Document::schema_version) ||
      std::floor(schema) != schema)
    return invalid(error.empty() ? "unsupported schema_version" : error);
  ColorProfile color_profile{};
  if (!read_color_policy(root,color_profile,error)) return invalid("unsupported or missing managed color policy/config identity");
  IccProfileTable icc_profiles;
  if (!read_icc_profiles(root, icc_profiles, error)) return invalid(error.empty() ? "Invalid ICC profile resources" : error);
  const IccProfileScope icc_scope(icc_profiles);
  Document decoded(false);
  decoded.color_profile_ = color_profile;
  if (!read_proof_setup(root, decoded.proof_setup_.write(), error) ||
      !read_cmyk_profile(root, decoded.cmyk_profile_.write(), error)) return invalid(error);
  // Optional named modes; absent keeps the target's default.
  const auto read_mode = [&](const Json& from, const char* key, auto parse, auto& target) {
    std::string name;
    if (!from.member(key)) return true;
    if (!read_string(from, key, name, error)) return false;
    const auto parsed = parse(name);
    if (parsed) target = *parsed; else error = std::string("unsupported ") + key;
    return parsed.has_value();
  };
  if (!read_mode(root, "blend_mode_space", parse_blend_mode_space, decoded.blend_mode_space_) ||
      !read_mode(root, "rendering_space", parse_rendering_space, decoded.rendering_space_) ||
      !read_mode(root, "compositing_precision", parse_compositing_precision, decoded.compositing_precision_))
    return invalid(error);
  if (!read_string(root, "document_id", decoded.id_, error) ||
      !is_uuid_v7(decoded.id_.text())) {
    return invalid(error.empty() ? "document_id must be UUIDv7" : error);
  }
  if (root.member("artboard_columns")) {
    double columns{};
    if (!read_number(root, "artboard_columns", columns, error) || std::floor(columns) != columns ||
        columns < 1 || columns > kMaximumArtboardColumns)
      return invalid(error.empty() ? "artboard_columns must be a whole number from 1 to 64" : error);
    decoded.artboard_columns_ = std::int32_t(columns);
  }
  const auto *artboards = root.member("artboards");
  if (!expect_kind(artboards, Json::Kind::array, "artboards", error) ||
      artboards->array.empty()) {
    return invalid(error.empty() ? "document requires at least one artboard"
                                 : error);
  }
  std::set<std::string> identities{decoded.id_.text()};
  // Every profile writes its points' fields as profile point records do; a profile
  // its owner carries also stores them through its records (read_record_profile).
  // Point ids are document-unique UUIDv7s, except in brush curves, whose default
  // ids are shared by every brush.
  const auto read_profile = [&](const Json* encoded, std::vector<SplineProfilePoint>& profile,
                                bool unique_ids = true) {
    if (!expect_kind(encoded, Json::Kind::array, "spline profile", error)) return false;
    for (const auto& item : encoded->array) {
      SplineProfilePoint point;
      if (item.kind != Json::Kind::object || !read_string(item, "id", point.id, error) ||
          (unique_ids && (!is_uuid_v7(point.id.text()) || !identities.insert(point.id.text()).second))) return false;
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH) if (!read_number(item, ID, point.MEMBER, error)) return false;
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
      if (!read_bool(item, "tangents_linked", point.tangents_linked, error)) return false;
      profile.push_back(std::move(point));
    }
    return true;
  };
  const auto read_noise = [&](const Json* encoded, ScalarNoiseSettings& noise) {
    noise.remap.clear();
    if (!expect_kind(encoded, Json::Kind::object, "scalar noise", error)) return false;
    const auto field = [&]<class T>(std::string_view name, T& value, double low, double high) {
      if constexpr (std::is_same_v<T, bool>) return read_bool(*encoded, name, value, error);
      else {
        double number{};
        if (!read_number(*encoded, name, number, error) || !is_finite(number) || number < low || number > high) return false;
        if constexpr (std::is_integral_v<T> || std::is_enum_v<T>)
          if (std::floor(number) != number) return false;
        value = static_cast<T>(number); return true;
      }
    };
#define NOISE_FIELD(MEMBER,LOW,HIGH) if(!field(#MEMBER,noise.MEMBER,LOW,HIGH))return false;
#include "vecto/core/noise_animation_fields.inc"
#include "vecto/core/property_graph_node_kind.hpp"
#undef NOISE_FIELD
    return read_profile(encoded->member("remap"), noise.remap) && valid_scalar_noise_settings(noise);
  };
  for (const auto &artboard_json : artboards->array) {
    if (artboard_json.kind != Json::Kind::object)
      return invalid("artboard must be an object");
    ArtboardIntent artboard;
    if (!read_string(artboard_json, "id", artboard.id, error) ||
        !read_string(artboard_json, "name", artboard.name, error) ||
        !read_number(artboard_json, "width", artboard.width, error) ||
        !read_number(artboard_json, "height", artboard.height, error) ||
        artboard.width <= 0.0 || artboard.height <= 0.0 ||
        !is_uuid_v7(artboard.id.text()) ||
        !identities.insert(artboard.id.text()).second) {
      return invalid(error.empty()
                         ? "artboard id must be unique UUIDv7 and size positive"
                         : error);
    }
    std::string background;
    if (!read_string(artboard_json, "background", background, error))
      return invalid(error);
    const auto background_color = decoded_color(background);
    if (!background_color)
      return invalid("artboard background must be a hex color");
    artboard.background = *background_color;
    if(schema>=78 && !read_bool(artboard_json,"transparent_background",artboard.transparent_background,error))
      return invalid(error);
    std::string visibility;
    double locks{};
    if (!read_string(artboard_json, "visibility", visibility, error) ||
        !read_number(artboard_json, "locks", locks, error) || locks < 0.0 ||
        locks > 15.0 || std::floor(locks) != locks) {
      return invalid(error.empty() ? "artboard visibility/locks invalid"
                                   : error);
    }
    const auto parsed = parse_visibility(visibility);
    if (!parsed || *parsed == Visibility::inherit)
      return invalid("artboard visibility must be on or off");
    artboard.visibility = *parsed;
    artboard.locks.bits = static_cast<std::uint8_t>(locks);
    if (artboard_json.member("seamless")) {
      std::string seamless;
      if (!read_string(artboard_json, "seamless", seamless, error)) return invalid(error);
      const auto mode = parse_artboard_seamless(seamless);
      if (!mode) return invalid("artboard seamless must be off, both, horizontal or vertical");
      artboard.seamless = *mode;
    }
    if (!read_artboard_timeline(artboard_json, artboard.timeline, error, schema))
      return invalid(error.empty() ? "artboard timeline is invalid" : error);
    if ((schema >= 76 || artboard_json.member("output_preset")) &&
        !read_output_preset(artboard_json.member("output_preset"), artboard, error, schema<78))
      return invalid(error);
#include "artboard_settings_decode.inc"
    if (const auto* audio = artboard_json.member("audio_output")) {
      if (!read_bool(*audio, "limiter", artboard.audio_output.limiter, error) ||
          !read_number(*audio, "ceiling_db", artboard.audio_output.ceiling_db, error) ||
          !valid_artboard_audio(artboard.audio_output)) return invalid("Invalid artboard audio output");
    }
    if (!read_bool(artboard_json, "batch_selected", artboard.batch_selected, error) ||
        !read_render_settings(artboard_json.member("render_settings"), artboard, error))
      return invalid(error.empty() ? "Invalid artboard render settings" : error);
    const auto *artboard_properties = artboard_json.member("properties");
    if (artboard_json.member("output_camera")) {
      artboard.output_camera.emplace();
      if (!read_string(artboard_json, "output_camera", *artboard.output_camera, error)) return invalid(error);
    }
    if (!expect_kind(artboard_properties, Json::Kind::object,
                     "artboard properties", error) ||
        !read_plain_transform(*artboard_properties, artboard.transform, error))
      return invalid(error);
    const auto *children = artboard_json.member("children");
    if (!expect_kind(children, Json::Kind::array, "children", error))
      return invalid(error);
    for (const auto &child : children->array) {
      if (child.kind != Json::Kind::string)
        return invalid("artboard child id must be a string");
      artboard.children.push_back(Uuid{child.string});
    }
    if (!read_editorial(artboard_json, artboard.editorial, error)) return invalid("Invalid editorial sequence: " + error);
    if (artboard_json.member("markers") && !read_editorial_markers(artboard_json, artboard.markers, error))
      return invalid("Invalid artboard markers: " + error);
    decoded.artboards_.push_back(std::move(artboard));
  }
  const auto *nodes = root.member("nodes");
  if (!expect_kind(nodes, Json::Kind::array, "nodes", error))
    return invalid(error);
  std::vector<PendingRecord> records;
  // Queues the profile point records of the points read from `encoded` from `first` on.
  const auto queue_profile_points = [&](const Json* encoded, const std::vector<SplineProfilePoint>& profile,
                                        std::size_t first, const Uuid& owner, std::string_view pattern,
                                        std::array<Uuid, 3> ids, std::uint32_t index) {
    const auto fields = profile_point_fields(pattern);
    if (fields.empty()) return;
    const auto slot = static_cast<std::size_t>(std::ranges::count(pattern, '*')) - 1;
    for (std::size_t point = first; point < profile.size(); ++point) {
      ids[slot] = profile[point].id;
      records.push_back({AuthoredRecord::profile_point, owner, ids, &encoded->array[point - first], index, fields});
    }
  };
  // A profile whose point pattern is `pattern` ("profile.remap.point.*."); the point
  // id follows the leading `ids`. Its points are read with their fields, and a
  // profile its owner carries stores them again through its profile point records.
  const auto read_record_profile = [&](const Json* encoded, std::vector<SplineProfilePoint>& profile,
                                       const Uuid& owner, std::string_view pattern, std::array<Uuid, 3> ids = {},
                                       std::uint32_t index = 0, bool unique_ids = true) {
    const auto first = profile.size();
    if (!read_profile(encoded, profile, unique_ids)) return false;
    queue_profile_points(encoded, profile, first, owner, pattern, ids, index);
    return true;
  };
#include "serialization_field_layers_decode.inc"
  // Primitive Field layers are written only when present.
  const auto read_shape_fields = [&](const Json& node, auto& shape) {
    const auto* layers = node.member("field_assignments");
    return !layers || read_field_assignments(layers, shape.field_assignments, shape.id);
  };
  // A scalar noise owned by `owner`: its channels are fields of the noise record;
  // the remap profile (with point pattern `remap`, empty when the remap has no
  // descriptors) and a force's use_w are read here.
  const auto read_owned_noise = [&](const Json* encoded, ScalarNoiseSettings& noise, AuthoredRecord record,
                                    const Uuid& owner, std::string_view remap = {}, std::array<Uuid, 3> ids = {}) {
    noise.remap.clear();
    if (!expect_kind(encoded, Json::Kind::object, "scalar noise", error) ||
        (record == AuthoredRecord::force_noise && !read_bool(*encoded, "use_w", noise.use_w, error)))
      return false;
    records.push_back({record, owner, ids, encoded});
    return read_record_profile(encoded->member("remap"), noise.remap, owner, remap, ids);
  };
  // A sampled gradient's raw stops (fills, strokes and FX ramps).
  const auto read_gradient_sampling = [&](const Json& material,
      std::optional<SampledGradientIntent>& result) -> bool {
    const auto* sampling = material.member("sampling");
    if (!sampling || sampling->kind == Json::Kind::null) return true;
    if (sampling->kind != Json::Kind::object) return false;
    double color_count{};
    const auto* raw_stops = sampling->member("raw_stops");
    if (!read_number(*sampling, "color_count", color_count, error) ||
        color_count < 2.0 || color_count > 256.0 || std::floor(color_count) != color_count ||
        !expect_kind(raw_stops, Json::Kind::array, "sampled gradient raw stops", error) ||
        raw_stops->array.size() < 2U || raw_stops->array.size() > 1024U ||
        color_count > raw_stops->array.size()) return false;
    SampledGradientIntent decoded;
    decoded.color_count = static_cast<std::uint16_t>(color_count);
    for (const auto& sample_json : raw_stops->array) {
      GradientSample sample;
      std::string color;
      if (sample_json.kind != Json::Kind::object ||
          !read_number(sample_json, "offset", sample.offset, error) ||
          !read_string(sample_json, "color", color, error)) return false;
      const auto parsed = decoded_color(color);
      if (!parsed) return false;
      sample.color = *parsed;
      decoded.raw_stops.push_back(sample);
    }
    result = std::move(decoded);
    return true;
  };
  // Rasterize fills of graph FX members, read once entries can be (after
  // serialization_appearance_decode.inc defines read_entry).
  struct PendingRasterize final { Uuid owner, effect; const Json* entries; };
  std::vector<PendingRasterize> pending_rasterize;
  // Graphs other than an object's carry no FX of their own.
  const auto no_graph_effects = [](const Json& item, NodeGraphTag&, const Uuid*) { return !item.member("effects"); };
  const auto no_node_fields = [](const Json& record, PropertyGraphNode&, const Uuid*) { return !record.member("field_layers"); };
  // One effect entry: a Style definition's (owner = the definition, `position` its index,
  // the binding index of its records) or an object graph's FX node member (owner = the
  // object, docs/features/procedural-materials.md section 4.2), whose id is already its
  // node's identity.
  const auto read_effect = [&](const Json& effect_json, EffectEntry& effect, const Uuid& owner,
                               std::uint32_t position, bool identity) -> ActionResult {
    if (effect_json.kind != Json::Kind::object)
      return invalid("Style effect must be an object");
    double version{};
    if (!read_string(effect_json, "id", effect.id, error) ||
        !is_uuid_v7(effect.id.text()) ||
        (identity && !identities.insert(effect.id.text()).second) ||
        !read_string(effect_json, "type", effect.type_discriminator, error) ||
        !read_number(effect_json, "version", version, error) ||
        version < 1.0 || version > 4294967295.0 ||
        std::floor(version) != version ||
        !read_field_assignments(effect_json.member("fields"), effect.fields, owner, &effect.id, position) ||
        !read_string(effect_json, "opaque_payload", effect.opaque_payload, error))
      return invalid(error.empty() ? "Style effect is invalid" : error);
    effect.version = static_cast<std::uint32_t>(version);
    effect.type = parse_effect_type(effect.type_discriminator);
#include "serialization_effect_decode.inc"
    if (effect.type != EffectType::unknown) effect.opaque_payload.clear();
    return {true, {}};
  };
  // An object graph's FX node members (none elsewhere).
  const auto read_graph_effects = [&](const Json& item, NodeGraphTag& graph, const Uuid* owner) {
    const auto* encoded = item.member("effects");
    if (!encoded) return true;
    if (!owner || encoded->kind != Json::Kind::array) return false;
    auto& effects = graph.effects.write();
    // A graph's FX are identified with their object (copies share nested ids), so their nested
    // identities (lights, ramp stops, elements) are unique within the graph only.
    decltype(identities) document_identities;
    std::swap(identities, document_identities);
    bool read = true;
    for (const auto& effect_json : encoded->array) {
      EffectEntry effect;
      if (!(read = read_effect(effect_json, effect, *owner, kNoEffectDefinitionHint, false).ok)) break;
      effects.push_back(std::move(effect));
    }
    std::swap(identities, document_identities);
    return read;
  };
  // A graph Primitive node's Fields list (graph_node_fields.hpp). Graph copies share layer ids,
  // so they are unique within the node only.
  const auto read_graph_node_fields = [&](const Json& record, PropertyGraphNode& node, const Uuid* owner) {
    const auto* encoded = record.member("field_layers");
    if (!encoded) return true;
    if (!owner) return false;
    std::vector<FieldAssignment> layers;
    decltype(identities) document_identities;
    std::swap(identities, document_identities);
    const bool read = read_field_assignments(encoded, layers, *owner, &node.id, 0, false, true);
    std::swap(identities, document_identities);
    if (read) node.field_layers = std::move(layers);
    return read;
  };
  // The members of the nodes inside a Node Group belong to its definition.
  const auto read_group_effects = [&](const Json& item, NodeGraphTag& graph, const Uuid*) {
    return read_graph_effects(item, graph, &graph.id);
  };
  if (root.member("node_groups") &&
      !read_node_graphs(root, decoded.node_groups_.write(), identities, error, records, nullptr, read_record_profile,
                        read_owned_noise, read_group_effects, no_node_fields, "node_groups"))
    return invalid(error);
  auto read_common = [&](const Json &node, auto &value) -> bool {
    double locks{};
    if (!read_string(node, "id", value.id, error) ||
        !read_string(node, "name", value.name, error) ||
        !is_uuid_v7(value.id.text()) || !identities.insert(value.id.text()).second ||
        !read_number(node, "locks", locks, error) || locks < 0.0 ||
        locks > 31.0 || std::floor(locks) != locks ||
        (node.member("fill_reference") && !read_bool(node, "fill_reference", value.fill_reference, error)) ||
        (node.member("guide") && !read_bool(node, "guide", value.guide, error)) ||
        !read_mode(node, "precision", parse_compositing_precision, value.precision))
      return false;
    value.locks.bits = static_cast<std::uint8_t>(locks);
    if constexpr (requires { value.input; })
      if (!read_input_rows(node, value.input, value.id, records, error)) return false;
    if (!read_node_graphs(node, value.node_graphs, identities, error, records, &value.id, read_record_profile,
                          read_owned_noise, read_graph_effects, read_graph_node_fields)) return false;
    const auto *parent = node.member("parent");
    if (!parent) {
      error = "node parent is absent";
      return false;
    }
    if (parent->kind == Json::Kind::string)
      value.parent = Uuid{parent->string};
    else if (parent->kind != Json::Kind::null) {
      error = "node parent has wrong type";
      return false;
    }
    const auto *properties = node.member("properties");
    if (!expect_kind(properties, Json::Kind::object, "node properties", error) ||
        !read_transform_state(*properties, value.transform, value.id, records, error)) return false;
    records.push_back({node_record<std::remove_cvref_t<decltype(value)>>(), value.id, {}, properties});
    if (const auto* item = properties->member("layout_item")) {
      value.layout_item.initialized = true;
      if (!read_layout_item(*item, value.layout_item, value.id, records, error)) return false;
    }
    return true;
  };
  auto read_children = [&](const Json &node,
                           std::vector<Uuid> &output_children) -> bool {
    const auto *children = node.member("children");
    if (!expect_kind(children, Json::Kind::array, "node children", error))
      return false;
    for (const auto &child : children->array) {
      if (child.kind != Json::Kind::string) {
        error = "node child id must be a string";
        return false;
      }
      output_children.push_back(Uuid{child.string});
    }
    return true;
  };
#include "serialization_effector_assignment_decode.inc"
  for (const auto &node : nodes->array) {
    if (node.kind != Json::Kind::object)
      return invalid("node must be an object");
    std::string type;
    if (!read_string(node, "type", type, error))
      return invalid(error);
    if (type == "force") {
#include "serialization_force_decode.inc"
      } else if (type == "hinge") {
#include "serialization_hinge_decode.inc"
#include "serialization_text_deformer_decode.inc"
    } else if (type == "boolean") {
      BooleanIntent value;
      if (!read_common(node, value) || !read_children(node, value.children))
        return invalid(error);
      // The mode and winding rule are fields of the record.
      decoded.append(decoded.booleans_, std::move(value));
    } else if (type == "mask" && schema >= 156) {
      // Source and settings are fields of the record; the component and link are structural.
      MaskObjectIntent value;
      if (!read_common(node, value) || !read_children(node, value.children)) return invalid(error);
      for (auto [key, target] : {std::pair{"component", &value.component}, std::pair{"link", &value.link}}) {
        const auto* member = node.member(key);
        if (!member || (member->kind != Json::Kind::string && member->kind != Json::Kind::null))
          return invalid("Invalid mask reference");
        if (member->kind == Json::Kind::string) *target = Uuid{member->string};
      }
      const auto* anchor = node.member("anchor");
      if (!expect_kind(anchor, Json::Kind::array, "mask anchor", error) || anchor->array.size() != 6 ||
          !std::ranges::all_of(anchor->array, [](const Json& n) { return n.kind == Json::Kind::number; }))
        return invalid("Invalid mask anchor");
      const auto& a = anchor->array;
      value.anchor = {a[0].number, a[1].number, a[2].number, a[3].number, a[4].number, a[5].number};
      decoded.append(decoded.masks_, std::move(value));
#include "serialization_effector_field_decode.inc"
#include "serialization_generate_decode.inc"
#include "serialization_primitive_decode.inc"
#include "serialization_path_decode.inc"
#include "serialization_image_decode.inc"
#include "serialization_paint_layer_decode.inc"
#include "serialization_point_sources_decode.inc"
    } else if (type == "blend") {
#include "serialization_blend_decode.inc"
    } else if (type == "camera" || type == "artboard-instance" || type == "layout" || type == "group" || (type == "filter-layer" && schema >= 89) ||
               (type == "drawing-layer" && schema >= 147) || (type == "bone" && schema >= 148)) {
      GroupIntent value;
      if (!read_editorial(node, value.editorial, error)) return invalid("Invalid editorial track: " + error);
      if (!read_common(node, value) || !read_children(node, value.children))
        return invalid(error);
#include "serialization_composition_decode.inc"
        // Lens values are fields of the object record; a camera is always spatial.
        if (type == "camera") {
          value.camera.emplace();
          value.transform.spatial.enabled = true;
        }
#include "serialization_alembic_decode.inc"
      // The application is a field of the group record.
      if (type == "filter-layer") value.filter_layer.emplace();
      if (type == "layout") {
        value.layout.emplace();
        if (!read_layout(node.member("layout"), *value.layout, value.id, records, error) ||
            !read_field_assignments(node.member("layout_fields"), value.layout_fields, value.id)) return invalid(error);
      }
      if (const auto* r = node.member("recording")) {
        value.recording.emplace(); auto& overlay = *value.recording; std::string kind;
        if (!read_string(*r, "video", overlay.video, error) || !read_string(*r, "kind", kind, error) ||
            (kind != "cursor" && kind != "clicks")) return invalid("Invalid recording overlay");
        overlay.kind = kind == "cursor" ? RecordingOverlayKind::cursor : RecordingOverlayKind::clicks;
#include "serialization_recording_decode.inc"
      }
      if (const auto* p = node.member("perspective")) {
#include "serialization_perspective_decode.inc"
      }
      if (!read_group_geometry(node, value, error)) return invalid(error);
      if (value.particles_3d && !value.layout && node.member("layout_fields") &&
          !read_field_assignments(node.member("layout_fields"), value.layout_fields, value.id)) return invalid(error);
#include "serialization_drawing_sheet_decode.inc"
#include "serialization_bone_decode.inc"
      decoded.append(decoded.groups_, std::move(value));
    } else if (type == "instance") {
#include "serialization_instance_decode.inc"
    } else
      return invalid("unsupported node type");
  }
#include "serialization_appearance_decode.inc"
  for (const auto& pending : pending_rasterize) {
    auto* effects = mutable_effect_list_of(decoded, pending.owner, pending.effect);
    if (!effects) return invalid("Rasterize node lost its fills");
    const auto member = std::ranges::find(*effects, pending.effect, &EffectEntry::id);
    if (member == effects->end()) return invalid("Rasterize node lost its fills");
    for (const auto& entry_json : pending.entries->array) {
      AppearanceEntry entry;
      if (!read_entry(entry_json, entry, pending.owner) || !identities.insert(entry.id.text()).second)
        return invalid(error.empty() ? "Rasterize fill is invalid or duplicated" : error);
      member->rasterize_appearance.push_back(std::move(entry));
    }
  }
  const auto *definitions = root.member("style_definitions");
  if (!expect_kind(definitions, Json::Kind::array, "style_definitions",
                   error))
    return invalid(error);
  for (const auto &definition_json : definitions->array) {
    if (definition_json.kind != Json::Kind::object)
      return invalid("Style definition must be an object");
    StyleDefinitionIntent definition;
    if (!read_string(definition_json, "id", definition.id, error) ||
        !read_string(definition_json, "name", definition.name, error) ||
        !is_uuid_v7(definition.id.text()) ||
        !identities.insert(definition.id.text()).second)
      return invalid(error.empty()
                         ? "Style definition ID is invalid or duplicated"
                         : error);
    const auto *entries = definition_json.member("entries");
    if (!expect_kind(entries, Json::Kind::array, "Style entries", error))
      return invalid(error);
    for (const auto &entry_json : entries->array) {
      AppearanceEntry entry;
      if (!read_entry(entry_json, entry, definition.id,
                      static_cast<std::uint32_t>(decoded.style_definitions_.size())) ||
          !identities.insert(entry.id.text()).second)
        return invalid(error.empty() ? "Style entry is invalid or duplicated"
                                     : error);
      definition.entries.push_back(std::move(entry));
    }
    const auto *effects = definition_json.member("effects");
    if (!expect_kind(effects, Json::Kind::array, "Style effects", error))
      return invalid(error);
    for (const auto &effect_json : effects->array) {
      EffectEntry effect;
      if (auto read = read_effect(effect_json, effect, definition.id,
                                  static_cast<std::uint32_t>(decoded.style_definitions_.size()), true);
          !read.ok)
        return read;
      definition.effects.push_back(std::move(effect));
    }
    if (!read_audio_fx(definition_json, definition.audio_fx, error, [&](const Json& item, AudioEffect& effect) {
      // An effect without Field assignments may omit them, like other Field owners.
      const auto* fields = item.member("fields");
      return !fields || read_field_assignments(fields, effect.fields, definition.id, &effect.id,
                                               static_cast<std::uint32_t>(decoded.style_definitions_.size()));
    })) return invalid(error);
    decoded.style_definitions_.push_back(std::move(definition));
  }
  const auto *appearances = root.member("appearances");
  if (!expect_kind(appearances, Json::Kind::array, "appearances", error))
    return invalid(error);
  std::set<std::string> appearance_owners;
  for (const auto &appearance_json : appearances->array) {
    if (appearance_json.kind != Json::Kind::object)
      return invalid("appearance must be an object");
    ObjectAppearanceIntent appearance;
    if (!read_string(appearance_json, "owner", appearance.owner,
                     error) ||
        !decoded.contains_node(appearance.owner) ||
        !appearance_owners.insert(appearance.owner.text()).second)
      return invalid(error.empty()
                         ? "appearance owner is invalid or duplicated"
                         : error);
    const auto *base = appearance_json.member("base_entries");
    const auto *tags = appearance_json.member("style_tags");
    if (!expect_kind(base, Json::Kind::array, "base_entries", error) ||
        !expect_kind(tags, Json::Kind::array, "style_tags", error))
      return invalid(error);
    std::set<std::string> local_entries;
    for (const auto &entry_json : base->array) {
      AppearanceEntry entry;
      if (!read_entry(entry_json, entry, appearance.owner) ||
          !local_entries.insert(entry.id.text()).second)
        return invalid(error.empty()
                           ? "base appearance entry is invalid or duplicated"
                           : error);
      if (!identities.insert(entry.id.text()).second)
        return invalid(
            "base appearance entry ID collides with another intent ID");
      appearance.base_entries.push_back(std::move(entry));
    }
    for (const auto &tag_json : tags->array) {
      if (tag_json.kind != Json::Kind::object)
        return invalid("Style tag must be an object");
      StyleTagIntent tag;
      tag.owner = appearance.owner;
      const auto *enabled = tag_json.member("enabled");
      if (!read_string(tag_json, "id", tag.id, error) ||
          !read_string(tag_json, "definition", tag.definition, error) ||
          !is_uuid_v7(tag.id.text()) || !is_uuid_v7(tag.definition.text()) ||
          !identities.insert(tag.id.text()).second ||
          !expect_kind(enabled, Json::Kind::boolean, "Style tag enabled",
                       error))
        return invalid(error.empty() ? "Style tag is invalid or duplicated"
                                     : error);
      tag.enabled = enabled->boolean;
      if (!decoded.appearance.find_style_definition(tag.definition))
        tag.enabled = false;
      appearance.style_tags.push_back(tag.id);
      decoded.style_tags_.push_back(std::move(tag));
    }
    decoded.append(decoded.appearances_, std::move(appearance));
  }
#include "serialization_swatches_decode.inc"
#include "serialization_references_decode.inc"
  {
    std::vector<DataSourceIntent> sources;
    if (!read_data_sources(root, sources, error)) return invalid(error);
    if (!sources.empty()) decoded.data_sources_ = std::move(sources);
  }
  if (const auto* overwrite = root.member("overwrite_sequences_without_asking")) {
    if (overwrite->kind != Json::Kind::boolean) return invalid("Invalid overwrite confirmation choice");
    decoded.overwrite_sequences_without_asking_ = overwrite->boolean;
  }
  if (const auto* saved = root.member("saved_pixel_selections")) {
    std::vector<SavedPixelSelection> selections;
    if (!decode_saved_pixel_selections(*saved, selections)) return invalid("Invalid saved selections");
    decoded.saved_pixel_selections_ = std::move(selections);
  }
#include "serialization_animation_decode.inc"
  // A Material's graph (shader-graph.md 14): one graph owned by the Material.
  const auto read_material_graph = [&](const Json& item, SurfaceMaterial& material) {
    std::vector<NodeGraphTag> graphs;
    std::set<std::string> graph_identities;
    if (!read_node_graphs(item, graphs, graph_identities, error, records, &material.id, read_record_profile,
                          read_owned_noise, no_graph_effects, no_node_fields, "graph") || graphs.size() != 1 ||
        !valid_material_graph(graphs.front())) return false;
    material.graph = std::move(graphs.front());
    return true;
  };
  if (const auto* materials = root.member("surface_materials"); materials && !decode_surface_materials(*materials, decoded.surface_materials_.write(),[&](const Json* fields,SurfaceMaterialTag& tag) {return read_field_assignments(fields,tag.fields,tag.owner,&tag.id,0,true);}, read_material_graph)) return invalid(error.empty() ? "invalid surface materials" : error);
#include "serialization_physics_decode.inc"
  // Solid tags (optional): each owner's solid record stores its fields.
  if (const auto* solids = root.member("solids")) {
    if (!expect_kind(solids, Json::Kind::array, "solids", error)) return invalid(error);
    for (const auto& encoded : solids->array) {
      SolidIntent solid;
      if (!read_string(encoded, "owner", solid.owner, error) || !decoded.object_of(solid.owner) ||
          decoded.solids.solid(solid.owner)) return invalid("invalid solid tag");
      decoded.solids_.push_back(solid);
      records.push_back({AuthoredRecord::solid, solid.owner, {}, &encoded});
    }
  }
  // Shadow catchers (optional): each Null owner's plane record stores its fields.
  if (const auto* planes = root.member("planes")) {
    if (!expect_kind(planes, Json::Kind::array, "planes", error)) return invalid(error);
    for (const auto& encoded : planes->array) {
      PlaneIntent plane;
      if (!read_string(encoded, "owner", plane.owner, error) || !valid_plane_owner(decoded, plane.owner) ||
          decoded.planes.plane(plane.owner)) return invalid("invalid shadow catcher");
      decoded.planes_.push_back(plane);
      records.push_back({AuthoredRecord::plane, plane.owner, {}, &encoded});
    }
  }
  // Area lights (optional): each Null owner's light record stores its fields.
  if (const auto* lights = root.member("area_lights")) {
    if (!expect_kind(lights, Json::Kind::array, "area_lights", error)) return invalid(error);
    for (const auto& encoded : lights->array) {
      AreaLightIntent light;
      if (!read_string(encoded, "owner", light.owner, error) || !valid_plane_owner(decoded, light.owner) ||
          decoded.planes.plane(light.owner) || decoded.area_lights.area_light(light.owner))
        return invalid("invalid area light");
      decoded.area_lights_.push_back(light);
      records.push_back({AuthoredRecord::area_light, light.owner, {}, &encoded});
    }
  }
  // Layer settings require an explicit ordinary Group owner.
  if (root.member("artboard_3d")) return invalid("obsolete artboard_3d settings are not supported");
  if (const auto* boards = root.member("layers_3d")) {
    if (!expect_kind(boards, Json::Kind::array, "layers_3d", error)) return invalid(error);
    for (const auto& encoded : boards->array) {
      Layer3DIntent settings;
      if (!read_string(encoded, "owner", settings.owner, error) || !valid_layer_3d_owner(decoded, settings.owner) ||
          decoded.layers_3d.find(settings.owner)) return invalid("invalid layer 3D settings");
      if (encoded.member("environment_image")) {
        Uuid image;
        if (!read_string(encoded, "environment_image", image, error) || !is_uuid_v7(image.text()))
          return invalid("invalid layer 3D environment image");
        settings.environment_image = image;
      }
      if (const auto* exported = encoded.member("export")) read_layer_3d_export(*exported, settings.export_settings);
      decoded.layers_3d_.push_back(settings);
      records.push_back({AuthoredRecord::layer_3d, settings.owner, {}, &encoded});
    }
  }
  // Constraint tags (optional): the structure here, the values from their records.
  if (const auto* stacks = root.member("object_constraints")) {
    if (!expect_kind(stacks, Json::Kind::array, "object_constraints", error)) return invalid(error);
    for (const auto& encoded : stacks->array) {
      ObjectConstraints stack;
      const auto* tags = encoded.member("tags");
      if (!read_string(encoded, "owner", stack.owner, error) || !valid_constraint_owner(decoded, stack.owner) ||
          decoded.object_constraints.find(stack.owner) || !expect_kind(tags, Json::Kind::array, "constraint tags", error))
        return invalid("invalid constraint tags");
      for (const auto& item : tags->array) {
        ConstraintTag tag;
        std::string kind;
        const auto* targets = item.member("targets");
        if (!read_string(item, "id", tag.id, error) || !is_uuid_v7(tag.id.text()) || !identities.insert(tag.id.text()).second ||
            !read_string(item, "name", tag.name, error) || !read_string(item, "kind", kind, error) ||
            !parse_object_constraint_kind(kind) || !expect_kind(targets, Json::Kind::array, "constraint targets", error))
          return invalid("invalid constraint tag");
        tag.kind = *parse_object_constraint_kind(kind);
        if (constraint_kind_is_chain(tag.kind)) {
          // Structural references; empty ones are picked later.
          const auto* ik = item.member("ik");
          if (!expect_kind(ik, Json::Kind::object, "IK chain", error)) return invalid(error);
          for (const auto& [name, reference] : {std::pair{"end_bone", &tag.ik.end_bone}, std::pair{"end_target", &tag.ik.end_target},
                                                std::pair{"bend_target", &tag.ik.bend_target}}) {
            std::string object;
            if (!read_string(*ik, name, object, error) || (!object.empty() && !decoded.contains_node(Uuid{object})))
              return invalid("invalid IK chain reference");
            if (!object.empty()) *reference = Uuid{object};
          }
        }
        records.push_back({AuthoredRecord::constraint_tag, stack.owner, {tag.id}, &item});
        for (const auto& encoded_target : targets->array) {
          ConstraintTarget target;
          std::string object;
          if (!read_string(encoded_target, "id", target.id, error) || !is_uuid_v7(target.id.text()) ||
              !identities.insert(target.id.text()).second || !read_string(encoded_target, "object", object, error) ||
              (!object.empty() && !decoded.contains_node(Uuid{object})))
            return invalid("invalid constraint target");
          if (!object.empty()) target.object = Uuid{object};
          // Attach: an optional Point Selection tag of the target curve.
          if (encoded_target.member("selection")) {
            std::string selection;
            if (tag.kind != ObjectConstraintKind::attach || !read_string(encoded_target, "selection", selection, error) ||
                !is_uuid_v7(selection))
              return invalid("invalid constraint target selection");
            target.selection = Uuid{selection};
          }
          if (const auto* pin = encoded_target.member("pin")) {  // Attach on bound artwork
            std::string part;
            if (Point at; tag.kind != ObjectConstraintKind::attach || !read_string(*pin, "part", part, error) ||
                !decoded.contains_node(Uuid{part}) || !read_number(*pin, "x", at.x, error) || !read_number(*pin, "y", at.y, error))
              return invalid("invalid constraint target pin");
            else target.pin = ConstraintPin{Uuid{part}, at};
          }
          if (!decode_constraint_track(encoded_target, tag.kind, target)) return invalid("invalid constraint target track");
          records.push_back({AuthoredRecord::constraint_target, stack.owner, {tag.id, target.id}, &encoded_target});
          tag.targets.push_back(target);
        }
        stack.tags.push_back(std::move(tag));
      }
      if (!read_field_assignments(encoded.member("fields"), stack.fields, stack.owner))
        return invalid("invalid constraint Fields");
      decoded.object_constraints_.push_back(std::move(stack));
    }
  }
  if (const auto* tracking = root.member("motion_tracking"); tracking &&
      !decode_motion_trackers(decoded, *tracking, error))
    return invalid(error.empty() ? "invalid motion tracking data" : error);
  if (const auto* custom = root.member("custom_properties"); custom && !decode_custom_properties(decoded, *custom, error)) return invalid(error);
  if (!decode_rig_records(decoded, root, error)) return invalid(error);
  // Text and Image objects own a Fields list since Data Sources (data-sources.md 6.4, 9.6). Files
  // written before that kept their constraint Strength layers with the tags; move them over.
  for (std::size_t index = 0; index < decoded.object_constraints_.size(); ++index) {
    const auto owner = decoded.object_constraints_.values()[index].owner;
    if (decoded.object_constraints_.values()[index].fields.empty()) continue;
    const auto* image = decoded.raster.find_image(owner);
    if (!decoded.find_text(owner) && !(image && !image->splat)) continue;
    auto* layers = mutable_field_layers(decoded, owner);
    auto& stored = decoded.object_constraints_[index].fields;
    layers->insert(layers->end(), stored.begin(), stored.end());
    stored.clear();
  }
  for (const auto& record : records)
    if (!store_authored_record(decoded, record, error)) return invalid(error);
  for (const auto& stack : decoded.object_constraints_)
    if (!std::ranges::all_of(stack.tags, valid_constraint_tag) || !valid_field_layers(stack.fields))
      return invalid("invalid constraint tag values");
  // A graph node's noise is stored member by member; its graphs must stay valid.
  for (const auto& record : records)
    if (record.record == AuthoredRecord::graph_noise &&
        !std::ranges::all_of(graph_scopes(decoded, record.owner), valid_node_graph))
      return invalid("invalid node graph");
  // Entries with an unknown Fill or path-length material and effects of an unknown
  // type open disabled; every effect must be valid with its stored values; a
  // gradient swatch's color is its first stop's.
  const auto disable_unknown = [](AppearanceEntry& entry) {
    if (entry.material.type == FillMaterialType::unknown ||
        (entry.path_length_material && entry.path_length_material->kind == PathLengthMaterialKind::unknown))
      entry.enabled = false;
  };
  for (auto& appearance : decoded.appearances_)
    for (auto& entry : appearance.base_entries) disable_unknown(entry);
  for (auto& definition : decoded.style_definitions_) {
    for (auto& entry : definition.entries) disable_unknown(entry);
    for (auto& effect : definition.effects) {
      if (effect.type == EffectType::unknown) effect.enabled = false;
      if (!valid_effect_entry(effect)) return invalid("Style effect parameters are invalid");
    }
  }
  if (!decoded.swatches_->swatches.empty())
    for (auto& swatch : decoded.swatches_.write().swatches)
      if (swatch.kind == SwatchKind::gradient && !swatch.stops.empty()) swatch.color = swatch.stops.front().color;
  // Primitive, Generate, Point Generator, fluid, deformer and image channels are
  // stored one by one; each whole intent must be valid.
  if (!std::ranges::all_of(decoded.primitives_, valid_primitive_intent))
    return invalid("primitive intent is invalid");
  if (!std::ranges::all_of(decoded.generate_modifiers_, valid_generate_modifier) ||
      !std::ranges::all_of(decoded.point_generators_, valid_point_generator) ||
      !std::ranges::all_of(decoded.fluids_, valid_fluid_intent) ||
      !std::ranges::all_of(decoded.bends_, valid_deformer_intent) ||
      !std::ranges::all_of(decoded.images_, valid_image))
    return invalid("Generate, Point Generator, fluid, deformer or image intent is invalid");
  // A constraint of an unknown version opens disabled, whatever its stored state.
  std::vector<Uuid> unknown_constraints;
  for (const auto& constraint : decoded.physics.physics_constraints())
    if (constraint.version < 1 || constraint.version > 4) unknown_constraints.push_back(constraint.id);
  for (const auto& id : unknown_constraints) decoded.mutable_find<PhysicsConstraintIntent>(id)->enabled = false;
  if (!decoded.artboards_.empty()) {
    decoded.timeline_ = decoded.artboards_.front().timeline;
  }
  // Older schemas stored generated role colors instead of normal appearance
  // owners for Path Outline and Extrude. Materialize their Fill/Stroke stacks
  // on load; evaluated geometry remains disposable.
  if (std::ranges::any_of(decoded.generate_modifiers_, [&](const auto& value) {
        return (value.kind == GenerateModifierKind::path_outline ||
                value.kind == GenerateModifierKind::edge_highlight ||
                value.kind == GenerateModifierKind::extrude) &&
            !decoded.appearance.appearance_of(value.id);
      }))
    decoded.appearance.migrate_legacy_appearances();
  if (schema < 160) {
    std::vector<Uuid> primitives_3d;
    for (const auto& primitive : decoded.primitives_)
      if (primitive.kind == PrimitiveKind::parametric_3d) primitives_3d.push_back(primitive.id);
    upgrade_primitive_double_sided(decoded, primitives_3d);
  }
  if (!decoded.finite())
    return invalid("document contains non-finite values or invalid IDs");
  if (!rendering_colors_fit(decoded, decoded.rendering_space_))
    return invalid("a 3D material or light color, or one of its keys, lies outside the 3D rendering space");
  decoded.validation_required_ = false;
  decoded.rebuild_artboard_roots();
  // A file saved in Setup Mode opens with its Bones posed again.
  (void)release_bone_poses(decoded);
  // Artboards always lie in the grid, including in documents saved before it.
  decoded.arrange_artboards();
  output = std::move(decoded);
  if (view_settings) *view_settings = decoded_view;
  return {true, {}};
}
#include "serialization_color_profile_change.inc"

} // namespace vecto::core
