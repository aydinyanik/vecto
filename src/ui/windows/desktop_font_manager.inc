void VectoWindow::show_font_manager() {
  FontManagerEditorBridge bridge;
  bridge.capture_selected_text = [this]() -> std::optional<QString> {
    if (editor_.session.selection().ordered.size() != 1 || !editor_.session.selection().primary)
      return std::nullopt;
    const auto* text = editor_.session.document().find_text(*editor_.session.selection().primary);
    if (!text || text->layout_mode != vecto::core::TextLayoutMode::area)
      return std::nullopt;
    return QString::fromUtf8(text->content.data(),
                             static_cast<qsizetype>(text->content.size())).left(256);
  };
  bridge.stop_preview = [this] {
    if (!font_manager_preview_owned_) return;
    if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
    font_manager_preview_owned_ = false;
    canvas_->submit_scene(); sync_panels();
  };
  bridge.preview_selected = [this, preview_refresh = std::uint64_t{}](
                                   const QString& family, const QString& style,
                                   int weight, QString* error) mutable {
    if (!font_manager_preview_owned_) {
      if (editor_.session.transaction_active()) {
        *error = QStringLiteral(
            "Finish the active document gesture before previewing a provider face.");
        return false;
      }
      const auto began = editor_.session.begin_transaction("Preview Font Manager Face");
      if (!began.ok) { *error = QString::fromStdString(began.message); return false; }
      font_manager_preview_owned_ = true;
    }
    const auto result = editor_.properties.stream_properties({
        {std::string(vecto::core::kTextFontFamily), family.toStdString()},
        {std::string(vecto::core::kTextFontStyle), style.toStdString()},
        {std::string(vecto::core::kTextFontWeight), static_cast<double>(weight)}});
    if (!result.ok) {
      (void)editor_.session.cancel_transaction(); font_manager_preview_owned_ = false;
      *error = QString::fromStdString(result.message); return false;
    }
    if (editor_.evaluation.evaluation_warning() && editor_.evaluation.evaluation_warning()->detail.find(
            "required deterministic fallback") != std::string::npos) {
      auto faces = editor_.text.fonts(); bool matched = false;
      for (auto& face : faces) {
        if (QString::compare(QString::fromStdString(face.family), family,
                            Qt::CaseInsensitive) != 0) continue;
        face.fingerprint ^= 0x9e3779b97f4a7c15ULL + ++preview_refresh; matched = true;
      }
      if (!matched) faces.push_back({family.toStdString(), style.toStdString(),
          static_cast<std::uint16_t>(std::clamp(weight, 1, 1000)), 100,
          0x9e3779b97f4a7c15ULL + ++preview_refresh});
      editor_.text.begin_font_refresh(); editor_.text.finish_font_refresh(std::move(faces));
    }
    if (editor_.evaluation.evaluation_warning() && editor_.evaluation.evaluation_warning()->detail.find(
            "required deterministic fallback") != std::string::npos) {
      *error = QString::fromStdString(editor_.evaluation.evaluation_warning()->detail);
      (void)editor_.session.cancel_transaction(); font_manager_preview_owned_ = false;
      return false;
    }
    canvas_->submit_scene(); sync_panels(); return true;
  };
  bridge.apply_selected = [this](const QString& family, const QString& style,
                                 int weight, QString* error) {
    if (font_manager_preview_owned_) {
      if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
      font_manager_preview_owned_ = false;
    }
    const auto result = editor_.properties.set_properties({
        {std::string(vecto::core::kTextFontFamily), family.toStdString()},
        {std::string(vecto::core::kTextFontStyle), style.toStdString()},
        {std::string(vecto::core::kTextFontWeight), static_cast<double>(weight)}},
        "Apply Font Manager Face");
    if (!result.ok) { *error = QString::fromStdString(result.message); return false; }
    remember_text_creation_font(editor_);
    canvas_->submit_scene(); sync_panels(); return true;
  };
  bridge.installed_fonts_changed = [this] {
    editor_.text.begin_font_refresh();
    std::vector<vecto::core::FontFaceInfo> faces;
    for (const auto& family : QFontDatabase::families())
      for (const auto& style : QFontDatabase::styles(family))
        faces.push_back(Slice002Controls::portable_face_info(
            family, style, QFontDatabase::font(family, style, 12)));
    if (faces.empty())
      editor_.text.fail_font_refresh("installed-font discovery returned no faces");
    else
      editor_.text.finish_font_refresh(std::move(faces));
    canvas_->submit_scene(); sync_panels();
  };
  if (font_manager_) {
    font_manager_->retarget(std::move(bridge), this);
    font_manager_->showNormal(); font_manager_->raise();
    font_manager_->activateWindow();
    return;
  }
  font_manager_ = new FontManagerWindow(std::move(bridge), this);
  font_manager_->show();
}
