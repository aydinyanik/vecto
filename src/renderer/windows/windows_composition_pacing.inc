  bool wait_for_present_slot() {
    if (!healthy() || !active_ || !active_->present_slot.value) {
      return fail("production present-slot pacing requested without an active waitable swap chain");
    }
    // Playback waits inside render_and_present, after recording the scene.
    return playback_pacing_ || wait_on_present_slot(*active_);
  }
  bool wait_on_present_slot(Generation& generation) {
    return WaitForSingleObject(generation.present_slot.value, kRetirementWaitMilliseconds) ==
        WAIT_OBJECT_0 || fail("production present-slot pacing exceeded the bounded wait");
  }
  // Interaction keeps one frame queued and waits before the caller samples
  // input. Playback queues two and waits just before drawing the back buffer,
  // so recording a frame overlaps the GPU work of the previous one.
  void set_playback_pacing(bool playback) noexcept {
    if (playback_pacing_ == playback) return;
    playback_pacing_ = playback;
    if (active_ && active_->swap_chain) (void)active_->swap_chain->SetMaximumFrameLatency(playback ? 2 : 1);
  }
