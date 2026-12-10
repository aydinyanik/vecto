  bool exercise_recent_files() {
    QTemporaryDir directory;
    auto* menu = findChild<QMenu*>(QStringLiteral("OpenRecentMenu"));
    if (!directory.isValid() || !menu) return false;
    bool ok = true;
    const auto check = [&ok](bool passed, const char* label) {
      std::fprintf(stderr, "recent files: %s %s\n", passed ? "PASS" : "FAIL", label);
      ok &= passed;
    };
    const auto history = [] {
      return QSettings().value(QStringLiteral("files/recentDocuments")).toStringList();
    };
    const auto rebuild = [menu] { menu->aboutToShow(); };
    const auto choose = [this](const char* button_name) {
      QTimer::singleShot(0, this, [button_name] {
        if (auto* dialog = dynamic_cast<FileConfirmationDialog*>(QApplication::activeModalWidget()))
          dialog->findChild<QPushButton*>(QLatin1String(button_name))->click();
      });
    };
    rebuild();
    check(menu->actions().size() == 1 && !menu->actions().front()->isEnabled(), "empty menu");
    editor_.session.new_document();
    const auto first = directory.filePath(QStringLiteral("first & document.vecto"));
    const auto second = directory.filePath(QStringLiteral("second.vecto"));
    document_path_ = first;
    if (!save_document()) return false;
    document_path_ = second;
    if (!save_document()) return false;
    check(history() == QStringList{second, first}, "successful saves persisted newest first");
    QSettings persisted;
    persisted.sync();
    check(persisted.status() == QSettings::NoError && QFileInfo::exists(persisted.fileName()),
          "settings flushed to disk");
    rebuild();
    check(menu->actions()[1]->data().toString() == first &&
          menu->actions()[1]->text().contains(QStringLiteral("&&")), "path data and escaped label");
    menu->actions()[1]->trigger();
    check(document_path_ == first && !editor_.session.dirty() && history() == QStringList{first, second},
          "menu opens document and promotes without duplicates");

    // Open and New open project tabs and never prompt to save; the save prompt
    // belongs to closing a dirty project tab (ProjectController::close).
    using Project = ProjectController::Project;
    const auto find_project = [](const std::vector<Project>& projects, std::uint64_t id) -> const Project* {
      for (const auto& project : projects) {
        if (project.id == id) return &project;
      }
      return nullptr;
    };
    const auto project_index = [this](std::uint64_t id) {
      const auto projects = projects_->projects();
      for (int i = 0; i < static_cast<int>(projects.size()); ++i) {
        if (projects[static_cast<std::size_t>(i)].id == id) return i;
      }
      return -1;
    };
    const auto active_id = [this] {
      return projects_->projects()[static_cast<std::size_t>(projects_->active())].id;
    };
    const auto tab_count = [this] { return projects_->projects().size(); };
    // A failing tab check lists every project tab, so the next run shows the state.
    const auto check_projects = [&](bool passed, const char* label) {
      check(passed, label);
      if (passed) return;
      const auto projects = projects_->projects();
      std::fprintf(stderr, "recent files:   window path \"%s\", editor dirty %d, primitives %zu\n",
                   qPrintable(document_path_), editor_.session.dirty() ? 1 : 0,
                   editor_.session.document().primitives().size());
      for (int i = 0; i < static_cast<int>(projects.size()); ++i) {
        const auto& project = projects[static_cast<std::size_t>(i)];
        std::fprintf(stderr, "recent files:   tab %d%s id %llu dirty %d primitives %zu path \"%s\"\n", i,
                     i == projects_->active() ? " (active)" : "", static_cast<unsigned long long>(project.id),
                     project.dirty ? 1 : 0, project.session->document.primitives().size(),
                     qPrintable(project.path));
      }
    };

    editor_.session.new_document();
    document_path_.clear();
    // The normal create command ensures there are unsaved authored changes.
    editor_.creation.create_rectangle();
    const auto untitled_id = active_id();
    const auto tabs_before_switch = tab_count();
    open_document(second);
    {
      const auto projects = projects_->projects();
      const auto* untitled = find_project(projects, untitled_id);
      check_projects(document_path_ == second && !editor_.session.dirty() && projects.size() == tabs_before_switch &&
                         active_id() != untitled_id && untitled && untitled->dirty && untitled->path.isEmpty() &&
                         !untitled->session->document.primitives().empty(),
                     "Open of an open file activates its tab and keeps unsaved work in its own tab");
    }

    const auto before_failure = history();
    const auto tabs_before_failure = tab_count();
    QTimer::singleShot(0, this, [] {
      if (auto* box = qobject_cast<QDialog*>(QApplication::activeModalWidget())) box->accept();
    });
    open_document(directory.filePath(QStringLiteral("missing.vecto")));
    check_projects(document_path_ == second && history() == before_failure && tab_count() == tabs_before_failure,
                   "failed open preserves document, project tabs and history");

    editor_.creation.create_rectangle();
    const auto edited_id = active_id();
    const auto tabs_before_open = tab_count();
    open_document(first);
    Editor saved;
    {
      const auto projects = projects_->projects();
      const auto* edited = find_project(projects, edited_id);
      check_projects(document_path_ == first && !editor_.session.dirty() && projects.size() == tabs_before_open + 1 &&
                         active_id() != edited_id && edited && edited->dirty && edited->path == second &&
                         !history().isEmpty() && history().front() == first,
                     "Open adds a project tab and keeps the edited document dirty in its own tab");
      check(saved.session.open(second.toStdWString()).ok && saved.session.document().primitives().empty(),
            "Open does not save the previous document to disk");
    }

    editor_.creation.create_rectangle();
    const auto current_id = active_id();
    const auto current_primitives = editor_.session.document().primitives().size();
    const auto tabs_before_new = tab_count();
    request_new();
    {
      const auto projects = projects_->projects();
      const auto* current = find_project(projects, current_id);
      check_projects(!editor_.session.dirty() && document_path_.isEmpty() &&
                         editor_.session.document().primitives().empty() && projects.size() == tabs_before_new + 1 &&
                         current && current->dirty && current->path == first &&
                         current->session->document.primitives().size() == current_primitives,
                     "New adds an empty project tab and keeps current work in its own tab");
      check(saved.session.open(first.toStdWString()).ok && saved.session.document().primitives().empty(),
            "New does not save the previous document to disk");
    }

    // Closing the dirty, saved project: Cancel keeps it, Save writes it and closes it.
    const auto tabs_before_close = tab_count();
    choose("cancelFileAction");
    const bool cancel_closed = projects_->close(project_index(current_id));
    {
      const auto projects = projects_->projects();
      const auto* current = find_project(projects, current_id);
      check_projects(!cancel_closed && projects.size() == tabs_before_close && current && current->dirty &&
                         current->session->document.primitives().size() == current_primitives,
                     "Cancel on closing a dirty project keeps its tab and work");
    }
    choose("confirmFileAction");
    const bool save_closed = projects_->close(project_index(current_id));
    check_projects(save_closed && project_index(current_id) < 0 && tab_count() == tabs_before_close - 1 &&
                       saved.session.open(first.toStdWString()).ok &&
                       saved.session.document().primitives().size() == current_primitives,
                   "Save on closing a dirty project writes it to disk before closing its tab");

    // Closing the dirty untitled project: cancelling its Save dialog keeps it open.
    QTimer::singleShot(0, this, [this] {
      QTimer::singleShot(0, this, [] {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) dialog->reject();
      });
      if (auto* dialog = dynamic_cast<FileConfirmationDialog*>(QApplication::activeModalWidget()))
        dialog->findChild<QPushButton*>(QStringLiteral("confirmFileAction"))->click();
    });
    const auto tabs_before_untitled_close = tab_count();
    const bool cancelled_save_closed = projects_->close(project_index(untitled_id));
    {
      const auto projects = projects_->projects();
      const auto* untitled = find_project(projects, untitled_id);
      check_projects(!cancelled_save_closed && projects.size() == tabs_before_untitled_close && untitled &&
                         untitled->dirty && untitled->path.isEmpty() &&
                         !untitled->session->document.primitives().empty(),
                     "cancelled Save on closing an untitled project keeps it open and dirty");
    }
    choose("discardChanges");
    const bool discard_closed = projects_->close(project_index(untitled_id));
    check_projects(discard_closed && project_index(untitled_id) < 0 && tab_count() == tabs_before_untitled_close - 1,
                   "Don't Save closes a dirty project without saving it");

    for (int i = 0; i < 12; ++i)
      remember_recent_document(directory.filePath(QStringLiteral("bounded-%1.vecto").arg(i)));
    check(history().size() == 10 && history().front().endsWith(QStringLiteral("bounded-11.vecto")),
          "history bounded to ten");
    rebuild();
    menu->actions().back()->trigger();
    rebuild();
    check(history().isEmpty() && menu->actions().size() == 1 &&
          !menu->actions().front()->isEnabled(), "clear persists and restores empty menu");
    return ok;
  }
