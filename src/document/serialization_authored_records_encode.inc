// Included by serialization_encode.cpp: authored values, descriptor records
// (authored_records.hpp) and the transform state descriptors do not cover.
void write_animation_value(std::ostream& stream, AnimationValueType type, const AnimationValue& value) {
  if (const auto* number = std::get_if<double>(&value)) stream << decimal(*number);
  else if (const auto* integer = std::get_if<std::int64_t>(&value)) stream << *integer;
  else if (const auto* boolean = std::get_if<bool>(&value)) stream << (*boolean ? "true" : "false");
  else if (const auto* color = std::get_if<Color>(&value)) stream << '"' << escaped(color_serialized(*color)) << '"';
  else if (type == AnimationValueType::optional_reference && std::get<std::string>(value).empty()) stream << "null";
  else stream << '"' << escaped(std::get<std::string>(value)) << '"';
}

// Writes `"key": value` for each field the owner carries, preceded by
// `separator` unless `first` is set (the first field then clears it); a record
// whose one field has an empty key writes its bare value. `index` is the record's
// track index, anchor position or cell index.
void write_authored_record(std::ostream& stream, const Document& document,
                           std::span<const AuthoredRecordField> fields, const Uuid& owner,
                           const std::array<Uuid, 3>& ids, std::string_view separator, bool& first,
                           std::uint32_t index = 0) {
  for (const auto& field : fields) {
    const PropertyBinding binding{field.property, ids, index};
    const auto value = bound_value(binding, document, owner);
    if (!value) continue;
    const auto type = field.property->type_of ? field.property->type_of(binding, document, owner)
                                              : std::optional{field.property->type};
    if (!type) continue;
    if (!first) stream << separator;
    first = false;
    if (!field.key.empty()) stream << '"' << field.key << "\": ";
    write_animation_value(stream, *type, *value);
  }
}
void write_authored_record(std::ostream& stream, const Document& document, AuthoredRecord record,
                           const Uuid& owner, const std::array<Uuid, 3>& ids, std::string_view separator,
                           bool& first, std::uint32_t index = 0) {
  write_authored_record(stream, document, authored_record_fields(record), owner, ids, separator, first, index);
}

// An array of entry records, one per item, each `{"id": ..., <fields>}`; the item
// id follows `parent` (an entry or effect id) in the binding's ids and `index` is
// the binding's index (an owning style definition's position). `extra` writes an
// item's remaining structure after its fields.
template <class Items, class Extra>
void write_record_items(std::ostream& stream, const Document& document, AuthoredRecord record,
                        const Uuid& owner, const Uuid* parent, const Items& items, std::uint32_t index,
                        Extra&& extra) {
  stream << '[';
  bool first_item = true;
  for (const auto& item : items) {
    stream << (first_item ? "" : ",") << "{\"id\":\"" << escaped(item.id.text()) << '"';
    first_item = false;
    bool first = false;
    write_authored_record(stream, document, record, owner,
                          parent ? std::array<Uuid, 3>{*parent, item.id} : std::array<Uuid, 3>{item.id}, ",", first,
                          index);
    extra(item);
    stream << '}';
  }
  stream << ']';
}
template <class Items>
void write_record_items(std::ostream& stream, const Document& document, AuthoredRecord record,
                        const Uuid& owner, const Uuid* parent, const Items& items, std::uint32_t index = 0) {
  write_record_items(stream, document, record, owner, parent, items, index, [](const auto&) {});
}

// A profile whose point pattern is `profile` ("profile.remap.point.*."); the
// point id follows the leading `ids`. Each point writes every field: from its
// profile point record where the owner carries it, else from the point (a profile
// without descriptors or a kind's dormant one, and coordinates a profile fixes,
// such as its end positions).
void write_profile(std::ostream& stream, const Document& document, const Uuid& owner,
                   std::string_view profile, std::array<Uuid, 3> ids,
                   const std::vector<SplineProfilePoint>& points, std::uint32_t index = 0) {
  const auto fields = profile_point_fields(profile);
  if (fields.empty()) {
    write_profile(stream, points);
    return;
  }
  const auto slot = static_cast<std::size_t>(std::ranges::count(profile, '*')) - 1;
  stream << '[';
  for (std::size_t position = 0; position < points.size(); ++position) {
    const auto& point = points[position];
    stream << (position ? "," : "") << "{\"id\":\"" << escaped(point.id.text()) << '"';
    ids[slot] = point.id;
    const auto write = [&](std::string_view key, double stored) {
      const auto field = std::ranges::find(fields, key, &AuthoredRecordField::key);
      const auto value = field == fields.end() ? std::nullopt : bound_value({field->property, ids, index}, document, owner);
      stream << ",\"" << key << "\": " << decimal(value ? std::get<double>(*value) : stored);
    };
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH) write(ID, point.MEMBER);
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    stream << ",\"tangents_linked\":" << (point.tangents_linked ? "true" : "false");
    stream << '}';
  }
  stream << ']';
}

