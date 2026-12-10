#pragma once
#include "particles_3d_vulkan.hpp"
namespace vecto::renderer::particles3d {
bool record_depth_sort(Cache&,Slot&,const Push&,const std::shared_ptr<solid::RenderBudget>&);
}
