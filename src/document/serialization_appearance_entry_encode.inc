// Included by serialization_encode.cpp: appearance entries of `owner` (a node's
// base appearance or a style definition). An entry's color, compositing, stroke
// settings and path-length material channels are fields of its appearance entry
// record; dash parts, width points, stops and freeform points are entry records by
// id. The Fill material and the noise members stay structural, the noise remap
// points are profile point records (authored_records.hpp).
// `hint` is a style definition owner's position, every record's binding index.
void write_material(std::ostream &stream, const Document& document, const Uuid& owner, const Uuid& entry,
                    const FillMaterialIntent &material, std::uint32_t hint) {
  stream << "{\"type\":\"" << escaped(material.type_discriminator)
         << "\",\"version\":" << material.version << ",\"mapping_space\":\""
         << mapping_space_name(material.mapping_space)
         << "\",\"mapping_transform\":["
         << decimal(material.mapping_transform.a) << ','
         << decimal(material.mapping_transform.b) << ','
         << decimal(material.mapping_transform.c) << ','
         << decimal(material.mapping_transform.d) << ','
         << decimal(material.mapping_transform.tx) << ','
         << decimal(material.mapping_transform.ty) << "]"
         << ",\"extend\":\"" << gradient_extend_mode_name(material.extend) << '"';
  // CPANEL-004: the default OKLCH ramp stays implicit.
  if (material.interpolation != BlendColorSpace::oklch)
    stream << ",\"interpolation\":\"" << blend_color_space_name(material.interpolation) << '"';
  stream << ",\"longest_hue_route\":" << (material.longest_hue_route ? "true" : "false");
  stream << ",\"stops\":";
  write_record_items(stream, document, AuthoredRecord::gradient_stop, owner, &entry, material.stops, hint);
  stream << ",\"sampling\":";
  write_gradient_sampling(stream, material.sampling);
  if (!material.freeform_points.empty()) {
    stream << ",\"freeform_points\":";
    write_record_items(stream, document, AuthoredRecord::freeform_point, owner, &entry, material.freeform_points,
                       hint);
  }
  stream << ",\"noise\":";
  write_entry_noise(stream, document, owner, entry, material.noise, hint);
  stream << ",\"seed\":" << material.seed
         << ",\"scale\":" << decimal(material.scale)
         << ",\"octaves\":" << static_cast<unsigned>(material.octaves)
         << ",\"lacunarity\":" << decimal(material.lacunarity)
         << ",\"gain\":" << decimal(material.gain)
         << ",\"ramp_offset\":" << decimal(material.ramp_offset)
         << ",\"ramp_scale\":" << decimal(material.ramp_scale)
         << ",\"ramp_pivot\":" << decimal(material.ramp_pivot)
         << ",\"index_spacing\":\"" << index_gradient_spacing_name(material.index_spacing) << '"'
         << ",\"index_reverse\":" << (material.index_reverse ? "true" : "false")
         << ",\"distance\":" << decimal(material.distance)
         << ",\"sdf_source\":";
  if (material.sdf_source)
    stream << "\"" << escaped(material.sdf_source->text()) << "\"";
  else
    stream << "null";
  stream << ",\"sdf_offset\":[" << decimal(material.sdf_offset.x) << ','
         << decimal(material.sdf_offset.y) << ']'
         << ",\"sdf_rotation\":" << decimal(material.sdf_rotation)
         << ",\"sdf_scale\":[" << decimal(material.sdf_scale.x) << ','
         << decimal(material.sdf_scale.y) << ']'
         << ",\"sdf_pivot\":\"" << sdf_pivot_mode_name(material.sdf_pivot) << '"'
         << ",\"sdf_pivot_offset\":[" << decimal(material.sdf_pivot_offset.x) << ','
         << decimal(material.sdf_pivot_offset.y) << ']'
         << ",\"sdf_scale_mode\":\"" << sdf_scale_mode_name(material.sdf_scale_mode) << '"';
  if (material.type == FillMaterialType::pattern || material.pattern_source) {
    stream << ",\"pattern\":{\"source\":";
    if (material.pattern_source) stream << "\"" << escaped(material.pattern_source->text()) << "\"";
    else stream << "null";
    stream << ",\"mapping\":\"" << pattern_paint_mapping_name(material.pattern_mapping)
           << "\",\"offset\":[" << decimal(material.pattern_offset.x) << ',' << decimal(material.pattern_offset.y)
           << "],\"scale\":" << decimal(material.pattern_scale) << ",\"rotation\":" << decimal(material.pattern_rotation) << '}';
  }
  // Curvature settings persist while dormant, like Data Gradient's.
  if (material.type == FillMaterialType::curvature || material.curvature != CurvatureSettings{} || material.curvature_source ||
      material.curvature_mapping != CurvatureRampMapping::influence || !material.curvature_occluders.empty()) {
    stream << ",\"curvature\":{\"mapping\":\"" << curvature_name(material.curvature_mapping) << '"';
    if (material.curvature_source) stream << ",\"source\":\"" << escaped(material.curvature_source->text()) << '"';
#define VECTO_CURVATURE_NUMBER(S, M, LABEL, LOW, HIGH, SCALE) stream << ",\"" S "\":" << decimal(material.curvature.M);
#define VECTO_CURVATURE_CHOICE(S, M, LABEL, TYPE) stream << ",\"" S "\":\"" << curvature_name(material.curvature.M) << '"';
#include "vecto/core/curvature_properties.inc"
#undef VECTO_CURVATURE_NUMBER
#undef VECTO_CURVATURE_CHOICE
    stream << ",\"occluders\":[";
    for (std::size_t i = 0; i < material.curvature_occluders.size(); ++i)
      stream << (i ? "," : "") << '"' << escaped(material.curvature_occluders[i].text()) << '"';
    stream << "]}";
  }
  // Thickness settings persist while dormant, like Curvature's.
  if (material.type == FillMaterialType::thickness || material.thickness != ThicknessSettings{} || material.thickness_source) {
    stream << ",\"thickness\":{";
#define VECTO_THICKNESS_NUMBER(S, M, LABEL, LOW, HIGH) stream << (std::string_view(S) == "min" ? "" : ",") << "\"" S "\":" << decimal(material.thickness.M);
#include "vecto/core/thickness_properties.inc"
#undef VECTO_THICKNESS_NUMBER
    if (material.thickness_source) stream << ",\"source\":\"" << escaped(material.thickness_source->text()) << '"';
    stream << '}';
  }
  // Dormant Data Gradient settings persist so a keyed type switch restores them.
  if (material.type == FillMaterialType::data_gradient || material.data_channel != DataGradientChannel::speed ||
      material.data_low != 0.0 || material.data_high != 1.0)
    stream << ",\"data\":{\"channel\":\"" << data_gradient_channel_name(material.data_channel)
           << "\",\"low\":" << decimal(material.data_low) << ",\"high\":" << decimal(material.data_high) << '}';
  stream << ",\"opaque_payload\":\""
         << escaped(material.opaque_payload) << "\"}";
}

