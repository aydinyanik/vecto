#include "storyboard_print.hpp"

#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "drawing_thumbnails.hpp"
#include "file_browser_dialog.hpp"
#include "product_dialog.hpp"
#include "segmented_checkbox.hpp"
#include "storyboard_card.hpp"
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/composition_time.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QDate>
#include <QtCore/QEvent>
#include <QtCore/QLocale>
#include <QtCore/QSaveFile>
#include <QtCore/QSettings>
#include <QtGui/QPageLayout>
#include <QtGui/QPageSize>
#include <QtGui/QPainter>
#include <QtGui/QPdfWriter>
#include <QtGui/QPixmap>
#include <QtWidgets/QButtonGroup>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace vecto::ui::windows {
namespace {

constexpr int kDpi = 300;                // page coordinates are pixels at this resolution
constexpr double kMm = kDpi / 25.4;      // one millimetre in page coordinates
constexpr int kPreviewPictureHeight = 192;
constexpr int kSaveResult = 2;           // ProductDialog result of Save PDF…

constexpr std::array kPaperTokens{"a4", "a3", "letter", "tabloid"};
constexpr std::array kPaperLabels{"A4", "A3", "Letter", "Tabloid"};

QPageSize page_size(StoryboardPaper paper) {
  switch (paper) {
    case StoryboardPaper::a3: return QPageSize(QPageSize::A3);
    case StoryboardPaper::letter: return QPageSize(QPageSize::Letter);
    case StoryboardPaper::tabloid: return QPageSize(QPageSize::Tabloid);
    case StoryboardPaper::a4: break;
  }
  return QPageSize(QPageSize::A4);
}

// The page in page coordinates (pixels at kDpi), turned for landscape.
QSizeF page_pixels(const StoryboardPrintOptions& options) {
  const auto size = QSizeF(page_size(options.paper).sizePixels(kDpi));
  return options.landscape ? size.transposed() : size;
}

const core::ArtboardCompositionIntent* shot_timing(const core::Document& document, const core::Uuid& id) {
  const auto* group = document.find_group(id);
  return group && group->composition ? &*group->composition : nullptr;
}

// The source frame a shot shows halfway through its interval (as the Storyboard editor).
double middle_frame(const core::Document& document, const core::Uuid& id) {
  const auto* timing = shot_timing(document, id);
  const auto* source = timing ? document.find_artboard(timing->source) : nullptr;
  if (!source) return 0;
  const auto& clock = source->timeline;
  const double middle = 0.5 * (timing->in_seconds + timing->out_seconds);
  const auto seconds = core::composition_source_seconds(*timing, middle, clock.playback_start, clock.playback_end,
      clock.fps, core::composition_elapsed_seconds(document, id, timing->in_seconds, middle, timing->speed));
  return std::floor(seconds.value_or(clock.playback_start / clock.fps) * clock.fps + 1e-9);
}

struct PrintShot final {
  core::Uuid id;
  core::Uuid source;
  double frame{};
};

// Picture of `shot` about `height` pixels tall.
using PictureSource = std::function<QPixmap(const PrintShot& shot, int height)>;

// The pages of one board: a grid of equal cards under a heading, numbered at the foot.
class StoryboardPages final {
 public:
  StoryboardPages(core::EditorServices& editor, const core::Uuid& board, const StoryboardPrintOptions& options,
                  QSizeF page)
      : editor_(editor), options_(options), page_(page) {
    const auto& document = editor.session.document();
    const auto* artboard = document.find_artboard(board);
    if (artboard) name_ = QString::fromStdString(artboard->name);
    for (const auto& id : editor.artboards.storyboard_shots(board)) {
      if (const auto* timing = shot_timing(document, id))
        shots_.push_back({id, timing->source, middle_frame(document, id)});
    }
    // Every card has the first shot's picture shape, so the rows line up.
    const auto* first = shots_.empty() ? artboard : document.find_artboard(shots_.front().source);
    if (first && first->width > 0 && first->height > 0) aspect_ = first->width / first->height;
    lay_out();
  }

