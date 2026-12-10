  // All coordinates below are viewport pixels; bounds retain exact key times.
  struct KeyBounds { double first, last; int top, bottom; };
  struct ScaleRow {
    std::vector<core::TrackKeyRef> keys;
    std::optional<core::Uuid> owner;
    std::size_t object_index{};
    double first{}, last{}, visibility_frame{};
  };
  struct ScaleSelection {
    KeyBounds bounds{};
    std::vector<ScaleRow> rows;
    std::vector<core::Uuid> objects;
  };
  std::optional<ScaleSelection> selectedScaleRows() const;
  std::optional<KeyBounds> selectedKeyBounds() const;
  void setScalePreview(std::optional<KeyBounds> bounds, std::array<double, 4> offsets = {});
  QPointF envelopeHandlePoint(const KeyBounds& bounds, int handle, std::array<double, 4> offsets = {}) const;
  int envelopeHandleAt(QPointF point) const;
  void setMarquee(std::optional<QRectF> rect);
  void setScaleTool(bool enabled);
  bool scaleTool() const;
  int scaleAnchor() const;
  void setScaleAnchor(int anchor);
  QPointF scaleAnchorPoint(const KeyBounds& bounds, int anchor) const;
  int scaleAnchorAt(QPointF point) const;
  bool updateScaleHover(std::optional<QPointF> point);
  void paint_key_overlays(QPainter& painter);
  std::optional<KeyBounds> scale_preview_bounds_;
  std::array<double, 4> scale_preview_offsets_{};
  int scale_hover_anchor_{-1};
