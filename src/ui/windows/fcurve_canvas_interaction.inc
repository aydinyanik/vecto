  void mousePressEvent(QMouseEvent* event) override;

  void mouseMoveEvent(QMouseEvent* event) override;

 private:
  bool begin_key_drag(QPointF point);

  void apply_pointer(QPointF point, Qt::KeyboardModifiers modifiers);

 protected:
  void mouseReleaseEvent(QMouseEvent* event) override;

  void wheelEvent(QWheelEvent* event) override;

  void keyPressEvent(QKeyEvent* event) override;

  bool focusNextPrevChild(bool next) override;

 private:
  bool playhead_line_hit(QPointF point) const;
  void begin_scrub(QPointF point, bool preserve_offset);
  std::optional<core::Uuid> curve_at(QPointF point) const;
  void scrub(QPointF p);
