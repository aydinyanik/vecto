// These channels already stage their own typed keys in apply_edits. Everything
// else uses the ordinary setter on a disposable candidate before staging a key.
bool property_keys_staged_separately(const Document& document, const Uuid& owner,
                                    std::string_view property) {
  if (text_typography_property(property) || procedural_animation_property(property) ||
      procedural_reference_property(property) || is_layout_property(property)) return true;
  if (property.starts_with(kInflatePrefix) || property.starts_with(kAngleSnapPrefix) ||
      property == kCurlConnectedNetwork || property == kCurlAmount ||
      property.starts_with(kGridSnapPrefix) || property == kStrokeWidthScale ||
      property.starts_with(kSpirographPrefix) || property.starts_with(kWavePrefix) ||
      property.starts_with(kJuliaPrefix) ||
      property.starts_with(kMobiusPrefix) || property.starts_with("radial.") ||
      property.starts_with(kTransformPrefix) || property.starts_with("scalar_noise.") ||
      property == kBlendReverseSpine || property == kBlendReverseStacking ||
      property == kBlendCombineEffects || property == kBlendLongestHueRoute ||
      property == kBlendRangeStart || property == kBlendRangeEnd ||
      property == kBlendRangeOffset || property == kBlendRangeMapFull ||
      property == kBlendRangeWrap ||
      property == kBlendReverseA || property == kBlendReverseB ||
      property == kBlendColorSpace || property == kBlendSpacingMode || property == kBlendAlign ||
      property == kBlendDrawOrder || property == kBlendShapeSpline || property == kBlendColorSpline ||
      property.starts_with("boolean.") || property == "filter_layer.application" ||
      property.starts_with("loom.") || property == kKnifeOutlineCutEdges ||
      property == kRopeStretchiness || property == kFieldKind || property == kFieldInvert ||
      property == kFieldIndexSingleFull || property.starts_with("highlight.") ||
      property.starts_with("trim.") || property.starts_with("cross_cut.") ||
      property.starts_with("growth.") || property.starts_with("circle_packing.") ||
      property.starts_with("image_trace.") || property.starts_with("halftone.") || property == kMorphProgress ||
      property == kGeometryOutput || property.starts_with(kGeneratedOutputPrefix) ||
      property.starts_with("extend.") || property.starts_with("resampler.") ||
      property.starts_with("flow.") || property == kGenerateLineJoin) return true;
  if (const auto* primitive = document.find_primitive(owner)) {
    if ((primitive->kind == PrimitiveKind::tetromino &&
         (property == kPrimitiveSize || property == kPrimitiveTetrominoShape ||
          property == kPrimitiveCornerRadius)) ||
        (primitive->kind == PrimitiveKind::rose &&
         (property == kPrimitiveRadius || property == kPrimitiveStartAngle ||
          property == kPrimitiveRoseNumerator || property == kPrimitiveRoseDenominator)) ||
        (primitive->kind == PrimitiveKind::maurer_rose &&
         (property == kPrimitiveRadius || property == kPrimitiveStartAngle ||
          property == kPrimitiveMaurerRoseN || property == kPrimitiveMaurerRoseD)) ||
        (primitive->kind == PrimitiveKind::lissajous &&
         (property == kPrimitiveWidth || property == kPrimitiveHeight ||
          property == kPrimitiveLissajousFrequencyX || property == kPrimitiveLissajousFrequencyY ||
          property == kPrimitiveLissajousPhase)) ||
        (primitive->kind == PrimitiveKind::hypocycloid &&
         (property == kPrimitiveRadius || property == kPrimitiveHypocycloidCusps ||
          property == kPrimitiveHypocycloidLevels || property == kPrimitiveHypocycloidPhase)) ||
        (primitive->kind == PrimitiveKind::fractal_curve &&
         (property == kPrimitiveWidth || property == kPrimitiveHeight ||
          property == kPrimitiveFractalAlgorithm || property == kPrimitiveFractalOrder ||
          property == kPrimitiveCornerRadius)) ||
        (primitive->kind == PrimitiveKind::pattern_grid &&
         (pattern_grid_property(property) || property == kPrimitiveWidth ||
          property == kPrimitiveHeight))) return true;
  }
  const auto* effector = document.find_effector(owner);
  if (document.find_field(owner) && sound_field_property(property)) return true;
  return effector && (effector->kind == EffectorKind::sampler ||
      effector->kind == EffectorKind::sound || effector->kind == EffectorKind::text) &&
      property.starts_with("effector.");
}

bool generic_property_keyed(const Document& document, const Uuid& owner,
                            std::string_view property, bool auto_key) {
  return animation_edit_keys(document, owner, property, auto_key) &&
      animatable_property_type(document, owner, property).has_value() &&
      !property_keys_staged_separately(document, owner, property);
}
