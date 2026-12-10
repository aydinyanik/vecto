  bool key_gesture_pending() const;

  bool key_area_event(QObject* watched, QEvent* event);

  void update_key_gesture(const QMouseEvent& mouse);

  core::ActionResult begin_scale_drag();

  void update_scale_drag(double frames);

  void cancel_key_drag();
