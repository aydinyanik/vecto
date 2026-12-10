#pragma once

#include "vecto/application/command_search.hpp"

#include <QtCore/QDateTime>
#include <QtCore/QEvent>
#include <QtCore/QHash>
#include <QtCore/QPointer>
#include <QtCore/QSet>
#include <QtCore/QSettings>
#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtCore/QVariantMap>
#include <QtGui/QColor>
#include <QtGui/QCursor>
#include <QtGui/QFocusEvent>
#include <QtGui/QIcon>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPaintEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QRegion>
#include <QtGui/QResizeEvent>
#include <QtWidgets/QAbstractItemView>
#include <QtWidgets/QApplication>
#include <QtWidgets/QButtonGroup>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStyledItemDelegate>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <array>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace vecto::ui::windows {

QIcon command_search_star_icon(bool filled);

struct CommandPaletteEntry final {
  application::CommandSearchCandidate candidate;
  QIcon icon;
  QString shortcut;
  std::function<void()> activate;
  std::function<void(bool)> preview;
};

class CommandSearchComboBox final : public QComboBox {
 public:
  explicit CommandSearchComboBox(QWidget* parent = nullptr);
};

class CommandSearchTree final : public QTreeWidget {
 public:
  explicit CommandSearchTree(QWidget* parent = nullptr);

 protected:
  void drawRow(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override;
};

class CommandSearchRowDelegate final : public QStyledItemDelegate {
 public:
  explicit CommandSearchRowDelegate(QTreeWidget& tree);

  void paint(QPainter* painter, const QStyleOptionViewItem& option,
             const QModelIndex& index) const override;

 private:
  QTreeWidget& tree_;
};

class CommandSearchPopup final : public QFrame {
 public:
  using Provider = std::function<std::vector<CommandPaletteEntry>()>;
  using VisibilityChanged = std::function<void(bool)>;

  CommandSearchPopup(QLineEdit& query, Provider provider,
                     VisibilityChanged visibility_changed, QWidget* parent);

  ~CommandSearchPopup() override;

  void showAnchored();

  void reposition();

  void flushResults();

  void refreshResults();

  void setActiveArtboard(std::string key);

  [[nodiscard]] application::CommandSearchDomain domain() const noexcept;
  [[nodiscard]] application::CommandSearchScope scope() const noexcept;

 protected:
  void resizeEvent(QResizeEvent* event) override;

  void paintEvent(QPaintEvent* event) override;

  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  [[nodiscard]] bool isComboPopupTarget(QWidget* target) const;

  QHBoxLayout* makeDomainFilters();

  QHBoxLayout* makeScopeFilters();

  QHBoxLayout* makeTypeAndSortControls();

  QLabel* filterLabel(const QString& text);

  QPushButton* filterButton(const QString& text, const QString& accessible_name);

  void refreshTypeChoices();

  void clearPreview();

  void previewItem(QTreeWidgetItem* item);

  void moveCurrent(int delta);

  [[nodiscard]] std::optional<std::size_t> currentSource() const;

  [[nodiscard]] bool currentIsTool() const;

  void toggleCurrentStar();

  void activateCurrent();

  void dismiss(bool clear_query);

  // Rebuilds the rounded window mask from the current interface rounding.
  void updateRoundedMask(qreal radius);

  QLineEdit& query_;
  Provider provider_;
  VisibilityChanged visibility_changed_;
  QTreeWidget* results_{};
  QLabel* footer_{};
  QComboBox *type_filter_{}, *sort_filter_{};
  QPushButton *all_domain_{}, *scene_domain_{}, *tools_domain_{};
  QPushButton *all_artboards_{}, *current_artboard_{};
  application::CommandSearchDomain domain_{application::CommandSearchDomain::all};
  application::CommandSearchScope scope_{application::CommandSearchScope::current_artboard};
  application::CommandSearchSort sort_{application::CommandSearchSort::most_used};
  std::string active_artboard_key_;
  std::string type_path_;
  std::vector<CommandPaletteEntry> entries_;
  std::optional<std::size_t> preview_source_;
  QSet<QString> starred_tools_;
  QTimer refresh_debounce_;
  bool dismissing_{};
  bool search_session_active_{};
  qreal mask_radius_{-1.0};
};

}  // namespace vecto::ui::windows