  [[nodiscard]] int page_count() const {
    const auto shots = int(shots_.size());
    return std::max(1, (shots + per_page_ - 1) / per_page_);
  }
  [[nodiscard]] int shot_count() const { return int(shots_.size()); }
  [[nodiscard]] const QString& name() const { return name_; }

  // Paints page `index` (0-based) in page coordinates. `scale` is device pixels per page
  // pixel, so pictures are requested at the size they are shown.
  void paint(QPainter& painter, int index, double scale, const PictureSource& picture) const {
    const auto colors = storyboard_print_colors();
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    paint_frame(painter, index, colors);
    const auto& document = editor_.session.document();
    const auto display = storyboard_time_display();
    const int first = index * per_page_;
    const int last = std::min(int(shots_.size()), first + per_page_);
    const double row_width = columns_ * width_ + (columns_ - 1) * gap_x_;
    const double left = content_.left() + 0.5 * (content_.width() - row_width);
    for (int number = first; number < last; ++number) {
      const int cell = number - first;
      const QPointF origin(left + (cell % columns_) * (width_ + gap_x_),
                           content_.top() + (cell / columns_) * (height_ + gap_y_));
      const auto& shot = shots_[std::size_t(number)];
      const auto layout = storyboard_card_layout(origin, width_, aspect_, font_, rows());
      auto text = storyboard_card_text(document, shot.id, number + 1, display);
      if (!options_.timing) {
        text.timing.clear();
        text.transition.clear();
      }
      if (!options_.camera) text.camera.clear();
      if (!options_.notes) {
        text.action.clear();
        text.dialogue.clear();
      }
      const int height = std::clamp(int(std::ceil(layout.picture.height() * scale)), 8, 2160);
      paint_storyboard_card(painter, layout, text, picture(shot, height), colors, font_, false, false, 1.2 * kMm);
    }
    painter.restore();
  }

 private:
  // Hidden lines take no room, so cards without them are shorter and more fit a page.
  [[nodiscard]] StoryboardCardRows rows() const { return {options_.timing, options_.camera, options_.notes}; }

  void lay_out() {
    const double margin = 12 * kMm, heading = 10 * kMm, foot = 8 * kMm;
    content_ = QRectF(margin, margin + heading, page_.width() - 2 * margin,
                      page_.height() - 2 * margin - heading - foot);
    columns_ = std::clamp(options_.per_row, 1, 6);
    gap_x_ = 5 * kMm;
    gap_y_ = 6 * kMm;
    width_ = (content_.width() - gap_x_ * (columns_ - 1)) / columns_;
    // A card too tall for the page (one wide card on landscape paper) narrows until it fits.
    for (int pass = 0; pass < 4; ++pass) {
      font_.setPixelSize(int(std::lround(std::clamp(width_ * 0.062, 1.7 * kMm, 3.5 * kMm))));
      height_ = storyboard_card_layout({}, width_, aspect_, font_, rows()).card.height();
      if (height_ <= content_.height()) break;
      width_ *= 0.98 * content_.height() / height_;
    }
    const int rows = std::max(1, int((content_.height() + gap_y_) / (height_ + gap_y_)));
    per_page_ = rows * columns_;
  }

