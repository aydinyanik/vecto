  void textureControls();
  QPixmap textureThumbnail(const core::BrushTextureLayer& layer);
  void textureRow(QListWidgetItem* item,std::size_t index);
  void refreshTextures();
  void textureAction(const std::string& action);
  void replaceTexture();
  // Reads a grain or tip image as an embedded luminance × alpha mask within
  // kBrushTextureImageLimit; reports failures and returns nothing when cancelled.
  std::optional<core::BrushTextureImage> chooseBrushImage(const QString& title);
  // Adds the "Library…" button that opens the built-in tips or grains below itself;
  // `use` receives the mask the user clicks.
  QPushButton* libraryButton(QWidget* parent,bool grains,const QString& accessible_name,const QString& help,
                             std::function<void(core::BrushTextureImage)> use);
  void applyTextureImage(core::BrushTextureImage image);
  BrushImagePicker* image_picker_{};
  void tipImageControls();
  void dualControls();
  void dualGrainControls();
  void wetControls();
  void penControls();
