  double logical_width_{};
  double logical_height_{};
  double device_scale_{1.0};
  bool view_changed_{true};
  vecto::renderer::DatamoshReplays presented_replays_; // simulated content shown by preview_source_
  bool provisional_reset_{}; // the last draw was provisional: repaint the next one fully
  int working_sample_count_{1};  // artwork tiles match the working surfaces
  bool suspended_{};
  bool visual_scaled_{};
  // D3D12 Ganesh has no dynamic MSAA and disables its atlas path renderer, so large
  // AA paths would fall back to per-frame CPU masks. An MSAA working surface (at most
  // 4x) routes them to GPU tessellation instead. Costs VRAM; unverified on Windows.
  sk_sp<SkSurface> make_working_surface(int width, int height) {
    const auto info = vecto::renderer::working_info(width, height);
    const int supported = context_->maxSurfaceSampleCountForColorType(info.colorType());
    const int samples = supported < 1 ? 1 : supported > 4 ? 4 : supported;
    working_sample_count_ = samples;
    return SkSurfaces::RenderTarget(context_.get(), skgpu::Budgeted::kNo, info, samples,
                                    kTopLeft_GrSurfaceOrigin, nullptr);
  }
