vecto::application::ColorSampleRequest WindowsCompositionPresenter::request_working_samples(
    const std::vector<vecto::application::ColorSamplePoint>& points) { return impl_->request_working_samples(points); }
std::uint64_t WindowsCompositionPresenter::working_color_revision() const { return impl_->working_color_revision(); }
void WindowsCompositionPresenter::poll_working_samples() { impl_->poll_working_samples(); }
bool WindowsCompositionPresenter::begin_color_sample_snapshot(const std::vector<core::EffectSelection>& effects) { return impl_->begin_color_sample_snapshot(effects); }
void WindowsCompositionPresenter::end_color_sample_snapshot() { impl_->end_color_sample_snapshot(); }
bool WindowsCompositionPresenter::set_exposure(float stops) { return impl_->set_exposure(stops); }
bool WindowsCompositionPresenter::present_last_frame(double logical_width, double logical_height, double device_scale) {
  return impl_->present_last_frame(logical_width, logical_height, device_scale);
}
WindowsCompositionPresenter::WindowsCompositionPresenter() : impl_(std::make_unique<Impl>()) {}
WindowsCompositionPresenter::~WindowsCompositionPresenter() { (void)impl_->shutdown(); }
void WindowsCompositionPresenter::document_changed() {
#ifdef VECTO_PRODUCT_SCENE
  impl_->document_changed();
#endif
}
bool WindowsCompositionPresenter::service_playback_cache() {
#ifdef VECTO_PRODUCT_SCENE
  return impl_->service_playback_cache();
#else
  return false;
#endif
}
void WindowsCompositionPresenter::set_playback_output_target(std::optional<PlaybackOutputTarget> target) {
#ifdef VECTO_PRODUCT_SCENE
  impl_->playback_cache_.set_output_target(std::move(target));
#else
  (void)target;
#endif
}
std::string WindowsCompositionPresenter::playback_view(core::CanvasCamera camera, double width, double height,
    double scale, const CanvasOverlay* overlay) const {
#ifdef VECTO_PRODUCT_SCENE
  return impl_->playback_cache_.view(camera, width, height, scale, overlay);
#else
  return {};
#endif
}
bool WindowsCompositionPresenter::initialize(HWND canvas_hwnd, PhysicalSize initial_size, std::uint64_t hwnd_epoch) { return impl_->initialize(canvas_hwnd, initial_size, hwnd_epoch); }
bool WindowsCompositionPresenter::preview_resize(PhysicalSize requested) { return impl_->preview_resize(requested); }
bool WindowsCompositionPresenter::commit_resize(PhysicalSize requested, bool) { return impl_->commit_resize(requested); }
bool WindowsCompositionPresenter::wait_for_present_slot() { return impl_->wait_for_present_slot(); }
void WindowsCompositionPresenter::set_playback_pacing(bool playback) noexcept { impl_->set_playback_pacing(playback); }
bool WindowsCompositionPresenter::submit(const vecto::core::EvaluatedScene& scene, vecto::core::CanvasCamera camera, double logical_width, double logical_height, double device_scale, std::optional<vecto::renderer::CanvasOverlay> overlay) { return impl_->submit(scene, camera, logical_width, logical_height, device_scale, std::move(overlay)); }
void WindowsCompositionPresenter::enable_diagnostic_capture(bool enabled) noexcept { impl_->enable_diagnostic_capture(enabled); }
std::optional<DiagnosticGpuFrame> WindowsCompositionPresenter::consume_diagnostic_frame() { return impl_->consume_diagnostic_frame(); }
void WindowsCompositionPresenter::simulate_safe_hresult_failure_for_proof() { impl_->simulate_safe_hresult_failure_for_proof(); }
void WindowsCompositionPresenter::suspend_zero_extent() noexcept { impl_->suspend_zero_extent(); }
PresenterMetrics WindowsCompositionPresenter::shutdown() noexcept { return impl_->shutdown(); }
bool WindowsCompositionPresenter::healthy() const noexcept { return impl_->healthy(); }
const std::string& WindowsCompositionPresenter::last_error() const noexcept { return impl_->last_error(); }
PresenterMetrics WindowsCompositionPresenter::metrics() const noexcept { return impl_->metrics(); }
PresenterResources WindowsCompositionPresenter::resources(bool app_textures) const noexcept { return impl_->resources(app_textures); }
bool WindowsCompositionPresenter::process_gpu_terminal() noexcept { return process_gpu_terminal_latch().terminal(); }
}  // namespace vecto::renderer::windows
