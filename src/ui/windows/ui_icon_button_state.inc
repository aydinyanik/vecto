class IconButtonState final : public QObject {
public:
  explicit IconButtonState(QAbstractButton *button);

  void configure(QStringView icon, QSize size);

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  void apply();

  QAbstractButton *button_{};
  QString icon_;
  QSize size_;
  QString rendered_icon_;
  QSize rendered_size_;
  QByteArray rendered_tint_;
  qreal rendered_dpr_{};
  qint64 rendered_key_{};
  bool hovered_{};
  bool pressed_{};
};
