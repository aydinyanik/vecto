  // Pointer deltas stay in the gesture's original value space even when the
  // disposable viewport expands. Never feed the new zoom back into authored values.
  QPointF drag_graph_value(QPointF point) const;
  QPointF drag_graph_point(double frame, double value) const;
  bool expand_vertical_view();
