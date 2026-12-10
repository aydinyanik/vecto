// Included by serialization.cpp: authored values, descriptor records
// (authored_records.hpp) and the transform state descriptors do not cover.
std::optional<AnimationValue> json_animation_value(AnimationValueType type, const Json& value) {
  switch (type) {
    case AnimationValueType::number:
      if (value.kind == Json::Kind::number) return value.number;
      break;
    case AnimationValueType::integer:
      if (value.kind == Json::Kind::number && std::floor(value.number) == value.number &&
          value.number >= -0x1p63 && value.number < 0x1p63)
        return static_cast<std::int64_t>(value.number);
      break;
    case AnimationValueType::boolean:
      if (value.kind == Json::Kind::boolean) return value.boolean;
      break;
    case AnimationValueType::optional_reference:
      if (value.kind == Json::Kind::null) return std::string{};
      if (value.kind == Json::Kind::string && is_uuid_v7(value.string)) return value.string;
      break;
    case AnimationValueType::text:
    case AnimationValueType::reference:
      if (value.kind == Json::Kind::string) return value.string;
      break;
    case AnimationValueType::color:
      if (value.kind == Json::Kind::string)
        if (const auto color = decoded_color(value.string)) return *color;
      break;
  }
  return std::nullopt;
}

// A decoded record whose fields are stored once every record is appended.
struct PendingRecord final {
  AuthoredRecord record{};
  Uuid owner;
  std::array<Uuid, 3> ids{};
  const Json* fields{};
  // The track index or anchor position.
  std::uint32_t index{};
  // A profile point record's fields (profile_point_fields).
  std::span<const AuthoredRecordField> profile{};
};

// Profile points, Grid Warp knots and the positional node-graph values store the
// fields their owner carries; the others keep the values read with the point, knot
// or array.
[[nodiscard]] constexpr bool stores_carried_fields(AuthoredRecord record) noexcept {
  return record == AuthoredRecord::profile_point || record == AuthoredRecord::grid_knot ||
      (record >= AuthoredRecord::graph_input && record <= AuthoredRecord::graph_socket_z);
}

// A record whose one field has an empty key holds its bare value.
bool store_authored_record(Document& document, const PendingRecord& pending, std::string& error) {
  std::vector<std::pair<const AuthoredRecordField*, const Json*>> fields;
  if (stores_carried_fields(pending.record)) {
    const auto carried = [&](const AuthoredRecordField& field) {
      return bound_value({field.property, pending.ids, pending.index}, document, pending.owner).has_value();
    };
    if (pending.fields->kind != Json::Kind::object) {
      if (const auto* field = find_authored_record_field(pending.record, ""); field && carried(*field))
        fields.emplace_back(field, pending.fields);
    } else {
      for (const auto& field : pending.record == AuthoredRecord::profile_point ? pending.profile
                                                                               : authored_record_fields(pending.record))
        if (const auto* value = pending.fields->member(field.key); value && carried(field))
          fields.emplace_back(&field, value);
    }
  } else if (pending.fields->kind != Json::Kind::object) {
    if (const auto* field = find_authored_record_field(pending.record, ""))
      fields.emplace_back(field, pending.fields);
  } else {
    for (const auto& [key, value] : pending.fields->object)
      if (const auto* field = find_authored_record_field(pending.record, key)) fields.emplace_back(field, &value);
  }
  // Fields are in sample-pass order in their table.
  std::ranges::sort(fields, {}, [](const auto& entry) { return entry.first; });
  for (const auto& [field, json] : fields) {
    const PropertyBinding binding{field->property, pending.ids, pending.index};
    const auto type = field->property->type_of ? field->property->type_of(binding, document, pending.owner)
                                               : std::optional{field->property->type};
    const auto value = type ? json_animation_value(*type, *json) : std::nullopt;
    if (!value || !store_bound(binding, document, pending.owner, *value)) {
      error = "invalid " + (field->key.empty() ? std::string(field->property->id) : std::string(field->key)) + " of " +
          pending.owner.text();
      return false;
    }
  }
  return true;
}

