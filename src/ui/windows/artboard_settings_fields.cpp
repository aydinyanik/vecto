#include "artboard_settings_fields.hpp"
#include "file_browser_dialog.hpp"
#include "vecto/color/icc.hpp"

#include "product_dialog.hpp"
#include <QtWidgets/QGroupBox>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace vecto::ui::windows {
namespace {
// Output-profile combo data beyond the built-in ColorProfile values.
constexpr int kCurrentCustomProfile = -1, kChooseCustomProfile = -2;
}  // namespace

// Reads a chosen ICC file into a document resource (bytes, never the path). Only
// the header and tags are inspected here; transforms compile on export workers.
core::IccProfileRef output_icc_resource(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file) throw std::runtime_error("The ICC profile could not be opened.");
  const auto size = static_cast<std::streamoff>(file.tellg());
  if (size <= 0 || size > static_cast<std::streamoff>(color::icc::kMaxProfileBytes))
    throw std::runtime_error("The ICC profile is empty or larger than 4 MiB.");
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
  file.seekg(0);
  file.read(reinterpret_cast<char*>(bytes.data()), size);
  if (!file) throw std::runtime_error("The ICC profile could not be read.");
  const auto info = color::icc::inspect(bytes);
  // ICC-005: a CMYK destination selects CMYK TIFF delivery of the RGB composition.
  if (!info.rgb_destination && !info.cmyk_destination)
    throw std::runtime_error(info.unsupported_reason.empty()
        ? "This profile cannot be an output destination (supported: RGB display, output or color-space "
          "profiles, and CMYK output profiles with a B2A table)."
        : info.unsupported_reason);
  auto resource = std::make_shared<core::IccProfileResource>();
  resource->sha256 = info.sha256;
  resource->description = info.description;
  resource->bytes = std::move(bytes);
  return {std::move(resource)};
}
namespace {
// A stored resource that no longer loads (corrupt digest, unsupported class) stays
// visible as unresolved; export then fails with the same reason.
QString custom_profile_status(const core::IccProfileResource& resource) {
  if (resource.bytes.empty()) return QStringLiteral("the document has no ICC resource for this profile");
  try {
    const auto info = color::icc::inspect(resource.bytes);
    if (info.sha256 != resource.sha256) return QStringLiteral("content digest mismatch");
    if (!info.rgb_destination && !info.cmyk_destination)
      return info.unsupported_reason.empty() ? QStringLiteral("not an output destination profile")
                                             : QString::fromStdString(info.unsupported_reason);
    return {};
  } catch (const std::exception& error) { return QString::fromUtf8(error.what()); }
}
}  // namespace

