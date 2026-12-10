[[nodiscard]] QCursor cursor_for_handle(TransformHandle handle) const;

void update_handle_hover(QPointF point);

void update_handle_drag(QPointF point);

void finish_handle_drag(QPointF point);

void cancel_handle_drag();
