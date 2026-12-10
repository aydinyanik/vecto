#include "brush_image_picker.hpp"

#include "attribute_help.hpp"
#include "ui_theme.hpp"
#include "vecto/core/brush_library.hpp"

#include <QtCore/QHash>
#include <QtCore/QSignalBlocker>
#include <QtGui/QPainter>
#include <QtGui/QScreen>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>

namespace vecto::ui::windows {
namespace {

constexpr int kThumbnail = 76;
constexpr int kKeyRole = Qt::UserRole;

// "acrylic-gouache" reads as "Acrylic gouache".
QString category_label(const std::string& category) {
  auto label = QString::fromStdString(category).replace(QLatin1Char('-'), QLatin1Char(' '));
  if (!label.isEmpty()) label[0] = label[0].toUpper();
  return label;
}

// The mask as the brush engine reads it: white paints, black stays clear.
QPixmap thumbnail(const std::string& key) {
  static QHash<QString, QPixmap> cache;
  const auto name = QString::fromStdString(key);
  if (const auto found = cache.constFind(name); found != cache.constEnd()) return *found;

  QImage canvas(kThumbnail, kThumbnail, QImage::Format_RGB32);
  canvas.fill(Qt::black);
  const auto& image = core::builtin_brush_image(key);
  if (!image.pixels.empty()) {
    const QImage mask(image.pixels.data(), int(image.width), int(image.height), int(image.width),
                      QImage::Format_Grayscale8);
    const auto scaled = mask.scaled(kThumbnail, kThumbnail, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPainter painter(&canvas);
    painter.drawImage((kThumbnail - scaled.width()) / 2, (kThumbnail - scaled.height()) / 2, scaled);
  }
  const auto pixmap = QPixmap::fromImage(canvas);
  cache.insert(name, pixmap);
  return pixmap;
}

}  // namespace

BrushImagePicker::BrushImagePicker(QWidget* parent) : QFrame(parent, Qt::Popup) {
  setObjectName(QStringLiteral("BrushImagePicker"));
  setAttribute(Qt::WA_StyledBackground);
  setStyleSheet(QStringLiteral(
      "QFrame#BrushImagePicker{background:#22231F;color:#C5C7C0;border:1px solid #484A43;border-radius:11px;}"
      "QLineEdit{background:#181916;color:#E3E3DD;border:0;border-radius:7px;padding:8px;}"
      "QLineEdit:focus{background:#30312B;}"
      "QListWidget{background:transparent;color:#C5C7C0;border:0;outline:0;}"
      "QListWidget::item{border-radius:5px;padding:4px;}"
      "QListWidget::item:hover{background:#2D2E29;}"
      "QListWidget::item:selected{background:#494236;color:#F0F0E9;}") + standard_scrollbar_theme());

  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(9, 9, 9, 9);
  layout->setSpacing(7);

  search_ = new QLineEdit(this);
  search_->setObjectName(QStringLiteral("BrushImageSearch"));
  search_->setPlaceholderText(QStringLiteral("Search images"));
  search_->setAccessibleName(QStringLiteral("Search brush images"));
  search_->setClearButtonEnabled(true);
  bind_attribute_help(search_, QStringLiteral("BrushImagePickerSearch"));
  layout->addWidget(search_);

  auto* body = new QHBoxLayout;
  body->setSpacing(7);
  layout->addLayout(body, 1);

  categories_ = new QListWidget(this);
  categories_->setObjectName(QStringLiteral("BrushImageCategories"));
  categories_->setAccessibleName(QStringLiteral("Brush image categories"));
  categories_->setFixedWidth(158);
  categories_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  bind_attribute_help(categories_, QStringLiteral("BrushImagePickerCategory"));
  body->addWidget(categories_);

  images_ = new QListWidget(this);
  images_->setObjectName(QStringLiteral("BrushImageList"));
  images_->setAccessibleName(QStringLiteral("Brush images"));
  images_->setViewMode(QListView::IconMode);
  images_->setMovement(QListView::Static);
  images_->setResizeMode(QListView::Adjust);
  images_->setIconSize({kThumbnail, kThumbnail});
  images_->setGridSize({kThumbnail + 30, kThumbnail + 48});
  images_->setUniformItemSizes(true);
  images_->setWordWrap(true);
  images_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  bind_attribute_help(images_, QStringLiteral("BrushImagePickerList"));
  body->addWidget(images_, 1);

  connect(search_, &QLineEdit::textChanged, this, [this] { rebuild(); });
  connect(categories_, &QListWidget::currentRowChanged, this, [this] { rebuild(); });
  connect(images_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
    choose(item->data(kKeyRole).toString());
  });
  connect(images_, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
    choose(item->data(kKeyRole).toString());
  });
}

void BrushImagePicker::open(QWidget& trigger, bool grains, std::function<void(core::BrushTextureImage)> chosen) {
  grains_ = grains;
  chosen_ = std::move(chosen);
  {
    const QSignalBlocker block_search(search_);
    search_->clear();
  }
  fillCategories();
  rebuild();

  const auto available = trigger.screen()->availableGeometry().adjusted(8, 8, -8, -8);
  const QSize extent(std::min(640, available.width()), std::min(500, available.height()));
  QPoint origin = trigger.mapToGlobal(QPoint(0, trigger.height() + 4));
  origin.setX(std::clamp(origin.x(), available.left(), available.right() - extent.width() + 1));
  origin.setY(std::clamp(origin.y(), available.top(), available.bottom() - extent.height() + 1));
  setGeometry(QRect(origin, extent));
  show();
  raise();
  search_->setFocus();
}

void BrushImagePicker::fillCategories() {
  const QSignalBlocker block(categories_);
  categories_->clear();
  auto* all = new QListWidgetItem(grains_ ? QStringLiteral("All grains") : QStringLiteral("All tips"), categories_);
  all->setData(kKeyRole, QString{});
  QString previous;
  for (const auto& image : core::builtin_brush_images()) {
    const auto category = QString::fromStdString(image.category);
    // The images arrive in key order, so each medium's images are adjacent.
    if (image.grain != grains_ || category == previous) continue;
    previous = category;
    auto* item = new QListWidgetItem(category_label(image.category), categories_);
    item->setData(kKeyRole, category);
  }
  categories_->setCurrentRow(0);
}

void BrushImagePicker::rebuild() {
  const auto* current = categories_->currentItem();
  const auto category = current ? current->data(kKeyRole).toString() : QString{};
  const auto needle = search_->text().trimmed();
  images_->clear();
  for (const auto& image : core::builtin_brush_images()) {
    if (image.grain != grains_) continue;
    if (!category.isEmpty() && category != QString::fromStdString(image.category)) continue;
    const auto name = QString::fromStdString(image.name);
    if (!needle.isEmpty() && !name.contains(needle, Qt::CaseInsensitive)) continue;
    auto* item = new QListWidgetItem(QIcon(thumbnail(image.key)), name, images_);
    item->setData(kKeyRole, QString::fromStdString(image.key));
    item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
  }
}

void BrushImagePicker::choose(const QString& key) {
  auto image = core::builtin_brush_image(key.toStdString());
  if (image.pixels.empty()) return;
  // Close first: applying the image rebuilds the settings page under the popup.
  const auto chosen = chosen_;
  hide();
  if (chosen) chosen(std::move(image));
}

}  // namespace vecto::ui::windows