  // The heading (board name and date), its rule and the page number.
  void paint_frame(QPainter& painter, int index, const StoryboardCardColors& colors) const {
    const double margin = 12 * kMm;
    const QRectF heading(margin, margin, page_.width() - 2 * margin, 7 * kMm);
    QFont title = font_;
    title.setPixelSize(int(std::lround(4 * kMm)));
    title.setBold(true);
    QFont small = font_;
    small.setPixelSize(int(std::lround(2.8 * kMm)));
    const auto date = QLocale().toString(QDate::currentDate(), QStringLiteral("d MMMM yyyy"));
    painter.setFont(small);
    painter.setPen(colors.dim);
    const double date_width = painter.fontMetrics().horizontalAdvance(date) + 4 * kMm;
    painter.drawText(heading, Qt::AlignRight | Qt::AlignVCenter, date);
    painter.setFont(title);
    painter.setPen(colors.text);
    const auto name = name_.isEmpty() ? QStringLiteral("Storyboard") : name_;
    painter.drawText(heading.adjusted(0, 0, -date_width, 0), Qt::AlignLeft | Qt::AlignVCenter,
                     painter.fontMetrics().elidedText(name, Qt::ElideRight, int(heading.width() - date_width)));
    painter.setPen(QPen(colors.border, 0.25 * kMm));
    painter.drawLine(QPointF(heading.left(), heading.bottom() + 1 * kMm),
                     QPointF(heading.right(), heading.bottom() + 1 * kMm));
    painter.setFont(small);
    painter.setPen(colors.dim);
    const QRectF foot(margin, page_.height() - margin - 5 * kMm, page_.width() - 2 * margin, 5 * kMm);
    painter.drawText(foot, Qt::AlignRight | Qt::AlignVCenter,
                     QStringLiteral("Page %1 of %2").arg(index + 1).arg(page_count()));
    if (shots_.empty())
      painter.drawText(content_, Qt::AlignCenter, QStringLiteral("This board has no shots"));
  }

  core::EditorServices& editor_;
  StoryboardPrintOptions options_;
  QSizeF page_;
  QString name_;
  std::vector<PrintShot> shots_;
  double aspect_{16.0 / 9.0};
  QRectF content_;
  QFont font_;
  int columns_{3};
  int per_page_{1};
  double width_{}, height_{}, gap_x_{}, gap_y_{};
};

void help(QWidget* widget, const char* id, const QString& label) {
  const auto name = QString::fromLatin1(id);
  widget->setObjectName(name);
  widget->setAccessibleName(label);
  widget->setToolTip(attribute_tooltip(name));
  bind_attribute_help(widget, name, {}, label);
}

// The page preview: the current page on white paper inside a themed well.
class PagePreview final : public QWidget {
 public:
  explicit PagePreview(QWidget* parent) : QWidget(parent) {
    setMinimumSize(460, 320);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  }
  std::function<void(QPainter&, double scale)> paint_page;
  QSizeF paper_size;

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF well = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const double radius = ui_corner_radius(6, this);
    painter.setPen(theme_color(QColor("#3A3B36"), this));
    painter.setBrush(theme_color(QColor("#1B1C19"), this));
    painter.drawRoundedRect(well, radius, radius);
    if (paper_size.isEmpty() || !paint_page) return;
    const auto fitted = paper_size.scaled(well.size() - QSizeF(24, 24), Qt::KeepAspectRatio);
    const QRectF paper(well.center() - QPointF(fitted.width() / 2, fitted.height() / 2), fitted);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 70));
    painter.drawRect(paper.translated(2, 3));
    painter.setBrush(Qt::white);
    painter.drawRect(paper);
    const double scale = fitted.width() / paper_size.width();
    painter.translate(paper.topLeft());
    painter.scale(scale, scale);
    paint_page(painter, scale * devicePixelRatioF());
  }
  void changeEvent(QEvent* event) override {
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) update();
    QWidget::changeEvent(event);
  }
};

}  // namespace

StoryboardPrintOptions storyboard_print_options() {
  const QSettings settings;
  StoryboardPrintOptions options;
  const auto paper = storyboard_paper(settings.value(QStringLiteral("storyboard/print/paper")).toString());
  options.paper = paper.value_or(StoryboardPaper::a4);
  options.landscape = settings.value(QStringLiteral("storyboard/print/landscape"), false).toBool();
  options.per_row = std::clamp(settings.value(QStringLiteral("storyboard/print/perRow"), 3).toInt(), 1, 6);
  options.timing = settings.value(QStringLiteral("storyboard/print/timing"), true).toBool();
  options.camera = settings.value(QStringLiteral("storyboard/print/camera"), true).toBool();
  options.notes = settings.value(QStringLiteral("storyboard/print/notes"), true).toBool();
  return options;
}

