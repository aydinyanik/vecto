bool VectoWindow::save_document(bool save_as) {
  using vecto::core::ProjectStorage;
#ifdef VECTO_LINKED_IMAGES
  // Projects opened with Edit Asset save back into their library asset.
  if (!save_as && assets_panel_ && assets_panel_->update_edited_asset()) return true;
#endif
  QString file = save_as ? QString{} : document_path_;
  auto storage = ProjectStorage::preserve;
  if (file.isEmpty()) {
    ProjectStorageDialog choice(this);
    const auto selected = choice.exec();
    if (selected != 1 && selected != 2) return false;
    storage = selected == 2 ? ProjectStorage::folder : ProjectStorage::single_file;
    file = run_file_browser(this, {FileBrowserMode::save,
        selected == 2 ? QStringLiteral("Create project folder") : QStringLiteral("Save Vecto document"),
        selected == 2 ? QStringLiteral("Vecto project folder (*.vectoproject)") : QStringLiteral("Vecto (*.vecto)"),
        document_path_, selected == 2 ? QStringLiteral("Untitled.vectoproject") : QStringLiteral("Untitled.vecto")});
    if (file.isEmpty()) return false;
    if (selected == 2) {
      if (QFileInfo::exists(file)) {
        show_message(this, DialogTone::error, QStringLiteral("Folder already exists"),
            QStringLiteral("Choose a new project folder name. To update an existing folder project, open its Project.vecto file and use Save."));
        return false;
      }
      if (!QDir().mkpath(file)) {
        show_message(this, DialogTone::error, QStringLiteral("Save failed"), QStringLiteral("Cannot create the project folder."));
        return false;
      }
      file = QDir(file).filePath(QStringLiteral("Project.vecto"));
    }
  }
  if (file.isEmpty()) return false;
  const auto snapshot = editor_.session.prepare_save();
  const std::filesystem::path path(file.toStdWString());
  auto work = std::async(std::launch::async, [snapshot, path, storage, thumbnail = thumbnail_for_save(path)] {
    return write_save(path, snapshot, storage, thumbnail);
  });
  ProgressDialog progress(this, QStringLiteral("Saving project"),
      QStringLiteral("Writing a consistent snapshot and committing it to disk…"), QString{});
  QTimer timer;
  connect(&timer, &QTimer::timeout, &progress, [&] {
    if (work.wait_for(std::chrono::seconds(0)) == std::future_status::ready) progress.finish();
  });
  timer.start(30); progress.exec(); timer.stop();
  auto result = work.get();
  if (result.ok) result = editor_.session.finish_save(path, snapshot);
  if (!result.ok) {
    show_message(this, DialogTone::error, QStringLiteral("Save failed"),
                          QString::fromStdString(result.message));
    return false;
  }
  document_path_ = file;
  remember_recent_document(file);
  if (file_explorer_) file_explorer_->document_changed();
  sync_panels();
  return true;
}

void VectoWindow::request_new() {
  projects_->create();
}

void VectoWindow::open_document() {
  const auto file = run_file_browser(this, {FileBrowserMode::open, QStringLiteral("Open Vecto document"),
      QStringLiteral("Vecto and SVG (*.vecto *.svg *.svgz);;Vecto (*.vecto);;SVG (*.svg *.svgz)"),
      document_path_});
  open_document(file);
}

void VectoWindow::open_document(const QString& file, bool as_template) {
  if (file.isEmpty()) return;
#ifdef VECTO_LINKED_IMAGES
  const auto suffix=QFileInfo(file).suffix();
  if (suffix.compare(QStringLiteral("svg"),Qt::CaseInsensitive)==0 || suffix.compare(QStringLiteral("svgz"),Qt::CaseInsensitive)==0) {
    const int previous = projects_->active();
    if (!projects_->create()) return;
    if (import_svg_dialog(editor_,this,file,true)) {
      canvas_->frame_selected(1);
      projects_->finish_open(previous);
    }
    else { projects_->close(projects_->active(), false); projects_->activate(previous); }
    return;
  }
#endif
  const int previous_project = projects_->active();
  if (!as_template && projects_->activate_file(file)) {
    projects_->finish_open(previous_project);
    return;
  }
  if (!projects_->create()) return;
  if (const auto error = open_in_created_project(file, as_template, previous_project); !error.isEmpty())
    show_message(this, DialogTone::error, QStringLiteral("Open failed"), error);
}

