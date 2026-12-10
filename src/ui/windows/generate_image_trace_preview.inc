  bool show_image_trace_points_{};
  std::function<void(bool)> image_trace_preview_changed_;
  QLabel* image_trace_statistics_{};

  void refresh_image_trace_statistics();

  void add_image_trace_preview();
