// Included in vecto::ui::windows by slice001_controls.hpp.
// A fold around a slice-specific editor, with a scroll boundary for plain content.
class CollapsibleAttributePage final : public QScrollArea {
 public:
  CollapsibleAttributePage(QString title, QWidget* editor, QWidget* parent = nullptr);
  // Builds the editor inside the page, so its tree is never moved after construction.
  CollapsibleAttributePage(QString title, const std::function<QWidget*(QWidget* parent)>& make_editor,
                           QWidget* parent = nullptr);
};