// Explorer panel activation: documents and SVG open like File > Open; images
// are placed like a canvas drop. Other files are reported, not handed to the OS.
void VectoWindow::open_explorer_file(const QString& file) {
  const QString suffix = QFileInfo(file).suffix().toLower();
  if (suffix == QStringLiteral("vecto") || suffix == QStringLiteral("svg") || suffix == QStringLiteral("svgz")) {
    open_document(file);
    return;
  }
#ifdef VECTO_LINKED_IMAGES
  if (QStringList{"png", "jpg", "jpeg", "exr", "tga", "dds", "tif", "tiff"}.contains(suffix)) {
    attributes_panel_->image_controls()->place_paths({file}, vecto::core::CreationMode::normal);
    return;
  }
#endif
  show_warning(QStringLiteral("Vecto cannot open \"%1\"").arg(QFileInfo(file).fileName()));
}

void VectoWindow::remember_recent_document(const QString& file) {
  const auto path = QDir::cleanPath(QFileInfo(file).absoluteFilePath());
  QSettings settings;
  auto paths = settings.value(QStringLiteral("files/recentDocuments")).toStringList();
  paths.removeIf([&path](const QString& entry) {
#ifdef Q_OS_WIN
    return entry.compare(path, Qt::CaseInsensitive) == 0;
#else
    return entry == path;
#endif
  });
  paths.prepend(path);
  while (paths.size() > 10) paths.removeLast();
  settings.setValue(QStringLiteral("files/recentDocuments"), paths);
}

void VectoWindow::populate_recent_documents(QMenu& menu) {
  menu.clear();
  const auto paths = QSettings().value(QStringLiteral("files/recentDocuments"))
                         .toStringList().mid(0, 10);
  if (paths.isEmpty()) {
    auto* empty = menu.addAction(QStringLiteral("No recent files"));
    empty->setObjectName(QStringLiteral("OpenRecentPlaceholder"));
    empty->setProperty("hotkeyExcluded", true);
    empty->setEnabled(false);
    return;
  }
  for (qsizetype i = 0; i < paths.size(); ++i) {
    const auto path = paths[i];
    const auto display = QDir::toNativeSeparators(path);
    auto* action = menu.addAction(QStringLiteral("&%1 %2").arg(i + 1)
        .arg(QString(display).replace(QLatin1Char('&'), QStringLiteral("&&"))));
    action->setProperty("hotkeyExcluded", true);
    action->setData(path);
    action->setToolTip(display);
    connect(action, &QAction::triggered, this, [this, path] { open_document(path); });
  }
  menu.addSeparator();
  auto* clear = menu.addAction(QStringLiteral("Clear Recent Files"));
  clear->setObjectName(QStringLiteral("ClearRecentFilesAction"));
  connect(clear, &QAction::triggered, this, [] {
    QSettings().remove(QStringLiteral("files/recentDocuments"));
  });
}

std::filesystem::path VectoWindow::workspace_path() const {
  const auto override = qEnvironmentVariable("VECTO_WORKSPACE_PATH");
  if (!override.isEmpty()) return std::filesystem::path(override.toStdWString());
  return std::filesystem::path(QStandardPaths::writableLocation(
                                   QStandardPaths::AppConfigLocation)
                                   .toStdWString()) /
         L"workspace-v1.json";
}

constexpr auto kWindowGeometryKey = "window/geometry";

void VectoWindow::restore_layout() {
  std::string error;
  (void)vecto::application::restore_workspace(workspace_path(), workspace_, error);
  if (canvas_) canvas_->set_snap_preferences(workspace_.snap_preferences);
  QFile panels(QString::fromStdU16String(workspace_path().u16string()) + QStringLiteral(".panels"));
  if (panels.open(QIODevice::ReadOnly)) (void)workspace_docks_->restorePanels(panels.readAll());
  // Size, position and maximized state from the last session; restoreGeometry keeps the
  // window on a connected screen when that screen is gone.
  if (!smoke_) {
    const auto geometry = vecto::ui::windows::application_settings().value(kWindowGeometryKey).toByteArray();
    if (!geometry.isEmpty()) (void)restoreGeometry(geometry);
  }
}

void VectoWindow::persist_layout() {
  std::error_code ignored;
  std::filesystem::create_directories(workspace_path().parent_path(), ignored);
  std::string error;
  (void)vecto::application::persist_workspace(workspace_path(), workspace_, error);
  QSaveFile panels(QString::fromStdU16String(workspace_path().u16string()) + QStringLiteral(".panels"));
  if (panels.open(QIODevice::WriteOnly)) {
    panels.write(workspace_docks_->savePanels());
    (void)panels.commit();
  }
  if (!smoke_) vecto::ui::windows::application_settings().setValue(kWindowGeometryKey, saveGeometry());
}

void VectoWindow::renderer_error(const QString& error) {
#if defined(__APPLE__)
  const auto backend = QStringLiteral("Metal");
#else
  const auto backend = QStringLiteral("Vulkan");
#endif
  status_bar_->show_alert(QStringLiteral("Renderer stopped safely · ") + error +
                          QStringLiteral(" · Check %1/Skia support and restart.").arg(backend));
}
