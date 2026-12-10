#pragma once
#include "image_link_job.hpp"
namespace vecto::ui::windows {
[[nodiscard]] PreparedImage prepare_gltf_reference(core::ImageIntent,bool accept_changes,std::stop_token);
}
