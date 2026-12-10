#include "composition_commands.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "drawing_thumbnails.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/artboard_commands.hpp"

#include <QtGui/QPainter>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QPushButton>

#include <cmath>

namespace vecto::ui::windows {
namespace {

constexpr int kPickerThumbnail = 120;

// The artboard's frame halfway through its playback range, as a shot card shows it.
double picker_frame(const core::Document& document, const core::Uuid& board) {
  const auto& clock = document.timeline(board);
  return std::floor(0.5 * (clock.playback_start + clock.playback_end));
}

QIcon picker_icon(DrawingThumbnails& thumbnails, const core::Document& document, const core::Uuid& board,
                  qreal ratio) {
  const auto pixmap = thumbnails.frame_thumbnail(board, picker_frame(document, board),
                                                 DrawingThumbnails::bucket(kPickerThumbnail * ratio));
  QPixmap framed(QSize(kPickerThumbnail, kPickerThumbnail) * ratio);
  framed.setDevicePixelRatio(ratio);
  framed.fill(Qt::transparent);
  if (!pixmap.isNull()) {
    QPainter painter(&framed);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const auto size = QSizeF(pixmap.size()).scaled(QSizeF(kPickerThumbnail, kPickerThumbnail), Qt::KeepAspectRatio);
    const QPointF corner((kPickerThumbnail - size.width()) / 2, (kPickerThumbnail - size.height()) / 2);
    painter.drawPixmap(QRectF(corner, size), pixmap, pixmap.rect());
  }
  return QIcon(framed);
}

}  // namespace

void place_artboard_dialog(core::EditorServices& editor, QWidget* parent, core::CreationMode mode,
    const std::function<void()>& changed, const std::function<void(QString)>& failed) {
  const auto& document = editor.session.document();
  std::vector<core::Uuid> ids;
  for (const auto& board : document.artboards())
    if (board.id != editor.session.active_artboard_id()) ids.push_back(board.id);
  if (ids.empty()) { failed("Create another artboard before placing it"); return; }
  ProductDialog dialog(parent, QStringLiteral("Place Artboard"), QStringLiteral("Choose the artboard to place."),
                       DialogTone::question, u"image");
  dialog.setObjectName(QStringLiteral("PlaceArtboardDialog"));
  auto* list = new QListWidget(&dialog);
  list->setObjectName(QStringLiteral("PlaceArtboardPicker"));
  list->setAccessibleName(QStringLiteral("Artboards to place"));
  list->setToolTip(attribute_tooltip(list->objectName()));
  bind_attribute_help(list, list->objectName());
  list->setViewMode(QListView::IconMode);
  list->setMovement(QListView::Static);
  list->setResizeMode(QListView::Adjust);
  list->setWrapping(true);
  list->setUniformItemSizes(true);
  list->setIconSize(QSize(kPickerThumbnail, kPickerThumbnail));
  list->setGridSize(QSize(kPickerThumbnail + 24, kPickerThumbnail + 40));
  list->setWordWrap(true);
  list->setMinimumSize(3 * (kPickerThumbnail + 24) + 24, kPickerThumbnail + 64);
  auto* thumbnails = new DrawingThumbnails(editor, &dialog);
  const auto ratio = dialog.devicePixelRatioF();
  for (const auto& id : ids) {
    auto* item = new QListWidgetItem(QString::fromStdString(document.find_artboard(id)->name), list);
    item->setIcon(picker_icon(*thumbnails, document, id, ratio));
    item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
    item->setToolTip(list->toolTip());
  }
  thumbnails->updated = [&] {
    for (int row = 0; row < list->count(); ++row)
      list->item(row)->setIcon(picker_icon(*thumbnails, editor.session.document(), ids[std::size_t(row)], ratio));
  };
  list->setCurrentRow(0);
  dialog.add_body(list);
  dialog.add_cancel_button();
  auto* place = dialog.add_button(QStringLiteral("Place"), QDialog::Accepted, ProductDialog::ButtonRole::primary);
  dialog.set_default_button(place);
  dialog.set_initial_focus(list);
  QObject::connect(list, &QListWidget::itemDoubleClicked, &dialog, [&dialog] { dialog.done(QDialog::Accepted); });
  const bool accepted = dialog.exec() == QDialog::Accepted;
  thumbnails->updated = nullptr;  // the list goes before the thumbnails when the dialog closes
  const int row = list->currentRow();
  if (!accepted || row < 0) return;
  const auto result = editor.artboards.place_artboard(ids[std::size_t(row)], mode);
  if (!result.ok) failed(QString::fromStdString(result.message)); else changed();
}

void extract_artboard_dialog(core::EditorServices& editor, QWidget* parent,
    const std::function<void()>& changed, const std::function<void(QString)>& failed) {
  const auto name = prompt_text(parent, "Create Artboard from Selection", "Artboard name", "Artboard", "Create")
      .value_or(QString{});
  if (name.trimmed().isEmpty()) return;
  const auto result = editor.artboards.create_artboard_from_selection(name.toStdString());
  if (!result.ok) failed(QString::fromStdString(result.message)); else changed();
}

void add_composition_commands(QMenu& menu, core::EditorServices& editor,
    std::function<void()> changed, std::function<void(QString)> failed,
    std::function<void(const core::Uuid&)> frame_source) {
  auto* place = menu.addAction("Place Artboard…"); place->setObjectName("PlaceArtboard");
  QObject::connect(place, &QAction::triggered, &menu, [&editor, parent=menu.parentWidget(), changed, failed] {
    const auto modifiers=QApplication::keyboardModifiers();
    const auto mode=modifiers.testFlag(Qt::ShiftModifier)?core::CreationMode::child:modifiers.testFlag(Qt::AltModifier)?core::CreationMode::parent:
        modifiers.testFlag(Qt::ControlModifier)?core::CreationMode::sibling:core::CreationMode::normal;
    place_artboard_dialog(editor,parent,mode,changed,failed);
  });
  const auto id = editor.session.selection().primary;
  const auto* group = id ? editor.session.document().find_group(*id) : nullptr;
  if (!group || !group->composition || editor.session.selection().ordered.size()!=1) return;
  for (const auto unique : {false,true}) {
    auto* action=menu.addAction(unique ? "Make Unique" : "Open Artboard");
    QObject::connect(action,&QAction::triggered,&menu,[&editor,id=*id,unique,changed,failed,frame_source] {
      const auto result=unique ? editor.artboards.make_artboard_unique(id) : editor.artboards.open_artboard(id);
      if (!result.ok) failed(QString::fromStdString(result.message));
      else { if(!unique&&frame_source)frame_source(editor.session.active_artboard_id());changed(); }
    });
  }
}

}  // namespace vecto::ui::windows