ArtboardSettingsFields::ArtboardSettingsFields(std::function<void(const core::ArtboardIntent&)> changed,
                      bool margins, QWidget* parent,
                      Presentation presentation)
  : QWidget(parent), changed_(std::move(changed)), presentation_(presentation) {
  setObjectName(QStringLiteral("artboardSettingsFields"));
  setStyleSheet(QStringLiteral(
      "QToolButton[artboardOrientation='true'],QToolButton#artboardAspectLock{"
      "min-width:0;min-height:0;padding:0;border:1px solid #3A3A3A;border-radius:5px;}"
      "QToolButton[artboardOrientation='true']:checked,QToolButton#artboardAspectLock:checked{"
      "background:#3B3027;}"
      "QToolButton#artboardPrintDetails{background:transparent;border:0;padding:4px 0;text-align:left;}"));
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(presentation == Presentation::inspector ? 5 : 6);
  layout_->setAlignment(Qt::AlignTop);
  dimensions_rows_ = layout_;
  auto* print_rows = layout_;
  auto* margin_rows = layout_;
  if (presentation == Presentation::render_settings) {
    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(14);
    grid->setColumnStretch(0, 1); grid->setColumnStretch(1, 1);
    layout_->addLayout(grid);
    const auto group = [&](const QString& title, int row, int column) {
      auto* box = new QGroupBox(title, this);
      box->setProperty("renderSettingsGroup", true);
      auto* fields = new QVBoxLayout(box);
      fields->setContentsMargins(16, 38, 16, 16);
      fields->setSpacing(12); fields->setAlignment(Qt::AlignTop);
      grid->addWidget(box, row, column);
      return fields;
    };
    dimensions_rows_ = group(QStringLiteral("DIMENSIONS"), 0, 0);
    print_rows = group(QStringLiteral("PRINT"), 0, 1);
    background_rows_ = group(QStringLiteral("BACKGROUND"), 1, 0);
    if (margins) margin_rows = group(QStringLiteral("MARGINS"), 1, 1);
  }

  auto* dimensions_row = new QWidget(this);
  auto* dimensions_layout = new QHBoxLayout(dimensions_row);
  dimensions_layout->setContentsMargins(0, 0, 0, 0);
  dimensions_layout->setSpacing(6);
  width_ = number("artboardWidth", "Width", .01, 1000000, 1920);
  height_ = number("artboardHeight", "Height", .01, 1000000, 1080);
  dimensions_layout->addWidget(width_, 1);
  dimensions_layout->addWidget(height_, 1);
  if (presentation == Presentation::inspector) {
    auto* checkbox = new QCheckBox(QStringLiteral("Lock aspect ratio"), this);
    checkbox->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    lock_ = checkbox;
    dimensions_layout->addWidget(checkbox, 0, Qt::AlignVCenter);
  } else {
    auto* button = new QToolButton(this);
    button->setCheckable(true);
    set_icon_button(button, u"link", QStringLiteral("Lock aspect ratio"), {20, 20});
    button->setProperty("iconButton", false);
    button->setFixedSize(38, 34);
    lock_ = button;
  }
  lock_->setObjectName(QStringLiteral("artboardAspectLock"));
  lock_->setAccessibleName(QStringLiteral("Lock aspect ratio"));
  lock_->setToolTip(QStringLiteral("Lock aspect ratio"));
  dimensions_rows_->addWidget(dimensions_row);

  auto* unit_row = new QWidget(this);
  auto* unit_layout = new QHBoxLayout(unit_row);
  unit_layout->setContentsMargins(0, 0, 0, 0);
  unit_layout->setSpacing(6);
  if (presentation != Presentation::inspector)
    unit_layout->addWidget(row_label(QStringLiteral("Units")));
  unit_ = new QComboBox(this);
  unit_->setObjectName(QStringLiteral("artboardUnit"));
  unit_->setAccessibleName(QStringLiteral("Document length unit"));
  unit_->addItems({"Pixels (px)", "Millimeters (mm)", "Centimeters (cm)", "Inches (in)"});
  bind_combo_default(unit_, 0);
  unit_layout->addWidget(unit_, 1);
  dimensions_rows_->addWidget(unit_row);

  // An independent, fixed-width pair: grid column stretching cannot pull these apart.
  auto* orientations = new QWidget(this);
  orientations->setObjectName(QStringLiteral("artboardOrientationPair"));
  auto* pair = new QHBoxLayout(orientations);
  pair->setContentsMargins(0, 0, 0, 0);
  pair->setSpacing(4);
  pair->setSizeConstraint(QLayout::SetFixedSize);
  portrait_ = orientation(false);
  landscape_ = orientation(true);
  auto* orientation_group = new QButtonGroup(this);
  for (auto* button : {portrait_, landscape_}) {
    orientation_group->addButton(button);
    pair->addWidget(button);
  }
  if (presentation == Presentation::inspector) {
    unit_layout->addWidget(orientations);
  } else {
    auto* orientation_row = new QHBoxLayout;
    orientation_row->setSpacing(6);
    orientation_row->addWidget(row_label(QStringLiteral("Orientation")));
    orientation_row->addWidget(orientations);
    orientation_row->addStretch();
    orientation_row->addWidget(lock_);
    dimensions_rows_->addLayout(orientation_row);
  }
  if (presentation == Presentation::inspector) {
    after_dimensions_rows_ = new QVBoxLayout;
    after_dimensions_rows_->setContentsMargins(0, 0, 0, 0);
    after_dimensions_rows_->setSpacing(layout_->spacing());
    layout_->addLayout(after_dimensions_rows_);
  }

  if (presentation != Presentation::render_settings) {
    QLabel* print = presentation == Presentation::inspector
        ? new AttributeGroupTitle(QStringLiteral("Print settings"), this)
        : new QLabel(QStringLiteral("Print settings"), this);
    print->setObjectName(QStringLiteral("sectionTitle"));
    print_rows->addSpacing(6);
    print_rows->addWidget(print);
  }
  ppi_ = number("artboardResolution", "Resolution (ppi)", 1, 2400, 96);
  ppi_->setDecimals(1);
  print_rows->addWidget(ppi_);
  auto* bleed_box = new QWidget(this);
  auto* bleed_layout = new QGridLayout(bleed_box);
  bleed_layout->setContentsMargins(0, 0, 0, 0);
  add_edges(bleed_layout, 0, "Bleed", bleed_, bleed_link_);
  print_rows->addWidget(bleed_box);

  // Keep color controls together so the host can place them on a separate tab.
  color_section_ = new QWidget(this);
  color_rows_ = new QVBoxLayout(color_section_);
  color_rows_->setContentsMargins(0, 0, 0, 0);
  color_rows_->setSpacing(layout_->spacing());
  if (presentation == Presentation::preset_dialog) {
    auto* color = new QLabel(QStringLiteral("Color"), this);
    color->setObjectName(QStringLiteral("sectionTitle"));
    layout_->addSpacing(6);
    layout_->addWidget(color);
    layout_->addWidget(color_section_);
  }
  output_profile_ = new QComboBox(this);
  output_profile_->setObjectName(QStringLiteral("artboardOutputProfile"));
  output_profile_->setAccessibleName(QStringLiteral("Artboard output color profile"));
  output_profile_->setToolTip(QStringLiteral(
      "Profile embedded in this artboard's PNG, JPEG and TIFF exports. Colors outside it are clipped "
      "only in the exported file. EXR stays linear sRGB. A custom RGB ICC profile is stored in the "
      "document, not linked by path."));
  output_profile_->addItem(QStringLiteral("Same as document"));
  for (const auto profile : core::kColorProfiles) {
    const auto label = core::color_profile_label(profile);
    output_profile_->addItem(QString::fromLatin1(label.data(), static_cast<qsizetype>(label.size())),
                             static_cast<int>(profile));
  }
  output_profile_->addItem(QStringLiteral("Custom ICC profile…"), kChooseCustomProfile);
  bind_combo_default(output_profile_, 0);
  addColorRow(QStringLiteral("Output"), output_profile_);
  connect(output_profile_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (refreshing_) return;
    const int data = index <= 0 ? 0 : output_profile_->itemData(index).toInt();
    if (index > 0 && data == kCurrentCustomProfile) return;
    if (index > 0 && data == kChooseCustomProfile) { choose_custom_profile(); return; }
    draft_.settings.output_icc = {};
    draft_.settings.output_profile = index <= 0 ? std::nullopt
        : std::optional{static_cast<core::ColorProfile>(data)};
    publish();
  });

  if (margins) {
    auto* box = new QWidget(this);
    auto* inner = new QGridLayout(box);
    inner->setContentsMargins(0, 0, 0, 0);
    add_edges(inner, 0, "Margins", margins_, margin_link_);
    if (presentation == Presentation::render_settings) {
      margin_rows->addWidget(box);
    } else {
      auto* details = new QToolButton(this);
      details->setObjectName(QStringLiteral("artboardPrintDetails"));
      details->setText(QStringLiteral("Margins"));
      details->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
      details->setIcon(ui_icon(u"chevron-right", {18, 18}, "#B8BAB4", devicePixelRatioF()));
      details->setCheckable(true);
      layout_->addWidget(details, 0, Qt::AlignLeft);
      box->hide();
      layout_->addWidget(box);
      connect(details, &QToolButton::toggled, this, [box, details](bool open) {
        box->setVisible(open);
        details->setIcon(ui_icon(open ? u"chevron-down" : u"chevron-right", {18, 18},
                                 "#B8BAB4", details->devicePixelRatioF()));
      });
    }
  }
  connect(width_, &QDoubleSpinBox::editingFinished, this, [this] { dimensions(true); });
  connect(height_, &QDoubleSpinBox::editingFinished, this, [this] { dimensions(false); });
  connect(ppi_, &QDoubleSpinBox::editingFinished, this, [this] {
    draft_.settings.resolution_ppi = ppi_->value(); publish();
  });
  connect(unit_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (refreshing_) return;
    draft_.settings.unit = static_cast<core::LengthUnit>(index); publish();
  });
}

