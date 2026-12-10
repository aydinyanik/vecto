  using SampleResult = vecto::application::ColorSampleResult;
  using SampleRequest = vecto::application::ColorSampleRequest;
#ifdef VECTO_PRODUCT_SCENE
  ::vecto::renderer::detail::ColorSampler sampler_;
  std::uint64_t sampled_scene_generation_{~std::uint64_t{0}};
  std::shared_ptr<const std::uint8_t> sampled_scene_identity_;
  std::uint32_t sampled_width_{}, sampled_height_{};
  void invalidate_color_samples(bool preserve_snapshot = false) {
    sampler_.invalidate(preserve_snapshot);
  }
#endif
  bool begin_color_sample_snapshot(const std::vector<core::EffectSelection>& effects) {
#ifdef VECTO_PRODUCT_SCENE
    if (!healthy() || suspended_) return false;
    const auto image = !effects.empty() && scene_ && active_ && !active_->working_surfaces.empty()
        ? vecto::renderer::effect_input_snapshot(*active_->working_surfaces.front(),preview_source_,*scene_,effects,
            camera_,logical_width_,logical_height_,device_scale_,overlay_ ? &*overlay_ : nullptr) : preview_source_;
    return sampler_.begin_snapshot(image);
#else
    (void)effects;
    return false;
#endif
  }
  void end_color_sample_snapshot() {
#ifdef VECTO_PRODUCT_SCENE
    sampler_.end_snapshot();
#endif
  }
  SampleRequest request_working_samples(const std::vector<vecto::application::ColorSamplePoint>& points) {
#ifdef VECTO_PRODUCT_SCENE
    return sampler_.request(context_.get(), preview_source_, healthy() && !suspended_, {}, points,
        metrics_, [this] {
          const HRESULT signaled = queue_->Signal(fence_.Get(), ++last_signaled_fence_);
          if (FAILED(signaled)) {
            (void)stop_hresult("ID3D12CommandQueue::Signal(sample)", signaled);
            return false;
          }
          ++metrics_.fence_signals;
          return true;
        });
#else
    (void)points;
    auto result = std::make_shared<SampleResult>();
    result->state = SampleResult::State::failed;
    return result;
#endif
  }
  void poll_working_samples() {
#ifdef VECTO_PRODUCT_SCENE
    sampler_.poll(context_.get(), healthy() && !suspended_, metrics_);
#endif
  }
  std::uint64_t working_color_revision() const {
#ifdef VECTO_PRODUCT_SCENE
    return sampler_.revision();
#else
    return 0;
#endif
  }
