#include "handoff_export.hpp"

#ifdef VECTO_LINKED_IMAGES
#include "file_browser_dialog.hpp"
#include "output_panel.hpp"
#include "product_dialog.hpp"
#include "vecto/application/exposure_sheet.hpp"
#include "vecto/application/output.hpp"
#include "vecto/application/output_handoff.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/text_commands.hpp"

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtGui/QPageSize>
#include <QtGui/QPainter>
#include <QtGui/QPdfWriter>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QListWidget>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>

namespace vecto::ui::windows {
namespace {

QString document_name(QWidget* parent) {
  auto title = parent ? parent->window()->windowTitle() : QString{};
  title.remove(QStringLiteral("[*]"));
  return title.section(QStringLiteral(" — "), 0, 0).trimmed();
}

bool write_bytes(const QString& path, const std::string& bytes) {
  QFile file(path);
  return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(bytes.data(), qint64(bytes.size())) == qint64(bytes.size());
}

// A paper exposure sheet: Frame, one column per layer and Notes, a heavier rule every
// second, the heading and page number on every page. Print colors, never themed.
bool write_pdf(const QString& path, const application::ExposureSheet& sheet) {
  QPdfWriter writer(path);
  writer.setPageSize(QPageSize(QPageSize::A4));
  writer.setResolution(300);
  writer.setTitle(QString::fromStdString(sheet.document + " — " + sheet.board));
  writer.setCreator(QStringLiteral("Vecto"));
  QPainter painter(&writer);
  if (!painter.isActive()) return false;
  const double mm = writer.resolution() / 25.4;
  const QRectF page(12 * mm, 12 * mm, writer.width() - 24 * mm, writer.height() - 24 * mm);
  const double heading = 10 * mm, row = 4.6 * mm, frame_width = 12 * mm;
  const double notes_width = std::max(28 * mm, page.width() * 0.22);
  const double column_width = sheet.columns.empty() ? 0 : (page.width() - frame_width - notes_width) / double(sheet.columns.size());
  const int rows_per_page = std::max(1, int((page.height() - heading - row) / row));
  const auto total = int(sheet.notes.size());
  const int pages = std::max(1, (total + rows_per_page - 1) / rows_per_page);
  QFont font(QStringLiteral("Sans Serif"));
  font.setPixelSize(int(row * 0.62));
  painter.setFont(font);
  const QPen thin(QColor(140, 140, 140), 0.15 * mm), heavy(QColor(0, 0, 0), 0.35 * mm);
  for (int page_index = 0; page_index < pages; ++page_index) {
    if (page_index && !writer.newPage()) return false;
    painter.setPen(Qt::black);
    painter.drawText(QRectF(page.left(), page.top(), page.width(), heading * 0.6), Qt::AlignLeft | Qt::AlignVCenter,
        QStringLiteral("%1 — %2 · %3 fps · frames %4–%5").arg(QString::fromStdString(sheet.document),
            QString::fromStdString(sheet.board)).arg(sheet.fps).arg(sheet.first).arg(sheet.last));
    painter.drawText(QRectF(page.left(), page.top(), page.width(), heading * 0.6), Qt::AlignRight | Qt::AlignVCenter,
                     QStringLiteral("Sheet %1 of %2").arg(page_index + 1).arg(pages));
    // Column titles.
    double y = page.top() + heading;
    const auto columns = [&](double top, const std::function<QString(int)>& text) {
      double x = page.left();
      painter.drawText(QRectF(x, top, frame_width, row), Qt::AlignCenter, text(-1));
      x += frame_width;
      for (int c = 0; c < int(sheet.columns.size()); ++c, x += column_width)
        painter.drawText(QRectF(x, top, column_width, row), Qt::AlignCenter,
                         painter.fontMetrics().elidedText(text(c), Qt::ElideRight, int(column_width - 0.5 * mm)));
      painter.drawText(QRectF(x + 1 * mm, top, notes_width - 1 * mm, row), Qt::AlignLeft | Qt::AlignVCenter,
                       painter.fontMetrics().elidedText(text(int(sheet.columns.size())), Qt::ElideRight, int(notes_width - 2 * mm)));
    };
    columns(y, [&](int c) {
      return c < 0 ? QStringLiteral("Frame") : c < int(sheet.columns.size()) ? QString::fromStdString(sheet.columns[std::size_t(c)].name)
                                                                            : QStringLiteral("Notes");
    });
    y += row;
    const int first = page_index * rows_per_page, last = std::min(total, first + rows_per_page);
    for (int r = first; r < last; ++r, y += row) {
      columns(y, [&](int c) {
        if (c < 0) return QString::number(sheet.first + r);
        return QString::fromStdString(c < int(sheet.columns.size()) ? sheet.columns[std::size_t(c)].cells[std::size_t(r)]
                                                                    : sheet.notes[std::size_t(r)]);
      });
      const bool second = sheet.fps > 0 && std::fmod(double(sheet.first + r + 1), sheet.fps) < 1e-6;
      painter.setPen(second ? heavy : thin);
      painter.drawLine(QPointF(page.left(), y + row), QPointF(page.right(), y + row));
      painter.setPen(Qt::black);
    }
    // Column rules and the frame around the table.
    painter.setPen(heavy);
    const double top = page.top() + heading, bottom = y;
    double x = page.left();
    painter.drawRect(QRectF(page.left(), top, page.width(), bottom - top));
    painter.drawLine(QPointF(page.left(), top + row), QPointF(page.right(), top + row));
    x += frame_width;
    painter.drawLine(QPointF(x, top), QPointF(x, bottom));
    painter.setPen(thin);
    for (std::size_t c = 0; c + 1 < sheet.columns.size(); ++c) {
      x += column_width;
      painter.drawLine(QPointF(x, top), QPointF(x, bottom));
    }
    painter.setPen(heavy);
    x = page.right() - notes_width;
    painter.drawLine(QPointF(x, top), QPointF(x, bottom));
  }
  return painter.end();
}

// Layers offered for export: the board's top-level objects and every Drawing Layer.
std::vector<core::Uuid> handoff_layers(const core::Document& document, const core::Uuid& board_id, bool drawings_only) {
  std::vector<core::Uuid> layers;
  const auto* board = document.find_artboard(board_id);
  if (!board) return layers;
  const std::function<void(const core::Uuid&, bool)> visit = [&](const core::Uuid& id, bool top) {
    const auto* group = document.find_group(id);
    const bool drawing_layer = group && group->drawing_sheet;
    if (drawing_layer || (top && !drawings_only)) layers.push_back(id);
    if (drawing_layer) return;
    if (const auto* children = document.children_of(id)) for (const auto& child : *children) visit(child, false);
  };
  for (const auto& child : board->children) visit(child, true);
  return layers;
}

}  // namespace

bool export_exposure_sheet(core::EditorServices& editor, QWidget* parent) {
  const auto board = editor.session.active_artboard_id();
  auto sheet = application::exposure_sheet(editor.session.document(), board, document_name(parent).toStdString());
  if (sheet.columns.empty()) {
    show_message(parent, DialogTone::info, QStringLiteral("Export Exposure Sheet"),
                 QStringLiteral("The active artboard has no Drawing Layers to write an exposure sheet for."));
    return false;
  }
  const auto path = run_file_browser(parent, {.mode = FileBrowserMode::save, .title = QStringLiteral("Export Exposure Sheet"),
      .filters = QStringLiteral("Printable exposure sheet (*.pdf);;Spreadsheet (*.csv);;XDTS exchange timesheet (*.xdts)"),
      .current_path = QString::fromStdString(application::output_name_part(sheet.board)) + QStringLiteral(".pdf")});
  if (path.isEmpty()) return false;
  const auto suffix = QFileInfo(path).suffix().toLower();
  const bool written = suffix == QStringLiteral("csv") ? write_bytes(path, application::exposure_sheet_csv(sheet))
                     : suffix == QStringLiteral("xdts") ? write_bytes(path, application::exposure_sheet_xdts(sheet))
                     : write_pdf(suffix == QStringLiteral("pdf") ? path : path + QStringLiteral(".pdf"), sheet);
  if (!written) show_message(parent, DialogTone::error, QStringLiteral("Export Exposure Sheet"),
                             QStringLiteral("The exposure sheet could not be written to %1.").arg(path));
  return written;
}

void export_layers_and_cels(core::EditorServices& editor, QWidget* parent, const std::function<OutputPanel*()>& output) {
  const auto fail = [&](const QString& message) {
    show_message(parent, DialogTone::warning, QStringLiteral("Export Layers and Cels"), message);
  };
  if (editor.session.transaction_active()) return fail(QStringLiteral("Finish the active edit first."));
  const auto board_id = editor.session.active_artboard_id();
  const auto& document = editor.session.document();
  const auto* board = document.find_artboard(board_id);
  if (!board) return;
  ProductDialog dialog(parent, QStringLiteral("Export Layers and Cels"),
      QStringLiteral("Render layers separately on a transparent background for compositing, or each drawing once "
                     "for cleanup and coloring elsewhere; the exposure sheet times them."),
      DialogTone::question, u"layers");
  dialog.setObjectName(QStringLiteral("ExportLayersDialog"));
  auto* body = new QWidget(&dialog);
  auto* form = new QFormLayout(body);
  form->setContentsMargins(0, 0, 0, 0);
  auto* mode = new QComboBox(body);
  mode->setObjectName(QStringLiteral("ExportLayersMode"));
  mode->addItem(QStringLiteral("Each layer as an image sequence"));
  mode->addItem(QStringLiteral("Each drawing once, with the exposure sheet"));
  form->addRow(QStringLiteral("Export"), mode);
  auto* list = new QListWidget(body);
  list->setObjectName(QStringLiteral("ExportLayersList"));
  list->setMinimumSize(320, 200);
  form->addRow(QStringLiteral("Layers"), list);
  const auto fill = [&] {
    const bool cels = mode->currentIndex() == 1;
    list->clear();
    for (const auto& id : handoff_layers(document, board_id, cels)) {
      auto* item = new QListWidgetItem(QString::fromUtf8(std::string(document.name_of(id))), list);
      item->setData(Qt::UserRole, QString::fromStdString(id.text()));
      item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
      const auto* group = document.find_group(id);
      item->setCheckState(cels || (group && group->drawing_sheet) ? Qt::Checked : Qt::Unchecked);
    }
  };
  fill();
  QObject::connect(mode, &QComboBox::currentIndexChanged, list, fill);
  dialog.add_body(body);
  auto* confirm = dialog.add_button(QStringLiteral("Choose Folder…"), QDialog::Accepted, ProductDialog::ButtonRole::primary);
  confirm->setObjectName(QStringLiteral("ExportLayersConfirm"));
  dialog.add_cancel_button();
  dialog.set_default_button(confirm);
  if (dialog.exec() != QDialog::Accepted) return;
  std::vector<core::Uuid> layers;
  for (int row = 0; row < list->count(); ++row)
    if (list->item(row)->checkState() == Qt::Checked) layers.emplace_back(list->item(row)->data(Qt::UserRole).toString().toStdString());
  if (layers.empty()) return fail(QStringLiteral("Check at least one layer."));
  const auto folder = run_file_browser(parent, {.mode = FileBrowserMode::folder, .title = QStringLiteral("Export Layers and Cels")});
  if (folder.isEmpty()) return;
  try {
    const std::filesystem::path directory(folder.toStdWString());
    auto snapshot = application::capture_output(editor, board_id, core::RasterExportPreset{});
    const bool cels = mode->currentIndex() == 1;
    auto job = std::make_shared<application::OutputBatch>(cels
        ? application::make_cel_images(snapshot, layers, directory)
        : application::make_layer_sequences(snapshot, layers, {board->timeline.playback_start, board->timeline.playback_end, 1}, directory));
    if (cels) {
      const auto sheet = application::exposure_sheet(document, board_id, document_name(parent).toStdString());
      const auto path = directory / (application::output_name_part(board->name) + "_exposure-sheet.csv");
      if (std::filesystem::exists(path)) throw std::runtime_error("The exposure sheet already exists in this folder: " + path.string());
      if (!write_bytes(QString::fromStdWString(path.wstring()), application::exposure_sheet_csv(sheet)))
        throw std::runtime_error("The exposure sheet could not be written");
    }
    auto* panel = output();
    if (!panel) throw std::runtime_error("The Output panel is unavailable");
    panel->enqueue_handoff(std::move(job));
  } catch (const std::exception& error) {
    fail(QString::fromUtf8(error.what()));
  }
}

bool add_review_burn_in(core::EditorServices& editor, QWidget* parent) {
  const auto* board = editor.session.document().find_artboard(editor.session.active_artboard_id());
  if (!board || editor.session.transaction_active()) return false;
  const auto corner = core::transform_point(core::affine_from(board->transform), {board->width * 0.03, board->height * 0.95});
  auto result = editor.creation.create_text(corner);
  if (result.ok) result = editor.text.commit_text_edit();
  const auto text = editor.session.selection().primary;
  if (result.ok && text) result = editor.node_graphs.apply_node_preset({{*text, std::string(core::kGraphTextContent)}}, "timecode");
  if (result.ok && text) result = editor.hierarchy.rename_object(*text, "Review Burn-in");
  if (!result.ok) show_message(parent, DialogTone::error, QStringLiteral("Add Review Burn-in"), QString::fromStdString(result.message));
  return result.ok;
}

}  // namespace vecto::ui::windows
#endif  // VECTO_LINKED_IMAGES