ArtboardSettingsFields::~ArtboardSettingsFields() {
  for (auto* field : findChildren<QDoubleSpinBox*>()) disconnect(field, nullptr, this, nullptr);
}

void ArtboardSettingsFields::addColorRow(const QString& label, QWidget* control) {
  auto* row = new QHBoxLayout;
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(6);
  row->addWidget(row_label(label));
  row->addWidget(control, 1);
  color_rows_->insertLayout(output_profile_ && color_rows_->count() ? color_rows_->count() - 1 : color_rows_->count(), row);
}

void ArtboardSettingsFields::addAfterDimensions(QWidget* widget) {
  (after_dimensions_rows_ ? after_dimensions_rows_ : layout_)->addWidget(widget);
}

void ArtboardSettingsFields::addSizePreset(QWidget* control) {
  auto* row = new QHBoxLayout;
  row->setSpacing(6);
  row->addWidget(row_label(QStringLiteral("Preset")));
  row->addWidget(control, 1);
  dimensions_rows_->insertLayout(0, row);
}

void ArtboardSettingsFields::addBackgroundRow(const QString& label, QWidget* control) {
  auto* row = new QHBoxLayout;
  row->setSpacing(6);
  row->addWidget(row_label(label));
  row->addWidget(control, 1);
  background_rows_->addLayout(row);
}

