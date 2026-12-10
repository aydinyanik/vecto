#include "effect_menu.hpp"
#include "attribute_tooltips.hpp"

#include <algorithm>

namespace vecto::ui::windows {

void populate_effect_menu(QMenu* fx_menu,
                                 std::function<void(core::EffectType)> add_effect,
                                  const QString& action_prefix,
                                  const QString& menu_prefix,
                                  EffectMenuPreview preview,
                                  std::function<bool(core::EffectType)> include) {
const auto add_effect_action = [&add_effect, &action_prefix, &preview, &include](QMenu& menu, QString label,
    QString object_name, core::EffectType type) {
  if (include && !include(type)) return;
  auto* action = menu.addAction(std::move(label));
  action->setObjectName(action_prefix + object_name);
  action->setData(static_cast<int>(type));
  if (core::is_procedural_texture(type)) {
    action->setToolTip(attribute_tooltip(object_name));
    menu.setToolTipsVisible(true);
  }
  if (type == core::EffectType::group) {
    action->setToolTip(attribute_tooltip(QStringLiteral("FxGroupHierarchy")));
    menu.setToolTipsVisible(true);
  }
  if (type == core::EffectType::fx_graph) {
    action->setToolTip(attribute_tooltip(QStringLiteral("AddFxGraph")));
    menu.setToolTipsVisible(true);
  }
  if (core::is_ocio_effect(type)) {
    action->setToolTip(attribute_tooltip(object_name));
    menu.setToolTipsVisible(true);
  }
  if (type == core::EffectType::focus_blur) {
    action->setToolTip(attribute_tooltip(QStringLiteral("AddFocusBlur")));
    menu.setToolTipsVisible(true);
  }
  if (type == core::EffectType::remove_small_details) {
    action->setToolTip(attribute_tooltip(QStringLiteral("AddRemoveSmallDetails")));
    menu.setToolTipsVisible(true);
  }
  if (type == core::EffectType::high_pass) {
    action->setToolTip(attribute_tooltip(QStringLiteral("AddHighPass")));
    menu.setToolTipsVisible(true);
  }
  if (type == core::EffectType::compression_cleanup) {
    action->setToolTip(attribute_tooltip(QStringLiteral("AddCompressionCleanup")));
    menu.setToolTipsVisible(true);
  }
  if (type == core::EffectType::flow_blur) {
    action->setToolTip(attribute_tooltip(QStringLiteral("AddFlowBlur")));
    menu.setToolTipsVisible(true);
  }
  if (type == core::EffectType::display) {
    action->setToolTip(attribute_tooltip(QStringLiteral("AddDisplay")));
    menu.setToolTipsVisible(true);
  }
  if (type == core::EffectType::ink_lines) {
    action->setToolTip(attribute_tooltip(QStringLiteral("AddInkLines")));
    menu.setToolTipsVisible(true);
  }
  if (type == core::EffectType::deflicker) {
    action->setToolTip(attribute_tooltip(QStringLiteral("AddDeflicker")));
    menu.setToolTipsVisible(true);
  }
  if (type == core::EffectType::nan_cleanup) {
    action->setToolTip(attribute_tooltip(QStringLiteral("AddNanCleanup")));
    menu.setToolTipsVisible(true);
  }
  if (type == core::EffectType::fx_reference) {
    action->setToolTip(attribute_tooltip(QStringLiteral("AddFxReference")));
    menu.setToolTipsVisible(true);
  }
  if (type == core::EffectType::fx_baker) {
    action->setToolTip(attribute_tooltip(QStringLiteral("AddFxBaker")));
    menu.setToolTipsVisible(true);
  }
  if (type == core::EffectType::crosshatch) {
    action->setToolTip(attribute_tooltip(QStringLiteral("AddCrosshatch")));
    menu.setToolTipsVisible(true);
  }
  if (type == core::EffectType::halftone) {
    action->setToolTip(attribute_tooltip(QStringLiteral("AddHalftone")));
    menu.setToolTipsVisible(true);
  }
  QObject::connect(action, &QAction::triggered, &menu, [add_effect, type, preview] {
    if (preview) preview(std::nullopt);
    add_effect(type);
  });
};
add_effect_action(*fx_menu, QStringLiteral("FX Group"),
                  QStringLiteral("AddFxGroup"), core::EffectType::group);
add_effect_action(*fx_menu, QStringLiteral("FX Graph"), QStringLiteral("AddFxGraph"), core::EffectType::fx_graph);
add_effect_action(*fx_menu, QStringLiteral("FX Reference"), QStringLiteral("AddFxReference"), core::EffectType::fx_reference);
add_effect_action(*fx_menu, QStringLiteral("FX Baker"),
                  QStringLiteral("AddFxBaker"), core::EffectType::fx_baker);
fx_menu->addSeparator();
// Categories and their entries are ordered by typical usage, most common first.
const auto add_category = [fx_menu, &menu_prefix](QString title, QString object_name) {
  auto* menu = fx_menu->addMenu(std::move(title));
  menu->setObjectName(menu_prefix + object_name);
  return menu;
};
auto* shadow_glow_menu = add_category(QStringLiteral("Shadow && Glow"), QStringLiteral("FxShadowGlowMenu"));
add_effect_action(*shadow_glow_menu, QStringLiteral("Drop Shadow"), QStringLiteral("AddDropShadow"), core::EffectType::drop_shadow);
add_effect_action(*shadow_glow_menu, QStringLiteral("Inner Shadow"), QStringLiteral("AddInnerShadow"), core::EffectType::inner_shadow);
add_effect_action(*shadow_glow_menu, QStringLiteral("Outer Glow"), QStringLiteral("AddOuterGlow"), core::EffectType::outer_glow);
add_effect_action(*shadow_glow_menu, QStringLiteral("Inner Glow"), QStringLiteral("AddInnerGlow"), core::EffectType::inner_glow);
shadow_glow_menu->addSeparator();
add_effect_action(*shadow_glow_menu, QStringLiteral("Bevel / Emboss"), QStringLiteral("AddBevelEmboss"), core::EffectType::bevel_emboss);
add_effect_action(*shadow_glow_menu, QStringLiteral("Stroke"), QStringLiteral("AddStroke"), core::EffectType::stroke);
add_effect_action(*shadow_glow_menu, QStringLiteral("Projected Shadow"), QStringLiteral("AddProjectedShadow"), core::EffectType::projected_shadow);
add_effect_action(*shadow_glow_menu, QStringLiteral("Tone / Highlight"), QStringLiteral("AddTone"), core::EffectType::tone);
auto* blur_menu = add_category(QStringLiteral("Blur && Sharpen"), QStringLiteral("FxBlurMenu"));
add_effect_action(*blur_menu, QStringLiteral("High Pass"), QStringLiteral("AddHighPass"), core::EffectType::high_pass);
add_effect_action(*blur_menu, QStringLiteral("Gaussian Blur"), QStringLiteral("AddGaussianBlur"), core::EffectType::gaussian_blur);
add_effect_action(*blur_menu, QStringLiteral("Motion Blur"), QStringLiteral("AddMotionBlur"), core::EffectType::motion_blur);
add_effect_action(*blur_menu, QStringLiteral("Directional Blur"), QStringLiteral("AddDirectionalBlur"), core::EffectType::directional_blur);
add_effect_action(*blur_menu, QStringLiteral("Flow Blur"), QStringLiteral("AddFlowBlur"), core::EffectType::flow_blur);
add_effect_action(*blur_menu, QStringLiteral("Slope Blur"), QStringLiteral("AddSlopeBlur"), core::EffectType::slope_blur);
add_effect_action(*blur_menu, QStringLiteral("Radial Blur"), QStringLiteral("AddRadialBlur"), core::EffectType::radial_blur);
add_effect_action(*blur_menu, QStringLiteral("Lens Blur"), QStringLiteral("AddLensBlur"), core::EffectType::lens_blur);
add_effect_action(*blur_menu, QStringLiteral("Depth of Field"), QStringLiteral("AddFocusBlur"), core::EffectType::focus_blur);
add_effect_action(*blur_menu, QStringLiteral("Path Blur"), QStringLiteral("AddPathBlur"), core::EffectType::path_blur);
blur_menu->addSeparator();
add_effect_action(*blur_menu, QStringLiteral("Compression Cleanup"), QStringLiteral("AddCompressionCleanup"), core::EffectType::compression_cleanup);
add_effect_action(*blur_menu, QStringLiteral("Video Denoise"), QStringLiteral("AddVideoDenoise"), core::EffectType::video_denoise);
add_effect_action(*blur_menu, QStringLiteral("Deflicker"), QStringLiteral("AddDeflicker"), core::EffectType::deflicker);
add_effect_action(*blur_menu, QStringLiteral("NaN Cleanup"), QStringLiteral("AddNanCleanup"), core::EffectType::nan_cleanup);
add_effect_action(*blur_menu, QStringLiteral("Sharpen"), QStringLiteral("AddSharpen"), core::EffectType::sharpen);
auto* color_correction_menu = add_category(QStringLiteral("Color Correction"), QStringLiteral("FxColorCorrectionMenu"));
add_effect_action(*color_correction_menu, QStringLiteral("Hue / Saturation / Luminance"), QStringLiteral("AddHueSaturationLuminance"), core::EffectType::hue_saturation_luminance);
add_effect_action(*color_correction_menu, QStringLiteral("Brightness / Contrast / Gamma"), QStringLiteral("AddBrightnessContrastGamma"), core::EffectType::brightness_contrast_gamma);
add_effect_action(*color_correction_menu, QStringLiteral("Levels"), QStringLiteral("AddLevels"), core::EffectType::levels);
add_effect_action(*color_correction_menu, QStringLiteral("Curves"), QStringLiteral("AddCurves"), core::EffectType::curves);
add_effect_action(*color_correction_menu, QStringLiteral("Shadows / Highlights"), QStringLiteral("AddShadowsHighlights"), core::EffectType::shadows_highlights);
add_effect_action(*color_correction_menu, QStringLiteral("Temperature / Tint"), QStringLiteral("AddTemperatureTint"), core::EffectType::temperature_tint);
color_correction_menu->addSeparator();
add_effect_action(*color_correction_menu, QStringLiteral("HSV Curves"), QStringLiteral("AddHsvCurves"), core::EffectType::hsv_curves);
add_effect_action(*color_correction_menu, QStringLiteral("Auto Gain"), QStringLiteral("AddAutoGain"), core::EffectType::auto_gain);
auto* ocio_menu = add_category(QStringLiteral("Color Management"), QStringLiteral("FxOcioMenu"));
add_effect_action(*ocio_menu, QStringLiteral("OCIO Color Space Transform"), QStringLiteral("Addocio_color_space"), core::EffectType::ocio_color_space);
add_effect_action(*ocio_menu, QStringLiteral("OCIO LUT / File Transform"), QStringLiteral("Addocio_file"), core::EffectType::ocio_file);
add_effect_action(*ocio_menu, QStringLiteral("OCIO Look / Named Transform"), QStringLiteral("Addocio_look"), core::EffectType::ocio_look);
add_effect_action(*ocio_menu, QStringLiteral("OCIO Display / View Transform"), QStringLiteral("Addocio_display"), core::EffectType::ocio_display);
add_effect_action(*ocio_menu, QStringLiteral("ASC CDL"), QStringLiteral("Addocio_cdl"), core::EffectType::ocio_cdl);
auto* color_mapping_menu = add_category(QStringLiteral("Color Mapping"), QStringLiteral("FxColorMappingMenu"));
add_effect_action(*color_mapping_menu, QStringLiteral("Color Overlay"), QStringLiteral("AddColorOverlay"), core::EffectType::color_overlay);
add_effect_action(*color_mapping_menu, QStringLiteral("Gradient Map"), QStringLiteral("AddGradientMap"), core::EffectType::gradient_map);
add_effect_action(*color_mapping_menu, QStringLiteral("Color Replace"), QStringLiteral("AddColorReplace"), core::EffectType::color_replace);
add_effect_action(*color_mapping_menu, QStringLiteral("Posterize"), QStringLiteral("AddPosterize"), core::EffectType::posterize);
add_effect_action(*color_mapping_menu, QStringLiteral("Threshold"), QStringLiteral("AddThreshold"), core::EffectType::threshold);
add_effect_action(*color_mapping_menu, QStringLiteral("Invert Colors"), QStringLiteral("AddInvertColors"), core::EffectType::invert_colors);
add_effect_action(*color_mapping_menu, QStringLiteral("Color Palette / Quantize"), QStringLiteral("AddColorPalette"), core::EffectType::color_palette);
add_effect_action(*color_mapping_menu, QStringLiteral("Channel Shuffle"), QStringLiteral("AddChannelShuffle"), core::EffectType::channel_shuffle);
auto* light_lens_menu = add_category(QStringLiteral("Light && Lens"), QStringLiteral("FxLightLensMenu"));
add_effect_action(*light_lens_menu, QStringLiteral("Bloom"), QStringLiteral("AddBloom"), core::EffectType::bloom);
add_effect_action(*light_lens_menu, QStringLiteral("Vignette"), QStringLiteral("AddVignette"), core::EffectType::vignette);
add_effect_action(*light_lens_menu, QStringLiteral("Exponential Glow"), QStringLiteral("AddExponentialGlow"), core::EffectType::exponential_glow);
add_effect_action(*light_lens_menu, QStringLiteral("Light Rays"), QStringLiteral("AddLightRays"), core::EffectType::light_rays);
add_effect_action(*light_lens_menu, QStringLiteral("Spectral Refraction"), QStringLiteral("AddSpectralRefraction"), core::EffectType::spectral_refraction);
add_effect_action(*light_lens_menu, QStringLiteral("Streaks"), QStringLiteral("AddStreaks"), core::EffectType::streaks);
add_effect_action(*light_lens_menu, QStringLiteral("Halation"), QStringLiteral("AddHalation"), core::EffectType::halation);
add_effect_action(*light_lens_menu, QStringLiteral("Light Wrap"), QStringLiteral("AddLightWrap"), core::EffectType::light_wrap);
add_effect_action(*light_lens_menu, QStringLiteral("Lens Flare"), QStringLiteral("AddLensFlare"), core::EffectType::lens_flare);
add_effect_action(*light_lens_menu, QStringLiteral("Chromatic Aberration"), QStringLiteral("AddChromaticAberration"), core::EffectType::chromatic_aberration);
auto* distort_menu = add_category(QStringLiteral("Distort"), QStringLiteral("FxDistortMenu"));
add_effect_action(*distort_menu, QStringLiteral("Transform"), QStringLiteral("AddTransformEffect"), core::EffectType::transform);
add_effect_action(*distort_menu, QStringLiteral("ST Map"), QStringLiteral("AddStMap"), core::EffectType::st_map);
add_effect_action(*distort_menu, QStringLiteral("Corner Pin"), QStringLiteral("AddCornerPin"), core::EffectType::corner_pin);
add_effect_action(*distort_menu, QStringLiteral("Swirl"), QStringLiteral("AddSwirl"), core::EffectType::swirl);
add_effect_action(*distort_menu, QStringLiteral("Lens Distortion"), QStringLiteral("AddLensDistortion"), core::EffectType::lens_distortion);
add_effect_action(*distort_menu, QStringLiteral("Noise Deform"), QStringLiteral("AddNoiseDeform"), core::EffectType::noise_deform);
distort_menu->addSeparator();
add_effect_action(*distort_menu, QStringLiteral("Coordinate Space"), QStringLiteral("AddCoordinateSpace"), core::EffectType::coordinate_space);
add_effect_action(*distort_menu, QStringLiteral("Kaleidoscope"), QStringLiteral("AddKaleidoscope"), core::EffectType::kaleidoscope);
add_effect_action(*distort_menu, QStringLiteral("Recursive Repeat"), QStringLiteral("AddRecursiveRepeat"), core::EffectType::recursive_repeat);
add_effect_action(*distort_menu, QStringLiteral("Slice"), QStringLiteral("AddSlice"), core::EffectType::slice);
distort_menu->addSeparator();
add_effect_action(*distort_menu, QStringLiteral("Organic Flow"), QStringLiteral("AddOrganicFlow"), core::EffectType::organic_flow);
auto* matte_edge_menu = add_category(QStringLiteral("Matte && Edge"), QStringLiteral("FxMatteEdgeMenu"));
add_effect_action(*matte_edge_menu, QStringLiteral("Delta Keyer"), QStringLiteral("AddDeltaKeyer"), core::EffectType::delta_keyer);
add_effect_action(*matte_edge_menu, QStringLiteral("Refine Matte"), QStringLiteral("AddRefineMatte"), core::EffectType::refine_matte);
add_effect_action(*matte_edge_menu, QStringLiteral("Un-multiply"), QStringLiteral("AddUnmultiply"), core::EffectType::unmultiply);
add_effect_action(*matte_edge_menu, QStringLiteral("Seamless Blend"), QStringLiteral("AddSeamlessBlend"), core::EffectType::seamless_blend);
matte_edge_menu->addSeparator();
add_effect_action(*matte_edge_menu, QStringLiteral("Erode / Dilate"), QStringLiteral("AddErodeDilate"), core::EffectType::erode_dilate);
add_effect_action(*matte_edge_menu, QStringLiteral("Round Corners"), QStringLiteral("AddRoundCorners"), core::EffectType::round_corners);
add_effect_action(*matte_edge_menu, QStringLiteral("Edge Smoothing"), QStringLiteral("AddEdgeSmoothing"), core::EffectType::edge_smoothing);
add_effect_action(*matte_edge_menu, QStringLiteral("SDF Blend"), QStringLiteral("AddSdfBlend"), core::EffectType::sdf_blend);
auto* transition_time_menu = add_category(QStringLiteral("Transition && Time"), QStringLiteral("FxTransitionTimeMenu"));
add_effect_action(*transition_time_menu, QStringLiteral("Transition"), QStringLiteral("AddTransition"), core::EffectType::transition);
add_effect_action(*transition_time_menu, QStringLiteral("Echo"), QStringLiteral("AddEcho"), core::EffectType::echo);
add_effect_action(*transition_time_menu, QStringLiteral("Temporal Shift"), QStringLiteral("AddTemporalShift"), core::EffectType::temporal_shift);
auto* stylize_menu = add_category(QStringLiteral("Stylize"), QStringLiteral("FxStylizeMenu"));
add_effect_action(*stylize_menu, QStringLiteral("Kuwahara"), QStringLiteral("AddKuwahara"), core::EffectType::kuwahara);
add_effect_action(*stylize_menu, QStringLiteral("Display"), QStringLiteral("AddDisplay"), core::EffectType::display);
 add_effect_action(*stylize_menu, QStringLiteral("Crosshatch"), QStringLiteral("AddCrosshatch"), core::EffectType::crosshatch);
add_effect_action(*stylize_menu, QStringLiteral("Halftone"), QStringLiteral("AddHalftone"), core::EffectType::halftone);
add_effect_action(*stylize_menu, QStringLiteral("Ink Lines"), QStringLiteral("AddInkLines"), core::EffectType::ink_lines);
add_effect_action(*stylize_menu, QStringLiteral("Color Simplify"), QStringLiteral("AddColorSimplify"), core::EffectType::color_simplify);
add_effect_action(*stylize_menu, QStringLiteral("Remove Small Details"), QStringLiteral("AddRemoveSmallDetails"), core::EffectType::remove_small_details);
add_effect_action(*stylize_menu, QStringLiteral("Contour Lines"), QStringLiteral("AddContourLines"), core::EffectType::contour_lines);
add_effect_action(*stylize_menu, QStringLiteral("Neighborhood Filter"), QStringLiteral("AddNeighborhoodFilter"), core::EffectType::neighborhood_filter);
add_effect_action(*stylize_menu, QStringLiteral("Reaction Diffusion"), QStringLiteral("AddReactionDiffusion"), core::EffectType::reaction_diffusion);
add_effect_action(*stylize_menu, QStringLiteral("Lenia"), QStringLiteral("AddLenia"), core::EffectType::lenia);
add_effect_action(*stylize_menu, QStringLiteral("Ink Bleed"), QStringLiteral("AddInkBleed"), core::EffectType::ink_bleed);
add_effect_action(*stylize_menu, QStringLiteral("Speed Lines"), QStringLiteral("AddSpeedLines"), core::EffectType::speed_lines);
auto* texture_menu = add_category(QStringLiteral("Texture"), QStringLiteral("FxTextureMenu"));
add_effect_action(*texture_menu, QStringLiteral("Film Grain"), QStringLiteral("AddFilmGrain"), core::EffectType::film_grain);
add_effect_action(*texture_menu, QStringLiteral("Texture Blend"), QStringLiteral("AddTextureBlend"), core::EffectType::texture_blend);
add_effect_action(*texture_menu, QStringLiteral("Noise"), QStringLiteral("AddNoise"), core::EffectType::noise);
add_effect_action(*texture_menu, QStringLiteral("Rain Drops"), QStringLiteral("AddRainDrops"), core::EffectType::rain_drops);
add_effect_action(*texture_menu, QStringLiteral("Surface Map"), QStringLiteral("AddSurfaceMap"), core::EffectType::surface_map);
add_effect_action(*texture_menu, QStringLiteral("Normal Map"), QStringLiteral("AddNormalMap"), core::EffectType::normal_map);
add_effect_action(*texture_menu, QStringLiteral("Distance"), QStringLiteral("AddDistance"), core::EffectType::distance);
add_effect_action(*texture_menu, QStringLiteral("Curvature"), QStringLiteral("AddCurvature"), core::EffectType::curvature);
add_effect_action(*texture_menu, QStringLiteral("Ambient Occlusion"), QStringLiteral("AddAmbientOcclusion"),
    core::EffectType::ambient_occlusion);
add_effect_action(*texture_menu, QStringLiteral("Flood Fill"), QStringLiteral("AddFloodFill"), core::EffectType::flood_fill);
auto* pixel_glitch_menu = add_category(QStringLiteral("Pixel && Glitch"), QStringLiteral("FxPixelGlitchMenu"));
add_effect_action(*pixel_glitch_menu, QStringLiteral("Mosaic"), QStringLiteral("AddMosaic"), core::EffectType::mosaic);
add_effect_action(*pixel_glitch_menu, QStringLiteral("Pixelate"), QStringLiteral("AddPixelate"), core::EffectType::pixelate);
add_effect_action(*pixel_glitch_menu, QStringLiteral("Dither"), QStringLiteral("AddDither"), core::EffectType::dither);
add_effect_action(*pixel_glitch_menu, QStringLiteral("Fragment Shift"), QStringLiteral("AddFragmentShift"), core::EffectType::fragment_shift);
add_effect_action(*pixel_glitch_menu, QStringLiteral("Pixel Sort"), QStringLiteral("AddPixelSort"), core::EffectType::pixel_sort);
add_effect_action(*pixel_glitch_menu, QStringLiteral("Databending"), QStringLiteral("AddDatabend"), core::EffectType::databend);
add_effect_action(*pixel_glitch_menu, QStringLiteral("Datamosh"), QStringLiteral("AddDatamosh"), core::EffectType::datamosh);
if (!include) {
  auto* audio_menu = add_category(QStringLiteral("Audio"), QStringLiteral("FxAudioMenu"));
  audio_menu->setEnabled(false);
} else {
  for (auto* action : fx_menu->actions()) {
    auto* submenu = action->menu();
    if (submenu && std::ranges::none_of(submenu->actions(), [](QAction* entry) { return !entry->isSeparator(); })) {
      fx_menu->removeAction(action);
      submenu->deleteLater();
    }
  }
  while (!fx_menu->actions().isEmpty() && fx_menu->actions().front()->isSeparator())
    fx_menu->removeAction(fx_menu->actions().front());
}
if (preview) new MenuHoverPreview(fx_menu, [preview = std::move(preview)](QAction* action) {
  preview(action && action->data().isValid()
      ? std::optional{static_cast<core::EffectType>(action->data().toInt())} : std::nullopt);
});
}

}  // namespace vecto::ui::windows
