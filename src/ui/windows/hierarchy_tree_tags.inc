  void focusTag(const QModelIndex& owner, HierarchyTagFocus tag);

  std::optional<core::Uuid> styleForRow(QModelIndex row) const;

  std::optional<core::Uuid> focusedStyle() const;

  std::optional<core::Uuid> styleTagAt(const QModelIndex& owner, QPoint point) const;

  void focusStyle(const QModelIndex& owner, const core::Uuid& style);

  void focusTagForRow(const QModelIndex& row);

  std::optional<core::Uuid> selectedEffectStyle(const core::Uuid& owner) const;

  std::optional<core::Uuid> effectAddTarget() const;

  void setStyleVisible(const QModelIndex& owner, const QString& style, bool visible);

  void revealStyle(const QModelIndex& owner, const QString& style);

  void toggleStyle(const QModelIndex& owner, const QString& style);

  void restoreTagState();
  bool deleteFocusedTag();
  // Constraint tag rows (hierarchy_constraint_tags.cpp).
  bool activateConstraintTag(const QModelIndex& row, QPoint point, Qt::KeyboardModifiers modifiers);
  // The enable-column switch of constraint, FX and Style tag rows.
  bool toggleTagEnabled(const QModelIndex& row, QPoint point, Qt::KeyboardModifiers modifiers = {});
  // Drags one object row without changing the selection (into a reference slot).
  void dragKeptRow(const QModelIndex& row);
  void selectConstraintRows(QItemSelection& selection, QModelIndex& current) const;
  bool constraintTagHover(const QDropEvent* event, const core::Uuid& tag) const;
  bool constraintTagDrop(QDropEvent* event, const core::Uuid& tag);

  static constexpr const char* tag_mime = kOwnerTagMime;
  bool ownerTagMime(const QMimeData* mime) const;
  static Qt::DropAction ownerTagAction(Qt::KeyboardModifiers modifiers, bool graph = false);
  std::size_t styleDropIndex(const QModelIndex& owner, QPoint point) const;
  bool ownerTagHoverTarget(const QDropEvent* event) const;
  void beginTagDrag();
  bool ownerTagDrop(QDropEvent* event);