void ArtboardSettingsFields::setUnitOptions(QWidget* options) {
  layout_->insertWidget(presentation_ == Presentation::preset_dialog ? 3 : 2, options);
}

void ArtboardSettingsFields::refresh(const core::ArtboardIntent& board) {
  draft_ = board;
  refreshing_ = true;
  const QSignalBlocker block(unit_), output(output_profile_);
  unit_->setCurrentIndex(static_cast<int>(board.settings.unit));
  refresh_custom_profile(board.settings.output_icc);
  output_profile_->setCurrentIndex(board.settings.output_icc ? output_profile_->findData(kCurrentCustomProfile)
      : board.settings.output_profile
      ? output_profile_->findData(static_cast<int>(*board.settings.output_profile)) : 0);
  const auto set = [&](ScrubbableDoubleSpinBox* field, double value, bool length = true) {
    if (!field) return;
    const QSignalBlocker blocker(field);
    if (length) field->setLengthUnit(board.settings.unit);
    field->setValue(value);
  };
  set(width_, board.width); set(height_, board.height); set(ppi_, board.settings.resolution_ppi, false);
  portrait_->setChecked(board.height >= board.width);
  landscape_->setChecked(board.width > board.height);
  const auto edges = [&](const auto& fields, core::PageEdges edge, QCheckBox* link) {
    const double values[]{edge.top, edge.right, edge.bottom, edge.left};
    for (std::size_t i = 0; i < 4; ++i) set(fields[i], values[i]);
    if (link && (edge.top != edge.right || edge.top != edge.bottom || edge.top != edge.left))
      link->setChecked(false);
  };
  edges(bleed_, board.settings.bleed, bleed_link_);
  edges(margins_, board.settings.margins, margin_link_);
  refreshing_ = false;
}

