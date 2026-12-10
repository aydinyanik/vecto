  void show_row_context_menu(const QPoint& position);

  bool queue_drop_reorder(QListWidgetItem* source, std::size_t destination);

  void copy_selected();

  void paste_selected();

  void duplicate_selected();

  void delete_selected();