// An appearance entry's Fill or path-length material noise: its members stay
// structural; its remap points are profile point records when the entry's noise
// address names this noise.
void write_entry_noise(std::ostream& stream, const Document& document, const Uuid& owner, const Uuid& entry,
                       const ScalarNoiseSettings& noise, std::uint32_t hint) {
  write_noise_members(stream, noise);
  stream << ",\"remap\":";
  write_profile(stream, document, owner, "appearance.entry.*.noise.remap.point.*.", {entry}, noise.remap, hint);
  stream << '}';
}

// The outputs a Text Effector stores, each written from its text output record field.
void write_text_outputs(std::ostream& stream, const Document& document, const EffectorIntent& effector) {
  stream << '{';
  bool first = true;
  for (const auto& [id, stored] : effector.text_outputs) {
    const auto* field = find_authored_record_field(AuthoredRecord::text_output, id);
    const auto value = field ? bound_value(PropertyBinding{field->property}, document, effector.id) : std::nullopt;
    if (!value) continue;
    stream << (first ? "" : ",") << '"' << escaped(id) << "\":";
    first = false;
    write_animation_value(stream, field->property->type, *value);
  }
  stream << '}';
}

void write_coefficients(std::ostream& stream, std::string_view key, const std::array<double, 6>& values) {
  stream << '"' << key << "\": [";
  for (std::size_t index = 0; index < values.size(); ++index) stream << (index ? "," : "") << decimal(values[index]);
  stream << ']';
}

// The affine, the animation space and the prefix records of a node transform;
// its channels are fields of the object record.
void write_transform_state(std::ostream& stream, const Document& document, const Uuid& owner,
                           const TransformIntent& transform, std::string_view separator) {
  if (transform.affine) { stream << separator; write_coefficients(stream, "transform.affine", *transform.affine); }
  if (transform.animation_space) {
    stream << separator;
    write_coefficients(stream, "transform.animation_space", *transform.animation_space);
  }
  if (transform.prefixes.empty()) return;
  stream << separator << "\"transform.prefixes\": [";
  for (std::size_t index = 0; index < transform.prefixes.size(); ++index) {
    const auto& prefix = transform.prefixes[index];
    stream << (index ? "," : "") << "{\"id\": \"" << escaped(prefix.id.text()) << '"';
    bool first = false;
    write_authored_record(stream, document, AuthoredRecord::transform_prefix, owner, {prefix.id}, ", ", first);
    if (prefix.affine) { stream << ", "; write_coefficients(stream, "affine", *prefix.affine); }
    if (prefix.animation_space) { stream << ", "; write_coefficients(stream, "animation_space", *prefix.animation_space); }
    stream << '}';
  }
  stream << ']';
}

// A scalar noise owned by `owner`: its channels are fields of the noise record
// (whose leading ids are `ids`); the remap profile (with point pattern `remap`,
// empty when the remap has no descriptors) and a force's use_w (which turbulence
// ignores) are written here.
void write_owned_noise(std::ostream& stream, const Document& document, AuthoredRecord record,
                       const Uuid& owner, const ScalarNoiseSettings& noise, std::string_view remap = {},
                       const std::array<Uuid, 3>& ids = {}) {
  stream << '{';
  bool first = true;
  write_authored_record(stream, document, record, owner, ids, ",", first);
  if (record == AuthoredRecord::force_noise) stream << (first ? "" : ",") << "\"use_w\":" << (noise.use_w ? "true" : "false");
  stream << (first && record != AuthoredRecord::force_noise ? "" : ",") << "\"remap\":";
  write_profile(stream, document, owner, remap, ids, noise.remap);
  stream << '}';
}

// A baked clone's base pose: position and rotation are fields of its clone bake
// record, the rest of the transform is written here.
void write_clone_pose(std::ostream& stream, const Document& document, const Uuid& owner,
                      const PhysicsCloneBake& clone) {
  const auto& transform = clone.base;
  stream << '"' << kTransformScaleX << "\":" << decimal(transform.scale.x) << ",\"" << kTransformScaleY
         << "\":" << decimal(transform.scale.y) << ",\"" << kTransformOriginX << "\":" << decimal(transform.origin.x)
         << ",\"" << kTransformOriginY << "\":" << decimal(transform.origin.y);
  if (transform.affine) { stream << ','; write_coefficients(stream, "transform.affine", *transform.affine); }
  bool first = false;
  write_authored_record(stream, document, AuthoredRecord::clone_bake, owner, {Uuid{clone.path}}, ",", first);
}

// Transforms of records that are not authored-property owners (artboards).
void write_plain_transform(std::ostream& stream, const TransformIntent& transform,
                              std::string_view indent) {
  const std::array<std::pair<std::string_view, double>, 7> channels{{
      {kTransformPositionX, transform.position.x}, {kTransformPositionY, transform.position.y},
      {kTransformRotation, transform.rotation}, {kTransformScaleX, transform.scale.x},
      {kTransformScaleY, transform.scale.y}, {kTransformOriginX, transform.origin.x},
      {kTransformOriginY, transform.origin.y}}};
  for (std::size_t index = 0; index < channels.size(); ++index)
    stream << (index ? ",\n" : "") << indent << '"' << channels[index].first << "\": " << decimal(channels[index].second);
  if (transform.affine) { stream << ",\n" << indent; write_coefficients(stream, "transform.affine", *transform.affine); }
}