void set_storyboard_print_options(const StoryboardPrintOptions& options) {
  QSettings settings;
  settings.setValue(QStringLiteral("storyboard/print/paper"),
                    QString::fromLatin1(kPaperTokens[std::size_t(options.paper)]));
  settings.setValue(QStringLiteral("storyboard/print/landscape"), options.landscape);
  settings.setValue(QStringLiteral("storyboard/print/perRow"), std::clamp(options.per_row, 1, 6));
  settings.setValue(QStringLiteral("storyboard/print/timing"), options.timing);
  settings.setValue(QStringLiteral("storyboard/print/camera"), options.camera);
  settings.setValue(QStringLiteral("storyboard/print/notes"), options.notes);
}

std::optional<StoryboardPaper> storyboard_paper(QStringView token) {
  for (std::size_t i = 0; i < kPaperTokens.size(); ++i)
    if (token.compare(QLatin1StringView(kPaperTokens[i])) == 0) return StoryboardPaper(int(i));
  return std::nullopt;
}

StoryboardPdfResult write_storyboard_pdf(core::EditorServices& editor, const core::Uuid& board, const QString& path,
                                         const StoryboardPrintOptions& options) {
  StoryboardPdfResult result;
  const auto& document = editor.session.document();
  if (!document.find_artboard(board)) {
    result.error = QStringLiteral("The board does not exist");
    return result;
  }
  const StoryboardPages pages(editor, board, options, page_pixels(options));
  if (pages.shot_count() == 0) {
    result.error = QStringLiteral("The board has no shots to print");
    return result;
  }
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly)) {
    result.error = QStringLiteral("Cannot write %1: %2").arg(path, file.errorString());
    return result;
  }
  {
    QPdfWriter writer(&file);
    writer.setResolution(kDpi);
    writer.setPageLayout(QPageLayout(page_size(options.paper),
                                     options.landscape ? QPageLayout::Landscape : QPageLayout::Portrait,
                                     QMarginsF(0, 0, 0, 0)));
    writer.setTitle(pages.name() + QStringLiteral(" — Storyboard"));
    writer.setCreator(QStringLiteral("Vecto"));
    QPainter painter(&writer);
    if (!painter.isActive()) {
      result.error = QStringLiteral("Cannot start the PDF page");
      file.cancelWriting();
      return result;
    }
    // Print resolution: pictures are rendered at the size they take on the page.
    const PictureSource picture = [&document](const PrintShot& shot, int height) {
      return QPixmap::fromImage(DrawingThumbnails::render_frame_now(document, shot.source, shot.frame, height));
    };
    for (int page = 0; page < pages.page_count(); ++page) {
      if (page > 0 && !writer.newPage()) {
        result.error = QStringLiteral("Cannot add a PDF page");
        file.cancelWriting();
        return result;
      }
      pages.paint(painter, page, 1.0, picture);
    }
    if (!painter.end()) {
      result.error = QStringLiteral("Cannot finish the PDF");
      file.cancelWriting();
      return result;
    }
  }
  if (!file.commit()) {
    result.error = QStringLiteral("Cannot write %1: %2").arg(path, file.errorString());
    return result;
  }
  result.pages = pages.page_count();
  result.shots = pages.shot_count();
  return result;
}