QLabel* ArtboardSettingsFields::row_label(const QString& text) {
  auto* label = new QLabel(text, this);
  label->setFixedWidth(76);
  return label;
}

ScrubbableDoubleSpinBox* ArtboardSettingsFields::number(const char* id, const char* label, double low, double high, double initial) {
  auto* field = new ScrubbableDoubleSpinBox(this);
  field->setObjectName(QString::fromLatin1(id));
  field->setFieldLabel(QString::fromLatin1(label));
  field->setAccessibleName(QString::fromLatin1(label));
  field->setRange(low, high); field->setDecimals(3); field->setSingleStep(1);
  field->setDefaultValue(initial);
  field->setEditingCanceledCallback([this] { refresh(draft_); });
  return field;
}

QToolButton* ArtboardSettingsFields::orientation(bool landscape) {
  auto* button = new QToolButton(this);
  const auto label = landscape ? QStringLiteral("Landscape") : QStringLiteral("Portrait");
  button->setObjectName(landscape ? QStringLiteral("artboardLandscape") : QStringLiteral("artboardPortrait"));
  button->setCheckable(true);
  set_icon_button(button, landscape ? u"rectangle-horizontal" : u"rectangle-vertical", label, {20, 20});
  button->setProperty("iconButton", false);
  button->setProperty("artboardOrientation", true);
  button->setFixedSize(38, 34);
  connect(button, &QToolButton::clicked, this, [this, landscape] {
    if ((draft_.width > draft_.height) != landscape) {
      std::swap(draft_.width, draft_.height); publish();
    }
  });
  return button;
}

void ArtboardSettingsFields::add_edges(QGridLayout* layout, int row, const char* name,
               std::array<ScrubbableDoubleSpinBox*, 4>& fields, QCheckBox*& link) {
  layout->setHorizontalSpacing(6); layout->setVerticalSpacing(5);
  layout->setColumnStretch(0, 1); layout->setColumnStretch(1, 1);
  const bool render = presentation_ == Presentation::render_settings;
  const bool margins = QString::fromLatin1(name) == QStringLiteral("Margins");
  if (!render || !margins) {
    QLabel* title = presentation_ == Presentation::inspector
        ? new AttributeGroupTitle(QString::fromLatin1(name), this)
        : new QLabel(QString::fromLatin1(name), this);
    layout->addWidget(title, row, 0);
  }
  link = new QCheckBox(QStringLiteral("Linked"), this);
  link->setChecked(true);
  link->setAccessibleName(QString::fromLatin1(name) + QStringLiteral(" linked sides"));
  layout->addWidget(link, row, render && margins ? 0 : 1, render ? Qt::AlignLeft : Qt::AlignRight);
  const std::array<const char*, 4> sides{"Top", "Right", "Bottom", "Left"};
  for (std::size_t i = 0; i < 4; ++i) {
    const auto id = QStringLiteral("artboard%1%2").arg(QString::fromLatin1(name), QString::fromLatin1(sides[i]));
    fields[i] = number(id.toLatin1().constData(), sides[i], 0, 1000000, 0);
    constexpr std::array<int, 4> render_positions{0, 3, 1, 2};
    const int position = render ? render_positions[i] : static_cast<int>(i);
    layout->addWidget(fields[i], row + 1 + position / 2, position % 2);
    const bool bleed = QString::fromLatin1(name) == QStringLiteral("Bleed");
    auto* field = fields[i];
    connect(field, &QDoubleSpinBox::editingFinished, this, [this, field, link, i, bleed] {
      auto& edge = bleed ? draft_.settings.bleed : draft_.settings.margins;
      if (link->isChecked()) edge = {field->value(), field->value(), field->value(), field->value()};
      else {
        double* values[]{&edge.top, &edge.right, &edge.bottom, &edge.left};
        *values[i] = field->value();
      }
      publish();
    });
  }
  if (presentation_ == Presentation::preset_dialog && QString::fromLatin1(name) == QStringLiteral("Bleed")) {
    const auto arrange = [layout, row, fields](bool linked) {
      fields[0]->setFieldLabel(linked ? QStringLiteral("All sides") : QStringLiteral("Top"));
      fields[0]->setAccessibleName(linked ? QStringLiteral("Bleed, all sides") : QStringLiteral("Bleed top"));
      layout->removeWidget(fields[0]);
      layout->addWidget(fields[0], row + 1, 0, 1, linked ? 2 : 1);
      for (std::size_t i = 1; i < fields.size(); ++i) fields[i]->setVisible(!linked);
    };
    connect(link, &QCheckBox::toggled, this, arrange);
    arrange(link->isChecked());
  }
}

