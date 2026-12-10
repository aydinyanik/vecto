  bool wait_for_fence_bounded(std::uint64_t value) noexcept {
    if (!fence_ || value == 0) {
      return true;
    }
    const std::uint64_t completed = fence_->GetCompletedValue();
    if (completed == UINT64_MAX) {
      return false;
    }
    if (completed >= value) {
      return true;
    }
    if (!fence_event_.value || FAILED(fence_->SetEventOnCompletion(value, fence_event_.value))) {
      return false;
    }
    return WaitForSingleObject(fence_event_.value, kRetirementWaitMilliseconds) == WAIT_OBJECT_0;
  }
  void quarantine_staging_if_submitted() noexcept {
    if (!staging_) {
      budget_.cancel_staging();
      return;
    }
    if (staging_->submission.submitted_work()) {
      quarantined_.push_back(std::move(staging_));
      ++metrics_.generation_quarantines;
    } else {
      staging_.reset();
    }
    budget_.cancel_staging();
    update_generation_metrics();
  }
  [[nodiscard]] bool all_submitted_work_releasable() const noexcept {
    const std::uint64_t completed = fence_ ? fence_->GetCompletedValue() : 0;
    if (completed == UINT64_MAX) {
      return false;
    }
    const auto releasable = [completed](const std::unique_ptr<Generation>& generation) {
      return !generation || generation->submission.releasable(completed);
    };
    if (!releasable(active_) || !releasable(staging_) || !releasable(retiring_)) {
      return false;
    }
    return std::all_of(quarantined_.begin(), quarantined_.end(), releasable);
  }
  void quarantine_gpu_state_for_process_lifetime() noexcept {
    process_gpu_terminal_latch().trip();
    metrics_.process_gpu_terminal = true;
    const auto leak_generation = [](std::unique_ptr<Generation>& generation) {
      if (generation) {
        (void)generation.release();
      }
    };
    std::uint64_t leaked_generations = active_ ? 1U : 0U;
    leaked_generations += staging_ ? 1U : 0U;
    leaked_generations += retiring_ ? 1U : 0U;
    leaked_generations += quarantined_.size();
    leak_generation(active_);
    leak_generation(staging_);
    leak_generation(retiring_);
    for (auto& generation : quarantined_) {
      leak_generation(generation);
    }
    quarantined_.clear();
    metrics_.process_lifetime_quarantines += leaked_generations;
    // A failed/unknown fence makes destruction less safe than a process-lifetime
    // quarantine. Intentionally detach every owner that can release GPU state.
#ifdef VECTO_PRODUCT_SCENE
    sampler_.abandon();
    (void)preview_source_.release();
#endif
    if (context_) {
      (void)context_.release();
    }
    if (shared_) {
      (void)new std::shared_ptr<SharedD3DContext>(std::move(shared_));
    }
    (void)visual_.Detach();
    (void)target_.Detach();
    (void)composition_.Detach();
    (void)fence_.Detach();
    (void)queue_.Detach();
    (void)device_.Detach();
    (void)output_.Detach();
    (void)adapter_.Detach();
    (void)factory_.Detach();
    // SetEventOnCompletion may still own this HANDLE when fence safety is
    // unknown. Preserve the registered notification object with the graph.
    (void)fence_event_.detach();
  }
  bool stop_hresult(const char* operation, HRESULT result) {
    last_error_ = hresult_message(operation, result);
    rendering_stopped_ = true;
    metrics_.rendering_stopped = true;
    return false;
  }
  bool fail(std::string message) {
    last_error_ = std::move(message);
    rendering_stopped_ = true;
    metrics_.rendering_stopped = true;
    return false;
  }
