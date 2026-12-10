#include "../desktop/print_controller.hpp"
#include "../numeric_field.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "file_browser_dialog.hpp"
#include "product_dialog.hpp"
#include "print_artboard_thumbnails.hpp"
#include "print_preset_dialog.hpp"
#include "ui_theme_colors.hpp"
#include "ui_theme.hpp"
#include "ui_icons.hpp"
#include <QtCore/QJsonArray>
#include <QtCore/QTimer>
#include <QtCore/QMap>
#include <QtCore/QSignalBlocker>
#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>
#include <QtGui/QPainter>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QGroupBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QSplitter>
#include <QtWidgets/QTabWidget>
#include <QtWidgets/QTabBar>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>

namespace vecto_desktop {
namespace {
using namespace vecto::ui;
using namespace vecto::ui::windows;

void help(QWidget* widget, const char* id, const QString& label) {
  widget->setObjectName(QString::fromLatin1(id));
  widget->setAccessibleName(label);
  bind_attribute_help(widget, QString::fromLatin1(id), {}, label);
}

class SheetPreview final : public QWidget {
 public:
  explicit SheetPreview(QWidget* parent) : QWidget(parent) { setMinimumSize(320, 400); }
  QJsonObject sheet, media;
  QImage artwork;
 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.fillRect(rect(), neutral_theme_color(QColor("#15191C")));
    if (sheet.isEmpty()) {
      painter.setPen(palette().windowText().color());
      painter.drawText(rect().adjusted(20, 20, -20, -20), Qt::AlignCenter | Qt::TextWordWrap,
                       "Preparing sheet preview…");
      return;
    }
    const double w = media.value("width_pt").toDouble();
    const double h = media.value("height_pt").toDouble();
    const double scale = std::min((width() - 40) / w, (height() - 40) / h);
    painter.translate((width() - w * scale) / 2, (height() - h * scale) / 2);
    painter.scale(scale, scale);
    // Paper and artwork are physical simulation, not interface palette colors.
    painter.fillRect(QRectF(0, 0, w, h), Qt::white);
    const double l = media.value("left_pt").toDouble();
    const double t = media.value("top_pt").toDouble();
    painter.setPen(QPen(QColor(110, 110, 110), 1 / scale, Qt::DashLine));
    painter.drawRect(QRectF(l, t, w - l - media.value("right_pt").toDouble(),
                           h - t - media.value("bottom_pt").toDouble()));
    painter.setClipRect(QRectF(l, t, w - l - media.value("right_pt").toDouble(),
                              h - t - media.value("bottom_pt").toDouble()));
    if (!artwork.isNull()) {
      painter.setRenderHint(QPainter::SmoothPixmapTransform);
      painter.drawImage(QRectF(0, 0, w, h), artwork);
    }

  }
};

class PrintWindow final : public ProductDialog {
 public:
  PrintWindow(vecto::core::EditorServices& editor, PrintController& controller, QWidget& owner)
      : ProductDialog(&owner, "Print", {}, DialogTone::info),
        controller_(controller) {
    setObjectName("PrintWindow");
    setWindowTitle("Vecto — Print");
    set_compact_editor();
    // This editor supplies its own footer and keeps an equal inset on every side.
    set_custom_footer();
    setModal(false);
    resize(1040, 760);
    auto* body = new QWidget(this);
    set_themed_style_sheet(*body, render_settings_theme() + thin_appearance_scrollbar_theme());
    auto* layout = new QVBoxLayout(body);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);
    auto* split = new QSplitter(body);
    split->setHandleWidth(4);
    settings_ = new QWidget(split);
    settings_->setMinimumWidth(340);
    auto* settings_layout = new QVBoxLayout(settings_);
    settings_layout->setContentsMargins(0, 0, 0, 0);
    auto* header = new QFormLayout;
    header->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    settings_layout->addLayout(header);
    auto* tabs = new QTabWidget(settings_);
    tabs->setObjectName("PrintSections");
    tabs->setProperty("renderSettingsTabs", true);
    tabs->tabBar()->setProperty("renderSettingsTabs", true);
    tabs->setDocumentMode(true);
    tabs->tabBar()->setExpanding(false);
    tabs->tabBar()->setDrawBase(false);
    help(tabs->tabBar(), "print.sections", "Print settings sections");
    settings_layout->addWidget(tabs, 1);
    const auto tab = [tabs](const QString& title) {
      auto* scroll = new QScrollArea(tabs);
      scroll->setWidgetResizable(true);
      scroll->setFrameShape(QFrame::NoFrame);
      scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
      scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
      auto* content = new QWidget(scroll);
      auto* rows = new QVBoxLayout(content);
      rows->setContentsMargins(2, 16, 2, 2);
      rows->setSpacing(14);
      rows->setAlignment(Qt::AlignTop);
      rows->setSizeConstraint(QLayout::SetMinimumSize);
      scroll->setWidget(content);
      tabs->addTab(scroll, title);
      return rows;
    };
    const auto group = [](QVBoxLayout* rows, const QString& title) {
      auto* box = new QGroupBox(title, rows->parentWidget());
      box->setProperty("renderSettingsGroup", true);
      box->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
      auto* fields = new QFormLayout(box);
      fields->setContentsMargins(16, 38, 16, 16);
      fields->setSpacing(12);
      fields->setFormAlignment(Qt::AlignTop);
      fields->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
      fields->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
      rows->addWidget(box);
      return fields;
    };
    auto* general = tab("General");
    auto* form = group(general, "PAPER && OUTPUT");
    form_ = form;
    auto* destination_row = new QWidget(settings_);
    auto* destination_layout = new QHBoxLayout(destination_row);
    destination_layout->setContentsMargins(0, 0, 0, 0);
    destination_ = new QComboBox(destination_row);
    destination_->addItems({"Printer", "PDF"});
    help(destination_, "print.destination", "Destination");
    auto* refresh = button("Refresh printers", "print.refresh", destination_row);
    set_icon_button(refresh, u"rotate-cw", {}, {18, 18});
    help(refresh, "print.refresh", "Refresh printers");
    refresh->setFixedWidth(32);
    destination_layout->addWidget(destination_, 1);
    destination_layout->addWidget(refresh);
    header->addRow("Destination", destination_row);
    presets_ = button("Presets / Reset to Everyday…", "print.presets", settings_);
    header->addRow(presets_);
    printer_ = combo(form, "Printer", "print.printer", {});
    paper_ = combo(form, "Paper", "print.paper", {});
    tray_ = combo(form, "Source tray", "print.media_source", {});
    stock_ = combo(form, "Stock type", "print.media_type", {});
    orientation_ = combo(form, "Orientation", "print.landscape", {"Portrait", "Landscape"});
    paper_width_ = number(form, "Paper edge 1 (mm)", "print.paper_width_mm", 10, 5000, 210, 2);
    paper_height_ = number(form, "Paper edge 2 (mm)", "print.paper_height_mm", 10, 5000, 297, 2);
    copies_ = number(form, "Copies", "print.copies", 1, 999, 1, 0);
    collate_ = combo(form, "Copy order", "print.collate", {"Collated sets", "Uncollated sheets"});
    order_ = combo(form, "Sheet order", "print.reverse_order", {"First to last", "Last to first"});
    sides_ = combo(form, "Sides", "print.sides", {});
    color_ = combo(form, "Color", "print.color", {"Color", "Grayscale (printer)"});
    auto* scaling_form = group(general, "SCALING");
    scaling_ = combo(scaling_form, "Scaling", "print.scaling", {"Shrink oversized", "Actual size", "Fit to paper", "Custom"});
    percent_ = number(scaling_form, "Scale (%)", "print.percent", 1, 1000, 100, 1);
    rotate_ = new QCheckBox("Auto-rotate to fit", settings_);
    help(rotate_, "print.rotate", "Auto-rotate to fit");
    rotate_->setChecked(true);
    scaling_form->addRow(rotate_);
    auto* layout_page = tab("Layout");
    auto* layout_form = group(layout_page, "GRID");
    auto* placement_form = group(layout_page, "PLACEMENT");
    layout_mode_ = combo(layout_form, "Layout", "print.layout", {"Grid / one per sheet", "Saddle-stitch booklet", "Paired double-sided cards", "Poster tiles"});
    binding_ = combo(layout_form, "Binding", "print.binding", {"Left", "Right"});
    auto* marks_page = tab("Marks && bleed");
    auto* bleed_form = group(marks_page, "BLEED");
    auto* marks_form = group(marks_page, "TRIM MARKS");
    const auto field = [&](QFormLayout* f, const char* label, const char* key,
                           double low, double high, double value, int decimals) {
      const auto id = QByteArray("print.") + key;
      auto* n = number(f, label, id.constData(), low, high, value, decimals);
      layout_fields_.insert(QString::fromLatin1(key), n);
      connect(n, &QDoubleSpinBox::valueChanged, this, [this] { changed(); });
    };
    field(layout_form, "Rows", "rows", 1, 20, 1, 0);
    field(layout_form, "Columns", "columns", 1, 20, 1, 0);
    field(layout_form, "Tile overlap (mm)", "poster_overlap_mm", 0, 100, 5, 2);
    poster_tiles_ = new QLineEdit(layout_page->parentWidget());
    poster_tiles_->setPlaceholderText("All tiles; or 1,3,5");
    help(poster_tiles_, "print.poster_tiles", "Resolved poster tiles");
    layout_form->addRow("Print tiles", poster_tiles_);
    connect(poster_tiles_, &QLineEdit::textChanged, this, [this] { changed(); });
    field(layout_form, "Horizontal gap (mm)", "gap_x_mm", 0, 100, 0, 2);
    field(layout_form, "Vertical gap (mm)", "gap_y_mm", 0, 100, 0, 2);
    field(placement_form, "Sheet margin (mm)", "margin_mm", 0, 100, 0, 2);
    field(placement_form, "Offset X (mm)", "offset_x_mm", -100, 100, 0, 2);
    field(placement_form, "Offset Y (mm)", "offset_y_mm", -100, 100, 0, 2);
    field(placement_form, "Pages per signature", "signature_pages", 4, 64, 16, 0);
    layout_fields_.value("signature_pages")->setSingleStep(4);
    field(placement_form, "Innermost creep (mm)", "creep_mm", 0, 25, 0, 2);
    field(bleed_form, "Bleed (mm)", "bleed_mm", 0, 25, 0, 2);
    trim_marks_ = new QCheckBox("Trim marks", marks_form->parentWidget());
    help(trim_marks_, "print.trim_marks", "Trim marks");
    marks_form->addRow(trim_marks_);
    connect(trim_marks_, &QCheckBox::toggled, this, [this] { changed(); });
    field(marks_form, "Mark gap (mm)", "mark_offset_mm", 0, 25, 2, 2);
    field(marks_form, "Mark length (mm)", "mark_length_mm", .1, 25, 3, 2);
    field(marks_form, "Line weight (pt)", "mark_width_pt", .1, 2, .25, 2);
    auto* quantity_form = group(settings_layout, "ARTBOARDS");
    quantity_ = number(quantity_form, "Artboard quantity", "print.quantity", 1, 999, 1, 0);
    artboards_ = new QListWidget(settings_);
    artboards_->setFixedHeight(120);
    artboards_->setViewMode(QListView::IconMode);
    artboards_->setResizeMode(QListView::Adjust);
    artboards_->setMovement(QListView::Static);
    artboards_->setIconSize({96, 80});
    artboards_->setGridSize({128, 112});
    artboards_->setUniformItemSizes(true);
    artboards_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    artboards_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    artboards_->setSpacing(4);
    help(artboards_, "print.artboards", "Artboards in print order");
    quantity_form->addRow(artboards_);
    auto* preview_column = new QWidget(split);
    auto* preview_layout = new QVBoxLayout(preview_column);
    preview_layout->setContentsMargins(0, 0, 0, 0);
    auto* toolbar = new QHBoxLayout;
    page_ = new QComboBox(preview_column);
    help(page_, "print.page", "Preview sheet");
    toolbar->addWidget(page_, 1);
    zoom_ = new ScrubbableDoubleSpinBox(preview_column);
    zoom_->setRange(25, 300);
    zoom_->setValue(100);
    zoom_->setSuffix(" %");
    help(zoom_, "print.zoom", "Preview zoom");
    toolbar->addWidget(zoom_);
    auto* fit = button("Fit sheet", "print.fit", preview_column);
    toolbar->addWidget(fit);
    preview_layout->addLayout(toolbar);
    preview_scroll_ = new QScrollArea(preview_column);
    preview_scroll_->viewport()->installEventFilter(this);
    preview_scroll_->setFrameShape(QFrame::NoFrame);
    preview_scroll_->setWidgetResizable(false);
    sheet_ = new SheetPreview(preview_scroll_);
    help(sheet_, "print.preview", "Sheet layout preview");
    preview_scroll_->setWidget(sheet_);
    preview_layout->addWidget(preview_scroll_, 1);
    scale_ = new QLabel(preview_column);
    scale_->setWordWrap(true);
    preview_layout->addWidget(scale_);
    auto* delivery = new QHBoxLayout;
    report_ = button("Export job report", "print.report", preview_column);
    reprint_ = button("Reprint exact output", "print.reprint", preview_column);
    test_sheet_ = button("Prepare test sheet", "print.test_sheet", preview_column);
    delivery->addWidget(test_sheet_);
    delivery->addWidget(report_);
    delivery->addWidget(reprint_);
    delivery->addStretch();
    preview_layout->addLayout(delivery);
    split->setStretchFactor(1, 1);
    split->setChildrenCollapsible(false);
    split->setSizes({340, 660});
    layout->addWidget(split, 1);
    summary_ = new QLabel(body);
    summary_->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    summary_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    // Status shares the button row; no blank message band or preview resizing.
    summary_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    summary_->setMinimumWidth(0);
    auto* actions = new QHBoxLayout;
    prepare_ = button("Preview and preflight", "print.prepare", body);
    cancel_job_ = button("Cancel job", "print.cancel_job", body);
    auto* status = button("Queue status", "print.status", body);
    open_ = button("Open PDF", "print.open", body);
    submit_ = button("Print", "print.submit", body);
    auto* close = button("Close", "print.close", body);
    for (auto* b : {prepare_, cancel_job_, status, open_}) actions->addWidget(b);
    actions->addWidget(summary_, 1);
    actions->addWidget(submit_);
    actions->addWidget(close);
    layout->addLayout(actions);
    add_body(body);

    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    connect(presets_, &QPushButton::clicked, this, [this] {
      preview_delay_.stop();
      // Automation can replace the capture between display polls. Save the
      // controller's current validated job, never the last displayed job ID.
      const auto state = controller_.request("describe");
      const auto captured = state.value("job").toObject();
      const auto status = captured.value("status").toString();
      const bool can_save = !dirty_ && !state.value("busy").toBool() &&
          (status == "ready" || status == "saved" || status == "submitted");
      const auto settings = show_print_presets(this, controller_, can_save ? captured.value("id").toString() : QString{});
      if (settings) {
        restore_ = *settings;
        restore_.insert("preview_zoom", zoom_->value());
        const QSignalBlocker boards_block(artboards_);
        const QSignalBlocker quantity_block(quantity_);
        for (int i = 0; i < artboards_->count(); ++i) artboards_->item(i)->setData(Qt::UserRole + 1, 1);
        quantity_->setValue(1);
        restored_ = false;
        dirty_ = true;
        ui_dirty_ = true;
        poll();
        changed();
      } else if (dirty_) preview_delay_.start();
    });
    connect(refresh, &QPushButton::clicked, this, [this] { invoke("refresh"); });
    connect(prepare_, &QPushButton::clicked, this, [this] { prepare(); });
    preview_delay_.setSingleShot(true);
    preview_delay_.setInterval(150);
    connect(&preview_delay_, &QTimer::timeout, this, [this] {
      if (!restored_ || controller_.request("describe").value("busy").toBool()) {
        if (restored_ && dirty_) controller_.supersede_preparation();
        preview_delay_.start();
        return;
      }
      if (paper_->count() > 0) prepare();
    });
    connect(cancel_job_, &QPushButton::clicked, this, [this] {
      preview_delay_.stop();
      invoke("cancel", {{"job", job_.value("id")}});
    });
    connect(status, &QPushButton::clicked, this, [this] { invoke("status", {{"job", job_.value("id")}}); });
    connect(open_, &QPushButton::clicked, this, [this] {
      QDesktopServices::openUrl(QUrl::fromLocalFile(job_.value("destination").toString()));
    });
    connect(report_, &QPushButton::clicked, this, [this] {
      FileBrowserRequest request;
      request.mode = FileBrowserMode::save;
      request.title = "Export print job report (new filename)";
      request.filters = "JSON (*.json)";
      request.suggested_name = "Print-report.json";
      const auto path = run_file_browser(this, request);
      if (!path.isEmpty()) invoke("report", {{"job", job_.value("id")}, {"path", path}});
    });
    connect(test_sheet_, &QPushButton::clicked, this, [this] {
      preview_delay_.stop();
      if (!invoke("prepare_test", {{"job", job_.value("id")}, {"page", page_->currentIndex()}})) return;
      const QSignalBlocker copies_block(copies_);
      const QSignalBlocker collate_block(collate_);
      const QSignalBlocker order_block(order_);
      copies_->setValue(1);
      collate_->setCurrentIndex(0);
      order_->setCurrentIndex(0);
      prepared_id_ = controller_.request("describe").value("job").toObject().value("id").toString();
      dirty_ = false;
      preview_page_ = -1;
    });
    connect(reprint_, &QPushButton::clicked, this, [this] {
      preview_delay_.stop();
      QString message = QStringLiteral("Repeat the retained output: %1 physical sheets, including %2 copies. "
          "The original PDF and settings are reused; edits to artwork or settings are not included.")
          .arg(job_.value("physical_sheets").toInt()).arg(job_.value("copies").toInt());
      for (const auto& value : job_.value("findings").toArray())
        message += "\n\n" + value.toObject().value("message").toString();
      ProductDialog confirm(this, "Repeat exact captured output?", message, DialogTone::warning);
      confirm.setObjectName("PrintReprintConfirmation");
      auto* repeat = confirm.add_button("Repeat output", QDialog::Accepted, ProductDialog::ButtonRole::primary);
      auto* back = confirm.add_cancel_button("Go back");
      help(repeat, "print.reprint_confirm", "Confirm additional identical output");
      help(back, "print.back", "Return to print settings");
      confirm.set_default_button(back);
      if (confirm.exec() != QDialog::Accepted) return;
      QJsonObject request{{"job", job_.value("id")}, {"accept_warnings", true}};
      if (job_.value("printer").toString().isEmpty()) {
        FileBrowserRequest file;
        file.mode = FileBrowserMode::save;
        file.title = "Save identical print PDF (new filename)";
        file.filters = "PDF (*.pdf)";
        file.suggested_name = "Print-copy.pdf";
        const auto path = run_file_browser(this, file);
        if (path.isEmpty()) return;
        request.insert("path", path);
      }
      if (invoke("reprint", request)) {
        prepared_id_ = controller_.request("describe").value("job").toObject().value("id").toString();
        dirty_ = false;
      }
    });
    connect(submit_, &QPushButton::clicked, this, [this] {
      if (dirty_ || controller_.request("describe").value("busy").toBool()) return;
      QJsonObject p{{"job", job_.value("id")}, {"accept_warnings", true}};
      QStringList warnings;
      for (const auto& value : job_.value("findings").toArray()) {
        const auto finding = value.toObject();
        if (finding.value("severity") == "warning") warnings.append(finding.value("message").toString());
      }
      warnings.removeDuplicates();
      if (!warnings.isEmpty()) {
        ProductDialog warning(this, "Continue with output?", warnings.join("\n\n"), DialogTone::warning);
        warning.setObjectName("PrintWarnings");
        auto* proceed = warning.add_button(destination_->currentIndex() == 0 ? "Print anyway" : "Save PDF anyway",
            QDialog::Accepted, ProductDialog::ButtonRole::primary);
        auto* back = warning.add_cancel_button("Go back");
        help(proceed, "print.continue", "Continue with output warnings");
        help(back, "print.back", "Return to print settings");
        warning.set_default_button(back);
        if (warning.exec() != QDialog::Accepted) return;
      }
      if (destination_->currentIndex() == 1) {
        FileBrowserRequest request;
        request.mode = FileBrowserMode::save;
        request.title = "Save print PDF (new filename)";
        request.filters = "PDF (*.pdf)";
        request.suggested_name = "Print.pdf";
        const auto path = run_file_browser(this, request);
        if (path.isEmpty()) return;
        p.insert("path", path);
      }
      invoke("submit", p);
    });
    connect(destination_, &QComboBox::currentIndexChanged, this, [this] { rebuild_paper(); changed(); });
    connect(destination_, &QComboBox::currentIndexChanged, status, [this, status] {
      status->setVisible(destination_->currentIndex() == 0);
    });
    connect(printer_, &QComboBox::currentIndexChanged, this, [this] { rebuild_paper(); changed(); });
    connect(paper_, &QComboBox::currentIndexChanged, this, [this] { rebuild_stock(); });
    connect(tray_, &QComboBox::currentIndexChanged, this, [this] { rebuild_stock(); changed(); });
    const auto booklet_mode = [this] {
      if (layout_mode_->currentIndex() == 1)
        sides_->setCurrentIndex(sides_->findData(orientation_->currentIndex() == 1 ?
            "two-sided-short-edge" : "two-sided-long-edge"));
      else if (layout_mode_->currentIndex() == 2 && sides_->currentData() == "one-sided")
        sides_->setCurrentIndex(sides_->findData("two-sided-long-edge"));
      else if (layout_mode_->currentIndex() == 3) {
        sides_->setCurrentIndex(sides_->findData("one-sided"));
        if (scaling_->currentIndex() != 3) scaling_->setCurrentIndex(1);
        layout_fields_.value("offset_x_mm")->setValue(0);
        layout_fields_.value("offset_y_mm")->setValue(0);
      }
      changed();
    };
    connect(layout_mode_, &QComboBox::currentIndexChanged, this, booklet_mode);
    connect(orientation_, &QComboBox::currentIndexChanged, this, booklet_mode);
    connect(binding_, &QComboBox::currentIndexChanged, this, [this] { changed(); });
    for (auto* c : {paper_, scaling_, color_, collate_, order_, sides_, orientation_, stock_})
      connect(c, &QComboBox::currentIndexChanged, this, [this] { changed(); });
    for (auto* n : {copies_, percent_, paper_width_, paper_height_})
      connect(n, &QDoubleSpinBox::valueChanged, this, [this] { changed(); });
    connect(rotate_, &QCheckBox::toggled, this, [this] { changed(); });
    connect(artboards_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* item) {
      const QSignalBlocker block(quantity_);
      quantity_->setEnabled(item != nullptr);
      quantity_->setValue(item ? item->data(Qt::UserRole + 1).toInt() : 1);
    });
    connect(quantity_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
      if (auto* item = artboards_->currentItem()) item->setData(Qt::UserRole + 1, static_cast<int>(value));
    });
    connect(artboards_, &QListWidget::itemChanged, this, [this] { changed(); });
    connect(zoom_, &QDoubleSpinBox::valueChanged, this, [this] { resize_preview(); });
    connect(fit, &QPushButton::clicked, this, [this] { zoom_->setValue(100); resize_preview(); });
    connect(page_, &QComboBox::currentIndexChanged, this, [this] { preview_page_ = -1; ui_dirty_ = true; });
    const auto description = controller_.request("describe");
    restore_ = controller_.window_draft();
    if (restore_.isEmpty()) restore_ = description.value("last_validated_settings").toObject();
    const auto described_boards = description.value("artboards").toArray();
    const bool explicit_boards = std::any_of(described_boards.begin(), described_boards.end(),
        [](const auto& board) { return board.toObject().value("selected").toBool(); });
    for (const auto& value : described_boards) {
      const auto board = value.toObject();
      auto* item = new QListWidgetItem(artboards_);
      item->setData(Qt::AccessibleTextRole, board.value("name").toString());
      item->setToolTip(board.value("name").toString() + "\n" + attribute_tooltip("print.artboards"));
      item->setData(Qt::UserRole, board.value("id").toString());
      item->setData(Qt::UserRole + 1, restore_.value("quantities").toObject().value(board.value("id").toString()).toInt(1));
      item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
      const bool selected = restore_.contains("artboards")
          ? restore_.value("artboards").toArray().contains(board.value("id"))
          : !explicit_boards || board.value("selected").toBool();
      item->setCheckState(board.value("visible").toBool() && selected ? Qt::Checked : Qt::Unchecked);
    }
    if (artboards_->count()) artboards_->setCurrentRow(0);
    attach_print_artboard_thumbnails(editor, *artboards_);
    connect(&timer_, &QTimer::timeout, this, [this] { poll(); });
    timer_.start(100);
    invoke("refresh");
  }
 protected:
  void done(int result) override {
    // Do not overwrite a retained draft if dismissal precedes async restoration.
    if (restored_) {
      auto draft = parameters();
      QJsonObject quantities;
      for (int i = 0; i < artboards_->count(); ++i) {
        const auto* item = artboards_->item(i);
        quantities.insert(item->data(Qt::UserRole).toString(), item->data(Qt::UserRole + 1).toInt());
      }
      draft.insert("quantities", quantities);
      draft.insert("preview_zoom", zoom_->value());
      controller_.set_window_draft(std::move(draft));
    }
    preview_delay_.stop();
    ProductDialog::done(result);
  }
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (preview_scroll_ && watched == preview_scroll_->viewport() && event->type() == QEvent::Resize && sheet_)
      resize_preview();
    return ProductDialog::eventFilter(watched, event);
  }
  void resizeEvent(QResizeEvent* event) override {
    ProductDialog::resizeEvent(event);
    if (sheet_) resize_preview();
  }
 private:
  QComboBox* combo(QFormLayout* form, const QString& label, const char* id, const QStringList& choices) {
    auto* widget = new QComboBox(settings_);
    widget->addItems(choices);
    help(widget, id, label);
    form->addRow(label, widget);
    return widget;
  }
  ScrubbableDoubleSpinBox* number(QFormLayout* form, const QString& label, const char* id,
                                 double low, double high, double value, int decimals) {
    auto* widget = new ScrubbableDoubleSpinBox(settings_);
    widget->setRange(low, high);
    widget->setDecimals(decimals);
    if (decimals == 0) {
      // Shared display precision deliberately retains fractional values. Counts
      // instead need Qt's integer validation and rounding on every edit path.
      widget->QDoubleSpinBox::setDecimals(0);
      widget->setSingleStep(1);
    }
    widget->setValue(value);
    widget->setDefaultValue(value);
    help(widget, id, label);
    form->addRow(label, widget);
    return widget;
  }
  QPushButton* button(const QString& label, const char* id, QWidget* parent) {
    auto* widget = new QPushButton(label, parent);
    widget->setAutoDefault(false);
    widget->setDefault(false);
    help(widget, id, label);
    return widget;
  }
  void changed() {
    ui_dirty_ = true;
    dirty_ = true;
    submit_->setEnabled(false);
    percent_->setEnabled(scaling_->currentIndex() == 3);
    const bool custom_paper = destination_->currentIndex() == 1 && paper_->currentData() == "custom";
    form_->setRowVisible(paper_width_, custom_paper);
    form_->setRowVisible(paper_height_, custom_paper);
    const bool booklet = layout_mode_->currentIndex() == 1;
    const bool poster = layout_mode_->currentIndex() == 3;
    binding_->setEnabled(booklet);
    layout_fields_.value("signature_pages")->setEnabled(booklet);
    layout_fields_.value("creep_mm")->setEnabled(booklet);
    layout_fields_.value("rows")->setEnabled(!booklet && !poster);
    layout_fields_.value("columns")->setEnabled(!booklet && !poster);
    layout_fields_.value("poster_overlap_mm")->setEnabled(poster);
    poster_tiles_->setEnabled(poster);
    layout_fields_.value("offset_x_mm")->setEnabled(!poster);
    layout_fields_.value("offset_y_mm")->setEnabled(!poster);
    rotate_->setEnabled(layout_mode_->currentIndex() == 0);
    if (booklet) {
      layout_fields_.value("rows")->setValue(1);
      layout_fields_.value("columns")->setValue(2);
      rotate_->setChecked(false);
    }
    if (poster) {
      layout_fields_.value("rows")->setValue(1);
      layout_fields_.value("columns")->setValue(1);
      rotate_->setChecked(false);
    }
    preview_delay_.start();
  }
  void prepare() {
    preview_delay_.stop();
    if (invoke("prepare", parameters())) {
      dirty_ = false;
      prepared_id_ = controller_.request("describe").value("job").toObject().value("id").toString();
      preview_page_ = -1;
    }
  }
  bool invoke(const QString& operation, const QJsonObject& p = {}) {
    ui_dirty_ = true;
    try {
      const auto result = controller_.request(operation, p);
      if (result.value("busy").toBool()) {
        submit_->setEnabled(false);
        prepare_->setEnabled(false);
        page_->setEnabled(false);
      }
      error_.clear();
      return true;
    } catch (const std::exception& e) {
      error_ = QString::fromUtf8(e.what());
      return false;
    }
  }
  QJsonObject parameters() const {
    QJsonArray boards;
    QJsonObject quantities;
    for (int i = 0; i < artboards_->count(); ++i) {
      const auto* item = artboards_->item(i);
      if (item->checkState() != Qt::Checked) continue;
      const auto id = item->data(Qt::UserRole).toString();
      boards.append(id);
      quantities.insert(id, item->data(Qt::UserRole + 1).toInt());
    }
    const QStringList modes{"shrink", "actual", "fit", "custom"};
    QJsonArray tiles;
    for (const auto& token : poster_tiles_->text().split(',', Qt::SkipEmptyParts)) {
      bool numeric = false;
      const double value = token.trimmed().toDouble(&numeric);
      tiles.append(numeric ? QJsonValue(value) : QJsonValue(token.trimmed()));
    }
    QJsonObject result{{"destination", destination_->currentIndex() == 0 ? "printer" : "pdf"},
        {"printer", printer_->currentData().toString()}, {"media", paper_->currentData().toString()},
        {"scaling", modes.value(scaling_->currentIndex())}, {"percent", percent_->value()},
        {"copies", copies_->value()}, {"grayscale", color_->currentIndex() == 1},
        {"collate", collate_->currentIndex() == 0}, {"reverse_order", order_->currentIndex() == 1},
        {"sides", sides_->currentData().toString()},
        {"layout", layout_mode_->currentIndex() == 1 ? "booklet" : layout_mode_->currentIndex() == 2 ? "paired_cards" : layout_mode_->currentIndex() == 3 ? "poster" : "grid"},
        {"poster_tiles", tiles},
        {"binding", binding_->currentIndex() == 1 ? "right" : "left"},
        {"landscape", orientation_->currentIndex() == 1},
        {"paper_width_mm", paper_width_->value()}, {"paper_height_mm", paper_height_->value()},
        {"media_source", tray_->currentData().toString()}, {"media_type", stock_->currentData().toString()},
        {"auto_rotate", rotate_->isChecked()}, {"artboards", boards}, {"quantities", quantities},
        {"preview_page", std::max(0, page_->currentIndex())},
        {"trim_marks", trim_marks_->isChecked()}};
    for (auto it = layout_fields_.begin(); it != layout_fields_.end(); ++it) result.insert(it.key(), it.value()->value());
    return result;
  }

  void rebuild_stock() {
    const bool printer = destination_->currentIndex() == 0;
    const auto previous_source = tray_->currentData().toString();
    const auto previous_type = stock_->currentData().toString();
    const QSignalBlocker source_signals(tray_);
    const QSignalBlocker type_signals(stock_);
    tray_->clear();
    stock_->clear();
    tray_->addItem("Automatic", "auto");
    stock_->addItem("Automatic", "auto");
    QJsonArray candidates;
    if (printer) {
      for (const auto& value : description_.value("printers").toArray()) {
        const auto device = value.toObject();
        if (device.value("name").toString() != printer_->currentData().toString()) continue;
        for (const auto& entry : device.value("stock").toArray()) {
          const auto candidate = entry.toObject();
          if (candidate.value("id") != paper_->currentData().toString()) continue;
          candidates.append(candidate);
          const auto source = candidate.value("source").toString();
          if (!source.isEmpty() && tray_->findData(source) < 0) tray_->addItem(source, source);
        }
      }
    }
    tray_->setCurrentIndex(tray_->findData(!printer || previous_source.isEmpty() ? "auto" : previous_source));
    for (const auto& entry : candidates) {
      const auto candidate = entry.toObject();
      if (tray_->currentData() != "auto" && candidate.value("source") != tray_->currentData().toString()) continue;
      const auto type = candidate.value("type").toString();
      if (!type.isEmpty() && stock_->findData(type) < 0) stock_->addItem(type, type);
    }
    stock_->setCurrentIndex(stock_->findData(!printer || previous_type.isEmpty() ? "auto" : previous_type));
    form_->setRowVisible(tray_, printer);
    form_->setRowVisible(stock_, printer);
  }

  void rebuild_paper() {
    if (!paper_) return;
    const auto previous = paper_->currentData().toString();
    paper_->clear();
    QJsonArray sizes = description_.value("pdf_media").toArray();
    QString default_media;
    if (destination_->currentIndex() == 0) {
      sizes = {};
      for (const auto& p : description_.value("printers").toArray()) {
        const auto device = p.toObject();
        if (device.value("name").toString() == printer_->currentData().toString()) {
          sizes = device.value("media").toArray();
          default_media = device.value("default_media").toString();
        }
      }
    }
    for (const auto& value : sizes) {
      const auto m = value.toObject();
      paper_->addItem(QStringLiteral("%1 · %2 × %3 mm").arg(m.value("id").toString())
          .arg(m.value("width_pt").toDouble() * 25.4 / 72, 0, 'f', 1)
          .arg(m.value("height_pt").toDouble() * 25.4 / 72, 0, 'f', 1), m.value("id").toString());
    }
    if (destination_->currentIndex() == 1) paper_->addItem("Custom size", "custom");
    const auto chosen = paper_->findData(previous.isEmpty() ? default_media : previous);
    if (chosen >= 0) paper_->setCurrentIndex(chosen);
    const bool printer = destination_->currentIndex() == 0;
    const auto previous_sides = sides_->currentData().toString();
    const QSignalBlocker side_signals(sides_);
    sides_->clear();
    QJsonArray supported_sides{"one-sided", "two-sided-long-edge", "two-sided-short-edge"};
    if (printer) {
      supported_sides = {};
      for (const auto& value : description_.value("printers").toArray()) {
        const auto device = value.toObject();
        if (device.value("name").toString() == printer_->currentData().toString())
          supported_sides = device.value("sides").toArray();
      }
    }
    for (const auto& keyword : supported_sides) {
      const auto name = keyword.toString();
      sides_->addItem(name == "one-sided" ? "One-sided" : name == "two-sided-long-edge"
          ? "Two-sided · long edge" : "Two-sided · short edge", name);
    }
    sides_->setCurrentIndex(sides_->findData(previous_sides.isEmpty() ? "one-sided" : previous_sides));
    rebuild_stock();
    for (auto* widget : {static_cast<QWidget*>(printer_),
                         static_cast<QWidget*>(color_)}) form_->setRowVisible(widget, printer);
    if (!printer) color_->setCurrentIndex(0);
    submit_->setText(printer ? "Print" : "Save PDF");
  }
  void resize_preview() {
    const auto policy = zoom_->value() <= 100 ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded;
    preview_scroll_->setHorizontalScrollBarPolicy(policy);
    preview_scroll_->setVerticalScrollBarPolicy(policy);
    const auto size = preview_scroll_->viewport()->size() * (zoom_->value() / 100);
    sheet_->resize(size.expandedTo(QSize(320, 400)));
  }
  void poll() {
    const auto frame = controller_.preview_frame();
    if (frame && frame->job == prepared_id_ && !dirty_ &&
        frame->page == std::clamp(page_->currentIndex(), 0, frame->pages - 1)) {
      preview_page_ = frame->page;
      if (frame->image.cacheKey() != sheet_->artwork.cacheKey()) {
        sheet_->sheet = {{"page", frame->page}};
        sheet_->media = frame->media;
        sheet_->artwork = frame->image;
        sheet_->update();
      }
    }
    const auto next = controller_.request("describe");
    if (next == description_ && !ui_dirty_) return;
    description_ = next;
    ui_dirty_ = false;
    const bool busy = description_.value("busy").toBool();
    const auto printers = description_.value("printers").toArray();
    if (!busy && printers != printers_) {
      printers_ = printers;
      const auto previous = printer_->currentData().toString();
      printer_->clear();
      int selected = -1;
      for (const auto& value : printers) {
        const auto p = value.toObject();
        printer_->addItem(p.value("name").toString(), p.value("name").toString());
        if (p.value("name").toString() == previous || (previous.isEmpty() && p.value("default").toBool()))
          selected = printer_->count() - 1;
      }
      if (selected >= 0) printer_->setCurrentIndex(selected);
      else if (!previous.isEmpty()) {
        printer_->setCurrentIndex(-1);
        error_ = "The previous printer is unavailable. Choose a destination explicitly.";
      }
      rebuild_paper();
    }
    if (!busy && !restored_) {
      restored_ = true;
      if (restore_.isEmpty() && printers.isEmpty()) destination_->setCurrentIndex(1);
      if (!restore_.isEmpty()) {
        destination_->setCurrentIndex(restore_.value("destination").toString() == "pdf" ? 1 : 0);
        if (destination_->currentIndex() == 0)
          printer_->setCurrentIndex(printer_->findData(restore_.value("printer").toString()));
        rebuild_paper();
        paper_->setCurrentIndex(paper_->findData(restore_.value("media").toString()));
        tray_->setCurrentIndex(tray_->findData(restore_.value("media_source").toString("auto")));
        stock_->setCurrentIndex(stock_->findData(restore_.value("media_type").toString("auto")));
        orientation_->setCurrentIndex(restore_.value("landscape").toBool() ? 1 : 0);
        paper_width_->setValue(restore_.value("paper_width_mm").toDouble(210));
        paper_height_->setValue(restore_.value("paper_height_mm").toDouble(297));
        const QStringList modes{"shrink", "actual", "fit", "custom"};
        scaling_->setCurrentIndex(modes.indexOf(restore_.value("scaling").toString("shrink")));
        percent_->setValue(restore_.value("percent").toDouble(100));
        copies_->setValue(restore_.value("copies").toDouble(1));
        collate_->setCurrentIndex(restore_.value("collate").toBool(true) ? 0 : 1);
        order_->setCurrentIndex(restore_.value("reverse_order").toBool(false) ? 1 : 0);
        sides_->setCurrentIndex(sides_->findData(restore_.value("sides").toString("one-sided")));
        layout_mode_->setCurrentIndex(restore_.value("layout").toString() == "booklet" ? 1 :
            restore_.value("layout").toString() == "paired_cards" ? 2 : restore_.value("layout").toString() == "poster" ? 3 : 0);
        QStringList selected_tiles;
        for (const auto& tile : restore_.value("poster_tiles").toArray()) selected_tiles.append(tile.toVariant().toString());
        poster_tiles_->setText(selected_tiles.join(','));
        binding_->setCurrentIndex(restore_.value("binding").toString() == "right" ? 1 : 0);
        rotate_->setChecked(restore_.value("auto_rotate").toBool(true));
        color_->setCurrentIndex(restore_.value("grayscale").toBool() ? 1 : 0);
        zoom_->setValue(restore_.value("preview_zoom").toDouble(100));
        trim_marks_->setChecked(restore_.value("trim_marks").toBool());
        for (auto it = layout_fields_.begin(); it != layout_fields_.end(); ++it)
          if (restore_.contains(it.key())) it.value()->setValue(restore_.value(it.key()).toDouble());
      }
    }
    if (!busy && paper_->count() == 0 && destination_->currentIndex() == 1) rebuild_paper();
    // Edits queue a fresh capture while the current worker finishes. Keep
    // settings interactive; dirty_ prevents submitting the previous result.
    prepare_->setEnabled(!busy && paper_->count() > 0);
    presets_->setEnabled(!busy);
    job_ = description_.value("job").toObject();
    // Another API/client can prepare a different destination on this shared
    // service. Never let the old button label submit that replacement capture.
    if (job_.value("id").toString() != prepared_id_) dirty_ = true;
    const auto state = job_.value("status").toString();
    submit_->setEnabled(!busy && !dirty_ && state == "ready" && !job_.value("stale").toBool());
    test_sheet_->setEnabled(!busy && !dirty_ && state == "ready" && !job_.value("stale").toBool());
    if (!busy && !job_.value("test_of").toString().isEmpty())
      submit_->setText(destination_->currentIndex() == 0 ? "Print test sheet" : "Save test PDF");
    else submit_->setText(destination_->currentIndex() == 0 ? "Print" : "Save PDF");
    cancel_job_->setEnabled(busy || state == "ready" || state == "submitted");
    open_->setEnabled(state == "saved");
    report_->setEnabled(!busy && !job_.isEmpty());
    reprint_->setEnabled(!busy && !dirty_ && job_.value("exact_reprint_available").toBool());
    page_->setEnabled(!busy && state == "ready");
    QString summary;
    if (destination_->currentIndex() == 0) summary = description_.value("diagnostic").toString();
    if (busy) summary = "Preparing…";
    else if (!job_.isEmpty()) summary = job_.value("diagnostic").toString();
    if (!busy && !job_.isEmpty()) {
      const auto sheets = job_.value("sheets").toArray();
      if (page_->count() != sheets.size()) {
        const QSignalBlocker block(page_);
        const int previous = page_->currentIndex();
        page_->clear();
        for (int i = 0; i < sheets.size(); ++i) page_->addItem(QStringLiteral("Sheet %1").arg(i + 1));
        if (!sheets.isEmpty()) page_->setCurrentIndex(std::clamp(previous, 0, static_cast<int>(sheets.size()) - 1));
      }
      for (int i = 0; i < sheets.size(); ++i) {
        const auto side = sheets[i].toObject();
        auto label = QStringLiteral("Sheet %1").arg(side.value("physical_sheet").toInt(i + 1));
        if (job_.value("sides").toString() != "one-sided")
          label += side.value("face").toString() == "back" ? " · back" : " · front";
        if (side.value("blank").toBool()) label += " · blank";
        page_->setItemText(i, label);
      }
      const int index = page_->currentIndex();
      if (index >= 0 && index < sheets.size()) {
        scale_->setText(QStringLiteral("%1 items · %2 sides × %3 copies = %4 sheets")
            .arg(job_.value("item_count").toInt()).arg(sheets.size())
            .arg(job_.value("copies").toInt()).arg(job_.value("physical_sheets").toInt()));
        QStringList output_scales;
        for (const auto& value : sheets[index].toObject().value("items").toArray()) {
          const auto item = value.toObject();
          if (!item.value("blank").toBool())
            output_scales.append(QStringLiteral("%1%").arg(item.value("scale").toDouble() * 100, 0, 'f', 2));
        }
        output_scales.removeDuplicates();
        scale_->setText(scale_->text() + "\nOutput scale: " +
            (output_scales.isEmpty() ? QStringLiteral("blank side") : output_scales.join(", ")));
        if (job_.value("settings").toObject().value("layout") == "booklet") {
          QStringList pages;
          const auto items = sheets[index].toObject().value("items").toArray();
          for (const auto& value : items) {
            const auto item = value.toObject();
            pages.append(item.value("blank").toBool() ? "Blank" :
                QStringLiteral("Page %1 (%2 mm creep)").arg(item.value("source_page").toInt())
                    .arg(item.value("creep_offset_pt").toDouble() * 25.4 / 72, 0, 'f', 2));
          }
          scale_->setText(scale_->text() + QStringLiteral("\nSignature %1 · %2 · %3 added blank pages")
              .arg(items.isEmpty() ? 1 : items[0].toObject().value("signature").toInt())
              .arg(pages.join(" | ")).arg(job_.value("added_blank_pages").toInt()));
        }
        if (state == "ready" && !dirty_ && preview_page_ != index) {
          preview_page_ = index;
          invoke("preview", {{"page", index}});
        }
      }
      if (job_.value("stale").toBool()) summary = "Artwork changed. Refresh the preview.";
    }
    if (!error_.isEmpty()) summary += "\n" + error_;
    summary_->setText(summary.simplified());
    summary_->setToolTip(summary.trimmed());
  }
  PrintController& controller_;
  QTimer timer_, preview_delay_;
  QWidget* settings_{};
  QFormLayout* form_{};
  QComboBox *destination_{}, *printer_{}, *paper_{}, *scaling_{}, *color_{}, *page_{};
  QComboBox *collate_{}, *order_{}, *layout_mode_{}, *binding_{};
  QComboBox* sides_{};
  QComboBox* orientation_{};
  QComboBox *tray_{}, *stock_{};
  QLineEdit* poster_tiles_{};
  ScrubbableDoubleSpinBox *paper_width_{}, *paper_height_{};
  ScrubbableDoubleSpinBox *copies_{}, *percent_{}, *zoom_{}, *quantity_{};
  QMap<QString, ScrubbableDoubleSpinBox*> layout_fields_;
  QCheckBox *rotate_{}, *trim_marks_{};
  QListWidget* artboards_{};
  SheetPreview* sheet_{};
  QScrollArea* preview_scroll_{};
  QLabel *summary_{}, *scale_{};
  QPushButton *prepare_{}, *submit_{}, *cancel_job_{}, *open_{}, *report_{}, *reprint_{}, *test_sheet_{};
  QPushButton* presets_{};
  QJsonObject description_, job_, restore_;
  QJsonArray printers_;
  QString error_, prepared_id_;
  bool dirty_{true};
  bool ui_dirty_{true};
  bool restored_{};
  int preview_page_{-1};
};
}

void show_print_window(vecto::core::EditorServices& editor, QWidget& owner) {
  for (auto* child : owner.children()) {
    if (auto* window = dynamic_cast<PrintWindow*>(child)) {
      window->show();
      window->raise();
      window->activateWindow();
      return;
    }
  }
  auto* window = new PrintWindow(editor, print_controller(editor, owner), owner);
  window->setAttribute(Qt::WA_DeleteOnClose);
  window->show();
}
}  // namespace vecto_desktop