void print_storyboard_dialog(core::EditorServices& editor, const core::Uuid& board, QWidget* parent,
                             std::function<void(QString)> failed) {
  if (!editor.session.document().find_artboard(board)) return;
  auto options = storyboard_print_options();
  ProductDialog dialog(parent, QStringLiteral("Print Storyboard"),
                       QStringLiteral("Lay out this board's shot cards on pages and save them as a PDF."));
  dialog.setObjectName(QStringLiteral("StoryboardPrintDialog"));
  dialog.set_compact_editor();
  dialog.setMinimumWidth(660);

  auto* body = new QWidget(&dialog);
  auto* rows = new QVBoxLayout(body);
  rows->setContentsMargins(0, 0, 0, 0);
  rows->setSpacing(8);
  auto* form = new QGridLayout;
  form->setHorizontalSpacing(8);
  form->setVerticalSpacing(6);
  rows->addLayout(form);

  form->addWidget(new QLabel(QStringLiteral("Page"), body), 0, 0);
  auto* paper = new QComboBox(body);
  for (std::size_t i = 0; i < kPaperLabels.size(); ++i) paper->addItem(QString::fromLatin1(kPaperLabels[i]), int(i));
  paper->setCurrentIndex(int(options.paper));
  help(paper, "StoryboardPrintPage", QStringLiteral("Page size"));
  form->addWidget(paper, 0, 1);
  auto* orientation = new QHBoxLayout;
  orientation->setSpacing(0);
  auto* portrait = new SegmentedCheckBox(QStringLiteral("Portrait"), SegmentedCheckBox::Edge::left, body);
  auto* landscape = new SegmentedCheckBox(QStringLiteral("Landscape"), SegmentedCheckBox::Edge::right, body);
  auto* orientations = new QButtonGroup(body);
  orientations->setExclusive(true);
  for (auto* segment : {portrait, landscape}) {
    help(segment, "StoryboardPrintOrientation", segment->text());
    segment->setMinimumWidth(92);
    orientations->addButton(segment);
    orientation->addWidget(segment);
  }
  (options.landscape ? landscape : portrait)->setChecked(true);
  orientation->addStretch();
  form->addLayout(orientation, 0, 2, 1, 2);

  form->addWidget(new QLabel(QStringLiteral("Per row"), body), 1, 0);
  auto* per_row = new ScrubbableDoubleSpinBox(body);
  per_row->setRange(1, 6);
  per_row->setDecimals(0);
  per_row->setSingleStep(1);
  per_row->setDefaultValue(3);
  per_row->setValue(options.per_row);
  help(per_row, "StoryboardPrintPerRow", QStringLiteral("Cards per row"));
  form->addWidget(per_row, 1, 1);
  auto* shown = new QHBoxLayout;
  shown->setSpacing(10);
  shown->addWidget(new QLabel(QStringLiteral("Show"), body));
  const auto toggle = [&](const QString& label, const char* id, bool checked) {
    auto* box = new QCheckBox(label, body);
    box->setChecked(checked);
    help(box, id, QStringLiteral("Show ") + label);
    shown->addWidget(box);
    return box;
  };
  auto* timing = toggle(QStringLiteral("Timing"), "StoryboardPrintTiming", options.timing);
  auto* camera = toggle(QStringLiteral("Camera"), "StoryboardPrintCamera", options.camera);
  auto* notes = toggle(QStringLiteral("Action/Dialogue"), "StoryboardPrintNotes", options.notes);
  shown->addStretch();
  form->addLayout(shown, 1, 2, 1, 2);
  form->setColumnStretch(3, 1);

  auto* navigation = new QHBoxLayout;
  auto* caption = new QLabel(body);
  caption->setObjectName(QStringLiteral("StoryboardPrintCaption"));
  navigation->addWidget(caption, 1);
  const auto step = [&](const char* id, QStringView icon, const QString& label) {
    auto* button = new QToolButton(body);
    set_icon_button(button, icon, label, {14, 14});
    help(button, id, label);
    button->setAutoRaise(true);
    button->setFixedSize(24, 24);
    navigation->addWidget(button);
    return button;
  };
  auto* previous = step("StoryboardPrintPrevious", u"chevron-left", QStringLiteral("Previous page"));
  auto* next = step("StoryboardPrintNext", u"chevron-right", QStringLiteral("Next page"));
  rows->addLayout(navigation);
  auto* preview = new PagePreview(body);
  help(preview, "StoryboardPrintPreview", QStringLiteral("Page preview"));
  rows->addWidget(preview, 1);
  dialog.add_body(body);

  auto* save = dialog.add_button(QStringLiteral("Save PDF…"), kSaveResult, ProductDialog::ButtonRole::primary);
  help(save, "StoryboardPrintSavePdf", QStringLiteral("Save PDF"));
  auto* close = dialog.add_cancel_button(QStringLiteral("Close"));
  help(close, "StoryboardPrintClose", QStringLiteral("Close"));
  dialog.set_default_button(save);

  // Preview pictures are rendered once per shot and frame, small, and scaled to the cards.
  std::map<std::string, QPixmap> pictures;
  const PictureSource preview_picture = [&](const PrintShot& shot, int) {
    const auto key = shot.source.text() + '|' + std::to_string(std::lround(shot.frame * 1000));
    auto found = pictures.find(key);
    if (found == pictures.end()) {
      const auto image = DrawingThumbnails::render_frame_now(editor.session.document(), shot.source, shot.frame,
                                                             kPreviewPictureHeight);
      found = pictures.emplace(key, QPixmap::fromImage(image)).first;
    }
    return found->second;
  };
  int page = 0;
  std::unique_ptr<StoryboardPages> pages;
  const auto refresh = [&] {
    pages = std::make_unique<StoryboardPages>(editor, board, options, page_pixels(options));
    page = std::clamp(page, 0, pages->page_count() - 1);
    const auto name = pages->name().isEmpty() ? QStringLiteral("Storyboard") : pages->name();
    caption->setText(QStringLiteral("%1 — page %2 of %3").arg(name).arg(page + 1).arg(pages->page_count()));
    previous->setEnabled(page > 0);
    next->setEnabled(page + 1 < pages->page_count());
    save->setEnabled(pages->shot_count() > 0);
    preview->paper_size = page_pixels(options);
    preview->update();
  };
  preview->paint_page = [&](QPainter& painter, double scale) {
    if (pages) pages->paint(painter, page, scale, preview_picture);
  };
  const auto changed = [&] {
    options.paper = StoryboardPaper(paper->currentData().toInt());
    options.landscape = landscape->isChecked();
    options.per_row = std::clamp(int(std::lround(per_row->value())), 1, 6);
    options.timing = timing->isChecked();
    options.camera = camera->isChecked();
    options.notes = notes->isChecked();
    set_storyboard_print_options(options);
    refresh();
  };
  QObject::connect(paper, &QComboBox::currentIndexChanged, &dialog, changed);
  QObject::connect(orientations, &QButtonGroup::buttonToggled, &dialog, [&](QAbstractButton*, bool on) {
    if (on) changed();
  });
  QObject::connect(per_row, &QDoubleSpinBox::valueChanged, &dialog, changed);
  for (auto* box : {timing, camera, notes}) QObject::connect(box, &QCheckBox::toggled, &dialog, changed);
  QObject::connect(previous, &QToolButton::clicked, &dialog, [&] {
    --page;
    refresh();
  });
  QObject::connect(next, &QToolButton::clicked, &dialog, [&] {
    ++page;
    refresh();
  });
  refresh();

  // Save PDF… closes the dialog to choose the file; cancelling that returns to it.
  for (int result = dialog.exec(); result == kSaveResult; result = dialog.exec()) {
    const auto name = pages->name().isEmpty() ? QStringLiteral("Storyboard") : pages->name();
    auto path = run_file_browser(parent, {.mode = FileBrowserMode::save,
                                          .title = QStringLiteral("Save Storyboard PDF"),
                                          .filters = QStringLiteral("PDF (*.pdf)"),
                                          .suggested_name = name + QStringLiteral(" Storyboard.pdf")});
    if (path.isEmpty()) continue;
    if (!path.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive)) path += QStringLiteral(".pdf");
    const auto written = write_storyboard_pdf(editor, board, path, options);
    if (!written.error.isEmpty() && failed) failed(written.error);
    break;
  }
}

}  // namespace vecto::ui::windows
