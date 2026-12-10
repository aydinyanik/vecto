# Authored raster-effect settings and their property metadata.
target_sources(vecto_model PRIVATE
    src/document/coordinate_space.cpp
    src/document/lens_distortion.cpp
    src/document/swirl.cpp
    src/document/light_wrap.cpp
    src/document/morphology_profile.cpp
    src/document/tone.cpp src/document/speed_lines.cpp src/evaluation/speed_lines_effect_evaluation.cpp
    src/document/rain_drops.cpp src/evaluation/rain_drops_effect_evaluation.cpp
    src/evaluation/vignette_effect_evaluation.cpp
    src/document/lens_flare.cpp
    src/document/lens_flare_looks.cpp
    src/document/lens_flare_lens_kit.cpp
    src/document/lens_flare_look_builders.cpp
    src/document/lens_flare_presets.cpp
    src/document/lens_flare_preset_codec.cpp
    src/document/lens_flare_preset_library.cpp
    src/document/lens_flare_preset_library_textured.cpp
    src/document/lens_flare_preset_library_elements.cpp
    src/document/lens_flare_preset_library_catalog.cpp
    src/document/lens_flare_preset_library_anamorphic.cpp
    src/document/lens_flare_preset_library_cinematic.cpp
    src/document/lens_flare_preset_library_sun_sky.cpp
    src/document/lens_flare_preset_library_practical.cpp
    src/document/lens_flare_preset_library_vintage.cpp
    src/document/lens_flare_preset_library_sci_fi.cpp
    src/document/lens_flare_preset_library_stylized.cpp
    src/document/lens_flare_preset_library_subtle.cpp
    src/document/lens_flare_dynamics.cpp
    src/document/lens_flare_variations.cpp
    src/document/lens_flare_groups.cpp
    src/document/lens_flare_layout.cpp
    src/document/lens_flare_population.cpp
    src/document/lens_flare_spots.cpp
    src/document/lens_flare_layout_kinds.cpp
    src/document/lens_flare_layout_features.cpp
    src/document/lens_flare_edit.cpp
    src/document/lens_flare_codec.cpp
    src/document/lens_flare_authored_properties.cpp
    src/document/lens_flare_textures.cpp
    src/document/lens_flare_textures_optical.cpp
    src/document/lens_flare_moon_surface.cpp
    src/document/lens_flare_texture_marks.cpp
    src/document/lens_flare_textures_surface.cpp
    src/document/lens_flare_textures_surface_frost.cpp
    src/document/lens_flare_textures_surface_wear.cpp
    src/evaluation/lens_flare_effect_evaluation.cpp
    src/evaluation/scene_populations.cpp
    src/document/st_map.cpp
    src/document/procedural_texture.cpp
    src/document/focus_blur.cpp src/document/focus_blur_depth_source.cpp
    src/document/reaction_diffusion.cpp
    src/document/lenia.cpp
    src/document/flow_blur.cpp src/document/compression_cleanup.cpp src/document/round_corners.cpp src/document/distance_fx.cpp src/document/ambient_occlusion_fx.cpp src/document/curvature_fx.cpp src/document/stroke_fx.cpp src/document/ink_lines.cpp src/document/deflicker.cpp src/document/fx_baker.cpp src/document/compression_analysis.cpp src/document/crosshatch.cpp src/document/display_effect.cpp src/document/kuwahara.cpp src/document/sharpen.cpp src/document/video_denoise.cpp src/evaluation/video_provenance.cpp src/evaluation/video_denoise_pending.cpp src/evaluation/evaluated_input.cpp src/document/refine_matte.cpp src/document/seamless_blend.cpp
    src/document/sdf_blend_effect.cpp
    src/document/halftone_fx.cpp src/evaluation/halftone_effect_evaluation.cpp
    src/document/flood_fill_fx.cpp
    src/document/vignette_effect.cpp
    src/document/nan_cleanup_effect.cpp
    src/document/color_simplify.cpp src/document/remove_small_details.cpp
    src/document/mosaic.cpp
    src/document/edge_smoothing.cpp
    src/document/recursive_repeat.cpp
    src/application/layer_3d_property_definitions.cpp
    src/application/particle_3d_property_definitions.cpp)
