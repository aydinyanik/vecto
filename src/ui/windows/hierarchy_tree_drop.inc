  struct DropPreview {
    QPersistentModelIndex anchor;
    QPersistentModelIndex parent;
    DropIndicatorPosition position{OnItem};
    std::optional<core::HierarchyTarget> target;
    int depth{};
  };

  static Qt::DropAction objectDropAction(Qt::KeyboardModifiers modifiers);

  // Resolve in viewport logical pixels, using the same indentation as the row
  // delegate. The returned document target owns both preview and commit.
  std::optional<DropPreview> objectDropPreview(const QPoint& point) const;

  bool objectDropAllowed(const core::HierarchyTarget& target, Qt::KeyboardModifiers modifiers) const;

  void refreshDropPreview();

  void clearDropPreview();

  void dragLeaveEvent(QDragLeaveEvent* event) override;

  void dropHierarchyObjects(QDropEvent* event);

  // Mask chips and Mask drops (hierarchy_mask_drop.cpp). Pressing a chip selects its
  // Mask; dragging it moves the Mask (Alt copies, Ctrl+Alt links). Dragged Masks drop
  // onto an FX, FX Group, Fill or Stroke row to mask that component, or among objects
  // to mask their new parent's output.
  bool pressMaskChip(const QPersistentModelIndex& row, const QPoint& point);
  void dragMaskChip();
  [[nodiscard]] bool draggingMasks() const;
  struct MaskDrop {
    QPersistentModelIndex row;
    core::HierarchyTarget target;
    core::Uuid component;
  };
  [[nodiscard]] std::optional<MaskDrop> maskComponentDrop(const QPoint& point) const;
  bool dropMasks(QDropEvent* event);

  void paintEvent(QPaintEvent* event) override;

  std::optional<DropPreview> drop_preview_;
  std::optional<QPoint> object_drop_position_;
  Qt::KeyboardModifiers object_drop_modifiers_{};