void ArtboardSettingsFields::dimensions(bool width) {
  if (refreshing_) return;
  // Return and the focus change that follows both finish editing; publish each entry once.
  if (width ? width_->value() == draft_.width : height_->value() == draft_.height) return;
  const double ratio = draft_.width / draft_.height;
  if (width) { draft_.width = width_->value(); if (lock_->isChecked()) draft_.height = draft_.width / ratio; }
  else { draft_.height = height_->value(); if (lock_->isChecked()) draft_.width = draft_.height * ratio; }
  publish();
}

void ArtboardSettingsFields::refresh_custom_profile(const core::IccProfileRef& icc) {
  const int existing = output_profile_->findData(kCurrentCustomProfile);
  if (!icc) {
    if (existing >= 0) output_profile_->removeItem(existing);
    custom_profile_sha256_.clear();
    return;
  }
  if (existing >= 0 && custom_profile_sha256_ == icc->sha256) return;
  const auto status = custom_profile_status(*icc.resource);
  const auto name = QString::fromStdString(icc->description.empty() ? "sha256 " + icc->sha256.substr(0, 12)
                                                                     : icc->description);
  const bool cmyk = core::OutputColorProfile(icc).cmyk();
  const auto text = !status.isEmpty() ? QStringLiteral("Unresolved ICC: ") + name :
      (cmyk ? QStringLiteral("CMYK ICC: ") : QStringLiteral("ICC: ")) + name;
  const auto tip = QStringLiteral("Embedded document ICC resource (sha256 %1)").arg(QString::fromStdString(icc->sha256.substr(0, 12))) +
      (cmyk ? QStringLiteral("\nCMYK TIFF only: export converts the RGB composition (no native CMYK or spot separations).") : QString()) +
      (status.isEmpty() ? QString() : QStringLiteral("\nUnresolved: ") + status + QStringLiteral(". Choose another profile."));
  if (existing >= 0) {
    output_profile_->setItemText(existing, text);
    output_profile_->setItemData(existing, tip, Qt::ToolTipRole);
  } else {
    output_profile_->insertItem(output_profile_->findData(kChooseCustomProfile), text, kCurrentCustomProfile);
    output_profile_->setItemData(output_profile_->findData(kCurrentCustomProfile), tip, Qt::ToolTipRole);
  }
  custom_profile_sha256_ = icc->sha256;
}

void ArtboardSettingsFields::choose_custom_profile() {
  FileBrowserRequest request;
  request.title = QStringLiteral("Choose Output ICC Profile");
  request.filters = QStringLiteral("ICC profiles (*.icc *.icm)");
  const auto path = run_file_browser(this, request);
  core::IccProfileRef chosen;
  if (!path.isEmpty()) {
    try { chosen = output_icc_resource(std::filesystem::path(path.toStdU16String())); }
    catch (const std::exception& error) {
      show_message(this, DialogTone::warning, QStringLiteral("Unsupported ICC profile"), QString::fromUtf8(error.what()));
    }
  }
  if (!chosen) { refresh(draft_); return; }  // Restore the previous selection.
  draft_.settings.output_profile.reset();
  draft_.settings.output_icc = std::move(chosen);
  publish();
}

void ArtboardSettingsFields::publish() { if (refreshing_) return; refresh(draft_); if (changed_) changed_(draft_); }

}  // namespace vecto::ui::windows
