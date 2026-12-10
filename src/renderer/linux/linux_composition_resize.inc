  bool configure_present_scaling(VkSwapchainPresentScalingCreateInfoEXT& scaling) {
    retained_resize_=false;
    if (!swapchain_maintenance_) return true;
    const auto query=reinterpret_cast<PFN_vkGetPhysicalDeviceSurfaceCapabilities2KHR>(
        vkGetInstanceProcAddr(instance_,"vkGetPhysicalDeviceSurfaceCapabilities2KHR"));
    if (!query) return fail("Vulkan surface capability query is unavailable");
    VkSurfacePresentModeEXT mode{};
    mode.sType=VK_STRUCTURE_TYPE_SURFACE_PRESENT_MODE_EXT; mode.presentMode=present_mode_;
    VkPhysicalDeviceSurfaceInfo2KHR info{};
    info.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR;
    info.surface=native_surface_; info.pNext=&mode;
    VkSurfacePresentScalingCapabilitiesEXT capabilities{};
    capabilities.sType=VK_STRUCTURE_TYPE_SURFACE_PRESENT_SCALING_CAPABILITIES_EXT;
    VkSurfaceCapabilities2KHR surface{};
    surface.sType=VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR; surface.pNext=&capabilities;
    if (!check(query(physical_,&info,&surface),"Query presentation scaling")) return false;
    retained_resize_=(capabilities.supportedPresentScaling & VK_PRESENT_SCALING_ONE_TO_ONE_BIT_EXT) &&
        (capabilities.supportedPresentGravityX & VK_PRESENT_GRAVITY_MIN_BIT_EXT) &&
        (capabilities.supportedPresentGravityY & VK_PRESENT_GRAVITY_MIN_BIT_EXT);
    if (retained_resize_) {
      scaling.scalingBehavior=VK_PRESENT_SCALING_ONE_TO_ONE_BIT_EXT;
      scaling.presentGravityX=VK_PRESENT_GRAVITY_MIN_BIT_EXT;
      scaling.presentGravityY=VK_PRESENT_GRAVITY_MIN_BIT_EXT;
      VkPhysicalDeviceProperties properties{}; vkGetPhysicalDeviceProperties(physical_,&properties);
      maximum_extent_={std::min(capabilities.maxScaledImageExtent.width,properties.limits.maxImageDimension2D),
          std::min(capabilities.maxScaledImageExtent.height,properties.limits.maxImageDimension2D)};
    }
    return true;
  }

  bool fits_capacity(PhysicalSize size) const {
    return size.width<=generation_.size.width && size.height<=generation_.size.height;
  }

  PhysicalSize reserved_extent(PhysicalSize size) const {
    // One 128-pixel reserve band, rounded to the same quantum. Keep only one
    // active allocation; an idle commit releases disproportionately large ones.
    const auto axis=[](std::uint32_t value,std::uint32_t maximum) {
      return std::uint32_t(std::min<std::uint64_t>((std::uint64_t(value)+255)/128*128,maximum));
    };
    return {axis(size.width,maximum_extent_.width),axis(size.height,maximum_extent_.height)};
  }

  bool resize_interactive(PhysicalSize size) {
    if (!healthy() || size.empty()) return false;
    if (!swapchain_ || !retained_resize_ || !fits_capacity(size)) {
      const bool ok=resize(size); interactive_resize_=ok; return ok;
    }
    // Retain capacity while dragging, but always present viewport pixels 1:1.
    // Stretching an undersized X11 swapchain can leave its old native clip in
    // place and expose the raster panels underneath the newly enlarged canvas.
    if (presentation_extent_!=size) {
      view_changed_=true; invalidate_color_samples();
    }
    presentation_extent_=size; suspended_=false; interactive_resize_=true;
    return true;
  }
