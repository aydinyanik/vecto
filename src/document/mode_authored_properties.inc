// Included by authored_properties.cpp: Boolean and Blend settings, the Blend and
// Text Draw Order and the mode names of Point Loom, Spirograph, Fields and geometry
// output. Modes are text values that hold until the next key; an unknown name is
// rejected. Draw Order Seeds are integers that also hold.
// Target(document, owner) gives the stored member or null when the owner lacks it.
template <auto Target, auto Name, auto Parse>
constexpr AuthoredProperty mode_property(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::text};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* target = Target(document, owner);
    if (!target) return std::nullopt;
    return std::string(Name(*target));
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    const auto parsed = Parse(std::get<std::string>(value));
    auto* target = parsed ? Target(document, owner) : nullptr;
    if (!target) return false;
    *target = *parsed;
    return true;
  };
  return property;
}
template <auto Target>
constexpr AuthoredProperty flag_property(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::boolean};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* target = Target(document, owner);
    if (!target) return std::nullopt;
    return *target;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* target = Target(document, owner);
    if (!target) return false;
    *target = std::get<bool>(value);
    return true;
  };
  return property;
}

template <auto Target>
constexpr AuthoredProperty bounded_number_property(std::string_view id, double minimum, double maximum) {
  AuthoredProperty property{id, AnimationValueType::number, minimum, maximum};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* target = Target(document, owner);
    if (!target) return std::nullopt;
    return *target;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* target = Target(document, owner);
    if (!target) return false;
    *target = std::get<double>(value);
    return true;
  };
  return property;
}
template <auto Target>
constexpr AuthoredProperty seed_property(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::integer, 0.0, double(kGeneratedDrawOrderSeedMaximum)};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* target = Target(document, owner);
    if (!target) return std::nullopt;
    return static_cast<std::int64_t>(*target);
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* target = Target(document, owner);
    if (!target) return false;
    *target = static_cast<std::uint32_t>(std::get<std::int64_t>(value));
    return true;
  };
  return property;
}

template <auto Member>
constexpr auto boolean_intent_member = [](auto& document, const Uuid& owner) noexcept {
  auto* boolean = find_in<BooleanIntent>(document, owner);
  return boolean ? &(boolean->*Member) : nullptr;
};
// A Boolean's Top Fill switch is the first fill of its base appearance.
constexpr auto boolean_top_fill = [](auto& document, const Uuid& owner) {
  if constexpr (std::is_const_v<std::remove_reference_t<decltype(document)>>) {
    const auto* fill = document.find_boolean(owner) ? base_fill_entry(document, owner) : nullptr;
    return fill ? &fill->enabled : static_cast<const bool*>(nullptr);
  } else {
    auto* fill = document.find_boolean(owner) ? mutable_base_fill_entry(document, owner) : nullptr;
    return fill ? &fill->enabled : static_cast<bool*>(nullptr);
  }
};
template <auto Member>
constexpr auto blend_intent_member = [](auto& document, const Uuid& owner) noexcept {
  auto* blend = find_in<BlendIntent>(document, owner);
  return blend ? &(blend->*Member) : nullptr;
};
template <auto Member>
constexpr auto text_intent_member = [](auto& document, const Uuid& owner) noexcept {
  auto* text = find_in<TextIntent>(document, owner);
  return text ? &(text->*Member) : nullptr;
};
constexpr auto image_fit_member = [](auto& document, const Uuid& owner) noexcept {
  auto* image = find_in<ImageIntent>(document, owner);
  return image && image_source_target(*image) ? &image->fit : nullptr;
};
constexpr auto loom_connection = [](auto& document, const Uuid& owner) noexcept {
  auto* loom = find_in<GenerateModifierIntent>(document, owner);
  return loom && loom->kind == GenerateModifierKind::point_loom ? &loom->loom_connection : nullptr;
};
constexpr auto loom_spline = [](auto& document, const Uuid& owner) noexcept {
  auto* loom = find_in<GenerateModifierIntent>(document, owner);
  return loom && loom->kind == GenerateModifierKind::point_loom ? &loom->loom_spline : nullptr;
};
constexpr auto spirograph_alignment = [](auto& document, const Uuid& owner) noexcept {
  auto* bend = find_in<BendIntent>(document, owner);
  return bend && bend->kind == DeformerKind::spirograph ? &bend->spirograph.alignment : nullptr;
};
constexpr auto wave_waveform = [](auto& document, const Uuid& owner) noexcept {
  auto* bend = find_in<BendIntent>(document, owner);
  return bend && bend->kind == DeformerKind::wave ? &bend->wave.waveform : nullptr;
};
constexpr auto wave_bias = [](auto& document, const Uuid& owner) noexcept {
  auto* bend = find_in<BendIntent>(document, owner);
  return bend && bend->kind == DeformerKind::wave ? &bend->wave.bias : nullptr;
};
constexpr auto field_kind = [](auto& document, const Uuid& owner) noexcept {
  auto* field = find_in<FieldIntent>(document, owner);
  return field ? &field->kind : nullptr;
};
constexpr auto geometry_output = [](auto& document, const Uuid& owner) noexcept {
  auto* object = object_in(document, owner);
  return object && supports_geometry_output(document, owner) ? &object->geometry_output : nullptr;
};

