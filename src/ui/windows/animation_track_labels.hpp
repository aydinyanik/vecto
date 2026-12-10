#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/color_component_animation.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/stroke_dash_animation.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/node_profile_animation.hpp"
#include "vecto/core/deformer_noise_profile_animation.hpp"
#include <QtCore/QString>

namespace vecto::ui::windows {
QString noise_animation_field_label(const core::ScalarNoiseSettings& noise,std::string_view field);
QString component_track_label(const core::Document& document,const core::AnimationTrack& track);
} // namespace vecto::ui::windows
