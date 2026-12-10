  std::optional<core::NodeGraphRef> focused_graph_;
  std::optional<core::NodeGraphRef> graphTagReference(const core::Uuid& tag) const;
  // The single Node badge on an object row, and the graph stack rows it expands.
  bool nodeTagAt(const QModelIndex& row, QPoint point) const;
  static std::optional<core::NodeGraphRef> nodeRowGraph(const QModelIndex& row);
  void toggleNodeRows(const QModelIndex& owner);
  void activateGraphTag(const QModelIndex& row, core::NodeGraphRef graph, bool open);
  bool nodeRowDrop(QDropEvent* event, const core::NodeGraphRef& graph);