// Path alignment needs a spine.
std::optional<AnimationValue> read_blend_align(const PropertyBinding&, const Document& document,
                                               const Uuid& owner) noexcept {
  const auto* blend = document.find_blend(owner);
  if (!blend) return std::nullopt;
  return std::string(blend_alignment_name(blend->align));
}
bool write_blend_align(const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
  auto* blend = document.mutable_find<BlendIntent>(owner);
  const auto align = parse_blend_alignment(std::get<std::string>(value));
  if (!blend || !align || (*align == BlendAlign::path && !blend->spine)) return false;
  blend->align = *align;
  return true;
}
// Reversing a source also moves its start anchor; a reversal that cannot keep the
// start anchors aligned is rejected.
template <bool SourceA>
bool write_blend_reversal(const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
  auto* blend = document.mutable_find<BlendIntent>(owner);
  if (!blend) return false;
  auto candidate = *blend;
  if (!set_blend_source_reversal(document, candidate, SourceA, std::get<bool>(value))) return false;
  *blend = std::move(candidate);
  return true;
}
template <bool SourceA>
constexpr AuthoredProperty blend_reversal_property(std::string_view id) {
  auto property = flag_property<blend_intent_member<SourceA ? &BlendIntent::reverse_a : &BlendIntent::reverse_b>>(id);
  // Decoding assigns the flag; the start anchors are stored as they were saved.
  property.store = property.write;
  property.write = write_blend_reversal<SourceA>;
  return property;
}
constexpr AuthoredProperty blend_align_property() {
  AuthoredProperty property{kBlendAlign, AnimationValueType::text};
  property.read = read_blend_align;
  property.write = write_blend_align;
  return property;
}

