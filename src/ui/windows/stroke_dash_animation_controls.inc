// Included inside StrokeSettingsControls; existing row indices select each
// owner's authored part. Track addresses never contain those row indices.
  void configureDashAnimation(core::EditorServices& editor,
      std::function<std::vector<core::AppearanceEntrySelection>()> selections,
      std::function<void()> changed,std::function<void(QString)> failed);
