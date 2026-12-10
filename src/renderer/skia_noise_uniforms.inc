// `tiling` describes the Pattern tile a Seamless noise repeats with;
// `map` must then already lead into the tiling's domain.
// `controls` holds per-pixel Offset, Scale X/Y and Rotation shaders (Field-driven noise).
bool bind_noise_uniforms(SkRuntimeShaderBuilder& builder,const SkRuntimeEffect& effect,
    const core::ScalarNoiseSettings& noise,core::AffineTransform map,
    core::EvaluationQuality quality,core::Point dx,core::Point dy,
    const core::ScalarNoiseTiling* tiling=nullptr,
    const NoiseShaderControls* controls=nullptr) {
  const auto put=[&](const char* name,const auto& value) {
    if(effect.findUniform(name))builder.uniform(name)=value;
  };
  const auto pair=[](double x,double y){return std::array<float,2>{float(x),float(y)};};
  put("map0",pair(map.a,map.c));put("map1",pair(map.b,map.d));put("map2",pair(map.tx,map.ty));
  put("seed",shader_noise_seed(noise.seed));put("seed3",noise.seed);
  put("scale",float(noise.frequency));put("noiseOffset",pair(noise.offset_x,noise.offset_y));
  const unsigned limit=quality==core::EvaluationQuality::interactive?3U:quality==core::EvaluationQuality::preview?6U:8U;
  put("octaves",float(std::min(noise.octaves,limit)));put("gain",float(noise.roughness));
  put("family",float(noise.family));put("contrast",float(noise.contrast));
  put("useW",noise.use_w?1.0f:0.0f);put("noiseW",float(noise.w));
  put("cellularOutput",float(noise.cellular_output));put("cellularMetric",float(noise.cellular_metric));
  put("minkowskiExponent",float(noise.minkowski_exponent));put("cellularSmoothness",float(noise.cellular_smoothness));
  put("gaborBandwidth",float(noise.gabor_bandwidth));put("gaborFrequency",float(noise.gabor_frequency));
  put("gaborAnisotropy",float(noise.gabor_anisotropy));put("gaborAngle",float(noise.gabor_angle));
  put("phasorNormalization",float(noise.phasor_normalization));put("phasorPhase",float(std::remainder(noise.phasor_phase,1.0)));
  put("boxSoftness",float(noise.box_softness));put("rippleSpacing",float(noise.ripple_spacing));
  put("rippleDamping",float(noise.ripple_damping));put("ripplePhase",float(std::remainder(noise.ripple_phase,1.0)));
  put("spotDensity",float(noise.spot_density));put("spotRadius",float(noise.spot_radius));put("spotSoftness",float(noise.spot_softness));
  put("scratchWidth",float(noise.scratch_width));put("scratchWaviness",float(noise.scratch_waviness));
  put("scratchDensity",float(noise.scratch_density));put("stoneDistortion",float(noise.stone_distortion));
  put("waveFrequency",float(noise.wave_frequency));put("waveFrequencyVariation",float(noise.wave_frequency_variation));
  put("waveAngle",float(std::remainder(noise.wave_angle,360.0)));put("waveAngleVariation",float(noise.wave_angle_variation));
  put("wavePhase",float(std::remainder(noise.wave_phase,1.0)));
  put("pixelDx",pair(dx.x,dx.y));put("pixelDy",pair(dy.x,dy.y));
  if(tiling)put("tileLattice",tiling->lattice);
  // A tiled (Seamless) noise keeps its period lattice: no turn, and per-pixel controls
  // would break the repeat, so they apply only to free noise.
  auto domain=core::scalar_noise_domain(noise);
  if(tiling)domain.rotation=0;
  const auto shape=core::scalar_noise_shape(domain);
  put("noiseShape",std::array<float,4>{float(shape[0]),float(shape[1]),float(shape[2]),float(shape[3])});
  put("noiseScaleXY",pair(noise.scale_x,noise.scale_y));
  put("noiseRotation",float(std::remainder(noise.rotation,360.0)));
  const bool controlled=controls&&!tiling;
  const auto control=[&](const char* name,const sk_sp<SkShader>& shader) {
    const bool used=controlled&&shader;
    if(effect.findChild(name))builder.child(name)=used?shader:SkShaders::Color(SK_ColorBLACK);
    return used?1.0f:0.0f;
  };
  put("noiseControlled",std::array<float,4>{
      control("noiseOffsetX",controlled?controls->offset_x:nullptr),
      control("noiseOffsetY",controlled?controls->offset_y:nullptr),
      control("noiseScaleX",controlled?controls->scale_x:nullptr),
      control("noiseScaleY",controlled?controls->scale_y:nullptr)});
  put("noiseControlledRotation",control("noiseRotationAt",controlled?controls->rotation:nullptr));
  return bind_noise_remap(builder,noise.remap);
}