constexpr AuthoredProperty kModeProperties[]{
    mode_property<boolean_intent_member<&BooleanIntent::mode>, boolean_mode_name, parse_boolean_mode>(kBooleanMode),
    // Dormant winding is retained independently of the Mode track's sample order.
    mode_property<boolean_intent_member<&BooleanIntent::compound_winding_rule>, compound_winding_rule_name,
                  parse_compound_winding_rule>(kBooleanCompoundWindingRule),
    // The first base fill entry's Enabled state.
    as_alias(flag_property<boolean_top_fill>(kBooleanBaseFillEnabled)),
    // Punch settings stay authored while another mode is active.
    located_property<kOnComponentOwner<BooleanIntent>, [](auto& boolean) -> auto& { return boolean.punch_direction; }>(
        kBooleanPunchDirection, -3600.0, 3600.0),
    flag_property<boolean_intent_member<&BooleanIntent::punch_use_motion>>(kBooleanPunchUseMotion),
    mode_property<boolean_intent_member<&BooleanIntent::punch_exit>, punch_exit_name, parse_punch_exit>(kBooleanPunchExit),
    mode_property<boolean_intent_member<&BooleanIntent::punch_output>, punch_output_name, parse_punch_output>(
        kBooleanPunchOutput),
    mode_property<blend_intent_member<&BlendIntent::spacing_mode>, blend_spacing_name, parse_blend_spacing>(kBlendSpacingMode),
    mode_property<blend_intent_member<&BlendIntent::color_space>, blend_color_space_name, parse_blend_color_space>(
        kBlendColorSpace),
    flag_property<blend_intent_member<&BlendIntent::longest_hue_route>>(kBlendLongestHueRoute),
    blend_align_property(),
    flag_property<blend_intent_member<&BlendIntent::reverse_spine>>(kBlendReverseSpine),
    flag_property<blend_intent_member<&BlendIntent::reverse_stacking>>(kBlendReverseStacking),
    mode_property<blend_intent_member<&BlendIntent::shape_spline>, blend_spline_name, parse_blend_spline>(
        kBlendShapeSpline),
    mode_property<blend_intent_member<&BlendIntent::color_spline>, blend_spline_name, parse_blend_spline>(
        kBlendColorSpline),
    mode_property<blend_intent_member<&BlendIntent::draw_order>, generated_draw_order_name,
                  parse_generated_draw_order>(kBlendDrawOrder),
    mode_property<text_intent_member<&TextIntent::draw_order>, generated_draw_order_name,
                  parse_generated_draw_order>(kTextDrawOrder),
    seed_property<blend_intent_member<&BlendIntent::draw_order_seed>>(kBlendDrawOrderSeed),
    seed_property<text_intent_member<&TextIntent::draw_order_seed>>(kTextDrawOrderSeed),
    // A Text Fields list's number printing (data-sources.md 9.5).
    mode_property<text_intent_member<&TextIntent::field_decimals>, text_field_decimals_name,
                  parse_text_field_decimals>(kTextFieldDecimals),
    mode_property<text_intent_member<&TextIntent::field_decimal_sign>, text_field_decimal_sign_name,
                  parse_text_field_decimal_sign>(kTextFieldDecimalSign),
    // How a file a Data Source chose sits in the image's frame (data-sources.md 6.4).
    mode_property<image_fit_member, image_fit_name, parse_image_fit>(kImageFit),
    flag_property<blend_intent_member<&BlendIntent::combine_effects>>(kBlendCombineEffects),
    bounded_number_property<blend_intent_member<&BlendIntent::range_start>>(kBlendRangeStart, 0.0, 1.0),
    bounded_number_property<blend_intent_member<&BlendIntent::range_end>>(kBlendRangeEnd, 0.0, 1.0),
    bounded_number_property<blend_intent_member<&BlendIntent::range_offset>>(
        kBlendRangeOffset, -kBlendRangeOffsetLimit, kBlendRangeOffsetLimit),
    flag_property<blend_intent_member<&BlendIntent::range_map_full>>(kBlendRangeMapFull),
    flag_property<blend_intent_member<&BlendIntent::range_wrap>>(kBlendRangeWrap),
    blend_reversal_property<true>(kBlendReverseA),
    blend_reversal_property<false>(kBlendReverseB),
    mode_property<loom_connection, loom_connection_name, parse_loom_connection>(kLoomConnection),
    mode_property<loom_spline, blend_spline_name, parse_blend_spline>(kLoomSpline),
    mode_property<spirograph_alignment, spirograph_alignment_name, parse_spirograph_alignment>(kSpirographAlignment),
    mode_property<wave_waveform, wave_waveform_name, parse_wave_waveform>(kWaveWaveform),
    mode_property<wave_bias, wave_bias_name, parse_wave_bias>(kWaveBias),
    mode_property<field_kind, field_kind_name, parse_field_kind>(kFieldKind),
};
// Carried by every object that supports a geometry output.
constexpr AuthoredProperty kGeometryOutputProperties[]{
    mode_property<geometry_output, geometry_output_name, parse_geometry_output>(kGeometryOutput),
};