// Its channels (path_material.<field>) are fields of the entry record.
void write_path_length_material(std::ostream &stream, const Document& document, const Uuid& owner,
                                const Uuid& entry, const std::optional<PathLengthMaterialIntent> &material,
                                std::uint32_t hint) {
  if (!material) {
    stream << "null";
    return;
  }
  stream << "{\"type\":\"" << escaped(material->type_discriminator)
         << "\",\"version\":" << material->schema_version << ",\"stops\":";
  write_record_items(stream, document, AuthoredRecord::path_gradient_stop, owner, &entry, material->stops, hint);
  stream << ",\"sampling\":";
  write_gradient_sampling(stream, material->sampling);
  stream << ",\"noise\":";
  write_entry_noise(stream, document, owner, entry, material->noise, hint);
  stream << ",\"opaque_payload\":\"" << escaped(material->opaque_payload)
         << "\"}";
}

void write_appearance_entry(std::ostream &stream, const Document& document, const Uuid& owner,
                            const AppearanceEntry &entry, std::uint32_t hint = 0) {
  stream << "{\"id\":\"" << escaped(entry.id.text()) << "\",\"kind\":\""
         << appearance_entry_kind_name(entry.kind) << '"';
  // A multi-part generator's part; entries for every part omit it.
  if (entry.part != AppearancePart::all) stream << ",\"part\":\"" << appearance_part_name(entry.part) << '"';
  bool first = false;
  write_authored_record(stream, document, AuthoredRecord::appearance_entry, owner, {entry.id}, ",", first, hint);
  stream << ",\"dash_pattern\":";
  write_record_items(stream, document, AuthoredRecord::dash_part, owner, &entry.id, entry.dash_pattern, hint);
  stream << ",\"stroke_width_profile\":";
  write_record_items(stream, document, AuthoredRecord::width_point, owner, &entry.id, entry.stroke_width_profile,
                     hint, [&](const StrokeWidthKnot& point) {
    if (!point.contour.empty()) stream << ",\"contour\":\"" << escaped(point.contour.text()) << '"';
  });
  stream << ",\"material\":";
  write_material(stream, document, owner, entry.id, entry.material, hint);
  stream << ",\"path_length_material\":";
  write_path_length_material(stream, document, owner, entry.id, entry.path_length_material, hint);
#include "serialization_brush_encode.inc"
  stream << '}';
}
