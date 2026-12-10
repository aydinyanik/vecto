QRect dropdown_chevron_rect(const QWidget& widget);

QPixmap dropdown_chevron_pixmap(const QWidget& widget);

// Context-toolbar dropdowns share the combo rhythm: label 10 px in, an 8 px gap,
// then the chevron 10 px from the right edge. Widths follow the label text.
// Single button: right-to-left text-beside-chevron QToolButton.
void fit_dropdown_button(QAbstractButton& button);
// Bordered frame holding a label button and a 20 px chevron button.
void fit_split_dropdown(QWidget& frame, QAbstractButton& label, QWidget& chevron);

// Qt's stylesheet paints combo subcontrols without calling the proxy style's
// arrow primitive. A mouse-transparent indicator preserves the native combo's
// popup, editable field, focus and accessibility behavior.
class ComboBoxChevron final : public QWidget {
 public:
  explicit ComboBoxChevron(QComboBox* combo);

 protected:
  void paintEvent(QPaintEvent*) override;

  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void reposition();

  QComboBox* combo_;
};
