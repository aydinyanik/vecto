#pragma once
// Builds the path tracer's RayCamera from the artboard camera (core::CameraView).
#include "ray_camera.hpp"
#include "film_mapping.hpp"
#include "vecto/core/spatial.hpp"

namespace vecto::solid {
// Film-normalized (u,v) in [0,1]^2 -> artboard pixels. The canvas maps its visible
// region of the artboard here; the default covers the whole camera view.
[[nodiscard]] FilmMapping artboard_film(const core::CameraView&) noexcept;
// The film covering an axis-aligned artboard rectangle.
[[nodiscard]] FilmMapping film_for_region(core::Rect artboard_region) noexcept;
// Renderer world from artboard spatial points: (x,-y,-z) * kWorldUnitsPerPixel.
[[nodiscard]] core::SpatialMatrix world_from_artboard() noexcept;
// `nearest_scene_depth` is the smallest view depth of the scene's bounds. Views that
// do not clip depth (the implicit front view) start their rays just before it.
// Thin-lens depth of field uses the card renderer's lens: entrance-pupil diameter
// focal length / f-stop and focus distance, with the aperture scaled so the blur
// circle equals the cards' (spatial_scene.cpp card_depth_of_field). A perspective camera's lens
// distortion (camera_view_lens) bends its rays exactly as it redistorts its cards (TRACK-004).
// Throws std::runtime_error for a singular view transform.
[[nodiscard]] RayCamera make_ray_camera(const core::CameraView&, const FilmMapping&,
    double nearest_scene_depth = 0);
}
