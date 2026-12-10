  struct RecordingToggle final {
    std::string property;
    MixedStateCheckBox* field{};
    AnimationKeyButton* key{};
  };
  std::vector<RecordingToggle> recording_toggles_;
  QVBoxLayout* recording_stack_{};
  std::array<QWidget*,2> recording_operations_{};
  QLabel* recording_summary_{};
  QPushButton* recording_range_{};
  std::vector<core::RecordingCleanupKind> recording_order_;

  void recording_result(core::ActionResult result);
  QPushButton* recording_button(QBoxLayout* row, QString label, QString name,
                                std::function<void()> command);
  void recording_toggle(QBoxLayout* layout,QString label,std::string property);
  void setup_recording_controls(QBoxLayout* parent);
  std::size_t refresh_recording_controls(const std::vector<core::PropertyDescriptor>& descriptors);
