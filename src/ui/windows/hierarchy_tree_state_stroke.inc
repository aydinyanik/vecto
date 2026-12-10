  struct StateStroke {
    core::HierarchyStateControl control;
    QPoint last;
    QSet<QString> visited;
  };
  std::optional<StateStroke> state_stroke_;
  QTimer state_scroll_timer_;

  void configureStateStrokes();

  bool beginStateStroke(const QModelIndex& row, QPoint point);

  void paintStateRows(QPoint point);

  void finishStateStroke(bool commit);