bool read_coefficients(const Json& record, std::string_view key, std::optional<std::array<double, 6>>& output,
                       std::string& error) {
  const auto* encoded = record.member(key);
  if (!encoded) return true;
  if (encoded->kind != Json::Kind::array || encoded->array.size() != 6 ||
      !std::ranges::all_of(encoded->array, [](const Json& item) {
        return item.kind == Json::Kind::number && std::isfinite(item.number);
      })) {
    error = std::string(key) + " must contain six finite coefficients";
    return false;
  }
  output.emplace();
  for (std::size_t index = 0; index < 6; ++index) (*output)[index] = encoded->array[index].number;
  return true;
}

// The affine, the animation space and the prefix records of a node transform;
// the owner's object record and each prefix record queue in `records`.
bool read_transform_state(const Json& properties, TransformIntent& transform, const Uuid& owner,
                          std::vector<PendingRecord>& records, std::string& error) {
  if (!read_coefficients(properties, "transform.affine", transform.affine, error) ||
      !read_coefficients(properties, "transform.animation_space", transform.animation_space, error))
    return false;
  const auto* encoded = properties.member("transform.prefixes");
  if (!encoded) return true;
  if (encoded->kind != Json::Kind::array || encoded->array.size() > kMaximumTransformPrefixes) {
    error = "transform.prefixes must be a bounded ordered array";
    return false;
  }
  for (const auto& item : encoded->array) {
    TransformPrefix prefix;
    if (item.kind != Json::Kind::object || !read_string(item, "id", prefix.id, error) ||
        !is_uuid_v7(prefix.id.text()) || !read_coefficients(item, "affine", prefix.affine, error) ||
        !read_coefficients(item, "animation_space", prefix.animation_space, error)) {
      if (error.empty()) error = "invalid transform prefix";
      return false;
    }
    records.push_back({AuthoredRecord::transform_prefix, owner, {prefix.id}, &item});
    transform.prefixes.push_back(std::move(prefix));
  }
  if (!valid_transform_prefixes(transform)) {
    error = "invalid transform prefix identities";
    return false;
  }
  return true;
}

// Transforms of records that are not authored-property owners (artboards,
// physics clone bake poses).
bool read_plain_transform(const Json& properties, TransformIntent& transform, std::string& error) {
  return read_number(properties, kTransformPositionX, transform.position.x, error) &&
      read_number(properties, kTransformPositionY, transform.position.y, error) &&
      read_number(properties, kTransformRotation, transform.rotation, error) &&
      read_number(properties, kTransformScaleX, transform.scale.x, error) &&
      read_number(properties, kTransformScaleY, transform.scale.y, error) &&
      read_number(properties, kTransformOriginX, transform.origin.x, error) &&
      read_number(properties, kTransformOriginY, transform.origin.y, error) &&
      read_coefficients(properties, "transform.affine", transform.affine, error);
}
// A modifier's structural Input rows ("input_rows"); each row's animated members
// are queued as its input row record.
bool read_input_rows(const Json& node, ModifierInput& input, const Uuid& owner, std::vector<PendingRecord>& records,
                     std::string& error) {
  const auto* rows = node.member("input_rows");
  if (!rows) return true;
  if (!expect_kind(rows, Json::Kind::array, "input_rows", error)) return false;
  for (const auto& json : rows->array) {
    auto& row = input.rows.emplace_back();
    if (json.kind != Json::Kind::object || !read_string(json, "id", row.id, error) ||
        !read_string(json, "set", row.set_pattern, error) || !read_string(json, "objects", row.object_pattern, error)) {
      if (error.empty()) error = "input row is invalid";
      return false;
    }
    records.push_back({AuthoredRecord::input_row, owner, {row.id}, &json});
  }
  if (valid_modifier_input(input)) return true;
  error = "input rows are invalid";
  return false;
}
