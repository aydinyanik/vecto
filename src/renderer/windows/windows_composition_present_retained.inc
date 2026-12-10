  // Presentation-only frame from the retained working image, shared by
  // exposure previews and native exposes. The scene is not redrawn.
  bool present_retained_frame() { return wait_for_present_slot() && render_and_present(*active_, true); }
  bool present_last_frame(double logical_width, double logical_height, double device_scale) {
#ifdef VECTO_PRODUCT_SCENE
    if (!active_ || !healthy() || suspended_ || !scene_ || !preview_source_ ||
        logical_width_ != logical_width || logical_height_ != logical_height ||
        device_scale_ != device_scale) return false;
    return present_retained_frame();
#else
    (void)logical_width; (void)logical_height; (void)device_scale;
    return false;
#endif
  }
