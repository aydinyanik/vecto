#include "font_manager_window.hpp"

#include "ui_theme.hpp"
#include "window_header.hpp"
#include "vecto/text/text_bridge.h"

#include <QtCore/QSignalBlocker>
#include <QtCore/QThreadPool>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtGui/QCloseEvent>
#include <QtGui/QDesktopServices>
#include <QtGui/QFontDatabase>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include "product_dialog.hpp"
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QMenu>
#include "product_dialog.hpp"
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QSlider>
#include <QtWidgets/QSplitter>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <ranges>

namespace vecto::ui::windows {
namespace {

QLabel* section_title(QString number, QString title, QWidget* parent) {
  auto* label = new QLabel(QStringLiteral("%1     %2").arg(number, title.toUpper()), parent);
  label->setObjectName(QStringLiteral("fmSectionTitle"));
  return label;
}

QComboBox* filter_combo(QString accessible, QWidget* parent) {
  auto* value = new QComboBox(parent);
  value->setAccessibleName(std::move(accessible));
  value->setMinimumHeight(32);
  return value;
}

QString family_style(application::FontStyle style) {
  return style == application::FontStyle::italic ? QStringLiteral("italic")
                                                  : QStringLiteral("normal");
}

QString manager_style() {
  return QStringLiteral(R"(
    QWidget#fontManagerWindow{background:#171816;color:#efede5;font-family:'Segoe UI';font-size:10px;}
    QLabel,QCheckBox{background:transparent;color:#bfc0ba;}
    QCheckBox:disabled{color:#65675f;}
    #fmHeader{background:#191a18;border-bottom:1px solid #3b3c38;}
    #fmBrandMark{background:#f3a65a;color:#1b1a17;border-radius:10px;font-family:Georgia;font-style:italic;font-weight:800;font-size:16px;}
    #fmBrandTitle{font-size:14px;font-weight:700;color:#efede5;} #fmBrandSubtitle{font-size:8px;font-weight:700;color:#91938c;}
    #fmProviderLine{color:#81837c;font-size:9px;} #fmWarningBar{background:#30251a;border-bottom:1px solid #61472d;} #fmWarningText{color:#d8b787;}
    #fmFilters{background:#1b1c19;border-right:1px solid #30312e;} #fmLibrary{background:#1e1f1c;border-right:1px solid #3b3c38;} #fmDetail{background:#191a18;}
    #fmSectionTitle{color:#d8d7d1;font-size:9px;font-weight:750;letter-spacing:1px;} #fmSectionTitle::first-letter{color:#f3a65a;}
    QLineEdit,QComboBox{background:#151614;color:#d9d8d2;border:1px solid #3b3c38;border-radius:6px;selection-background-color:#6a4931;}
    QLineEdit{padding:5px 8px;}
    QLineEdit:focus,QComboBox:focus,QPushButton:focus,QToolButton:focus,QListWidget:focus{background:#343631;outline:0;}
    QPushButton,QToolButton{background:#20211e;color:#bfc0ba;border:1px solid #3b3c38;border-radius:6px;padding:6px 10px;font-weight:650;}
    QPushButton:hover,QToolButton:hover{background:#292a26;border-color:#8e6541;color:#efede5;} QPushButton:disabled,QToolButton:disabled{color:#5f615b;}
    #fmPrimary{background:#f3a65a;color:#1b1a17;border-color:#f3a65a;font-weight:760;} #fmPrimary:hover{background:#ffc17d;}
    #fmFamilyList{background:#1e1f1c;border:0;outline:0;} #fmFamilyList::item{min-height:64px;border-bottom:1px solid #2b2c29;padding:6px 10px;color:#aeb0aa;}
    #fmFamilyList::item:hover{background:#242521;} #fmFamilyList::item:selected{background:#352b22;color:#efede5;border-left:2px solid #f3a65a;}
    #fmFamilyName{font-family:Georgia;font-size:38px;color:#efede5;} #fmFamilyProvider{color:#858780;font-size:8px;font-weight:700;}
    #fmStamps{color:#9ccbb8;font-size:8px;} #fmSpecimen{background:#23241f;color:#eeeae1;border:1px solid #3b3c38;border-radius:2px 10px 2px 10px;padding:22px;}
    #fmMetadata{color:#aaa9a2;line-height:1.5;} #fmActions{background:#1d1e1b;border-top:1px solid #69492f;} #fmActionTitle{font-weight:700;color:#d7d6cf;} #fmActionMessage{color:#83857e;}
    QSplitter::handle{background:transparent;border:0;}
    QToolButton#fmPrimary{padding-right:38px;} QToolButton#fmPrimary::menu-button{subcontrol-origin:border;subcontrol-position:top right;width:34px;border:0;border-left:1px solid #b9783f;border-radius:0 6px 6px 0;}
    QToolButton#fmPrimary::menu-arrow{width:12px;height:8px;}
    QDialog#fmDialog{background:#171816;color:#efede5;font-family:'Segoe UI';font-size:10px;}
    QDialog#fmDialog QListWidget{background:#1e1f1c;color:#d0d0ca;border:1px solid #3b3c38;border-radius:6px;outline:0;}
    QDialog#fmDialog QListWidget::item{padding:7px;border-bottom:1px solid #2b2c29;} QDialog#fmDialog QListWidget::item:selected{background:#352b22;color:#efede5;}
    QLabel#fmExternalLink{color:#f3a65a;}
    QScrollArea{border:0;background:#191a18;} QScrollArea>QWidget>QWidget{background:#191a18;} QSlider::groove:horizontal{height:4px;background:#3b3c38;} QSlider::handle:horizontal{width:13px;margin:-5px 0;background:#f3a65a;border-radius:6px;}
    QMenu{background:#242521;color:#d0d0ca;border:1px solid #484a45;padding:4px;} QMenu::item{padding:6px 18px;} QMenu::item:selected{background:#3b3027;}
  )") + standard_scrollbar_theme();
}

}  // namespace

FontManagerWindow::FontManagerWindow(FontManagerEditorBridge bridge,
                                     QWidget* associated_editor)
    : bridge_(std::move(bridge)), associated_editor_(associated_editor),
      service_(std::make_shared<FontManagerService>()) {
  setObjectName(QStringLiteral("fontManagerWindow"));
  setAttribute(Qt::WA_DeleteOnClose, true);
  setWindowFlags(Qt::Window | Qt::WindowMinMaxButtonsHint);
  setWindowTitle(QStringLiteral("Font Manager — Vecto"));
  setMinimumSize(720, 560); resize(1380, 860);
  setStyleSheet(manager_style());
  build_ui();
  QTimer::singleShot(0, this, [this] { load_catalog(false); });
}

FontManagerWindow::~FontManagerWindow() {
  cancel_background_tasks();
  if (bridge_.stop_preview) bridge_.stop_preview();
  if (preview_font_id_ >= 0) QFontDatabase::removeApplicationFont(preview_font_id_);
  if (preview_text_font_id_ != 0) vecto_text_unregister_font(preview_text_font_id_);
  if (preview_font_environment_published_ && bridge_.installed_fonts_changed)
    bridge_.installed_fonts_changed();
}

void FontManagerWindow::retarget(FontManagerEditorBridge bridge, QWidget* associated_editor) {
  if (bridge_.stop_preview) bridge_.stop_preview();
  bridge_ = std::move(bridge); associated_editor_ = associated_editor;
  if (preview_selected_->isChecked()) update_selected_editor_preview();
}

void FontManagerWindow::build_ui() {
  auto* root = new QVBoxLayout(this); root->setContentsMargins(0, 0, 0, 0); root->setSpacing(0);
  // The brand row is the frameless title bar, like Render Settings.
  header_ = new WindowHeader(this); header_->setObjectName(QStringLiteral("fmHeader")); header_->setFixedHeight(68);
  auto* header_layout = new QHBoxLayout(header_); header_layout->setContentsMargins(18, 10, WindowHeader::controls_width + 8, 10); header_layout->setSpacing(8);
  auto* mark = new QLabel(QStringLiteral("Vf"), header_); mark->setObjectName(QStringLiteral("fmBrandMark")); mark->setAlignment(Qt::AlignCenter); mark->setFixedSize(38, 38);
  auto* brand = new QWidget(header_); auto* brand_layout = new QVBoxLayout(brand); brand_layout->setContentsMargins(3, 0, 18, 0); brand_layout->setSpacing(0);
  auto* title = new QLabel(QStringLiteral("Font Manager"), brand); title->setObjectName(QStringLiteral("fmBrandTitle"));
  auto* subtitle = new QLabel(QStringLiteral("VECTO TYPE LIBRARY"), brand); subtitle->setObjectName(QStringLiteral("fmBrandSubtitle"));
  brand_layout->addWidget(title); brand_layout->addWidget(subtitle);
  provider_line_ = new QLabel(QStringLiteral("Catalog by Google Fonts + Fontsource  •  Local catalog session"), header_); provider_line_->setObjectName(QStringLiteral("fmProviderLine")); provider_line_->setAlignment(Qt::AlignCenter);
  providers_button_ = new QPushButton(QStringLiteral("Folder providers"), header_);
  installed_button_ = new QPushButton(QStringLiteral("Installed fonts"), header_);
  settings_button_ = new QPushButton(QStringLiteral("Google Fonts settings"), header_);
  preview_selected_ = new QCheckBox(QStringLiteral("Preview selected"), header_); preview_selected_->setAccessibleName(QStringLiteral("Preview selected text in associated editor"));
  refresh_button_ = new QPushButton(QStringLiteral("↻"), header_); refresh_button_->setAccessibleName(QStringLiteral("Reload font catalog")); refresh_button_->setFixedWidth(31);
  header_layout->addWidget(mark); header_layout->addWidget(brand); header_layout->addWidget(provider_line_, 1);
  header_layout->addWidget(providers_button_); header_layout->addWidget(installed_button_); header_layout->addWidget(settings_button_); header_layout->addWidget(preview_selected_); header_layout->addWidget(refresh_button_);
  root->addWidget(header_);
  warning_bar_ = new QFrame(this); warning_bar_->setObjectName(QStringLiteral("fmWarningBar")); warning_bar_->setFixedHeight(34);
  auto* warning_layout = new QHBoxLayout(warning_bar_); warning_layout->setContentsMargins(18, 4, 18, 4);
  warning_text_ = new QLabel(warning_bar_); warning_text_->setObjectName(QStringLiteral("fmWarningText")); warning_text_->setTextInteractionFlags(Qt::TextSelectableByMouse); warning_layout->addWidget(warning_text_);
  warning_bar_->hide(); root->addWidget(warning_bar_);

  auto* workspace = new QSplitter(Qt::Horizontal, this); workspace->setChildrenCollapsible(false); workspace->setHandleWidth(0);
  filters_panel_ = new QFrame(workspace); filters_panel_->setObjectName(QStringLiteral("fmFilters")); filters_panel_->setMinimumWidth(205); filters_panel_->setMaximumWidth(310);
  auto* filters_layout = new QVBoxLayout(filters_panel_); filters_layout->setContentsMargins(14, 17, 14, 13); filters_layout->setSpacing(8);
  filters_layout->addWidget(section_title(QStringLiteral("01"), QStringLiteral("Find a face"), filters_panel_));
  auto* search_label = new QLabel(QStringLiteral("FAMILY / SEARCH"), filters_panel_); search_label->setObjectName(QStringLiteral("fmBrandSubtitle")); filters_layout->addWidget(search_label);
  search_ = new QLineEdit(filters_panel_); search_->setPlaceholderText(QStringLiteral("Search family name")); search_->setClearButtonEnabled(true); filters_layout->addWidget(search_);
  provider_filter_ = filter_combo(QStringLiteral("Provider filter"), filters_panel_); provider_filter_->addItem(QStringLiteral("All providers"), QString{});
  style_filter_ = filter_combo(QStringLiteral("Style filter"), filters_panel_); style_filter_->addItem(QStringLiteral("All styles"), -1); style_filter_->addItem(QStringLiteral("Normal"), 0); style_filter_->addItem(QStringLiteral("Italic"), 1);
  category_filter_ = filter_combo(QStringLiteral("Category filter"), filters_panel_); category_filter_->addItem(QStringLiteral("All categories"), QString{});
  subset_filter_ = filter_combo(QStringLiteral("Language, script, or subset filter"), filters_panel_); subset_filter_->addItem(QStringLiteral("All subsets"), QString{});
  availability_filter_ = filter_combo(QStringLiteral("Variable availability filter"), filters_panel_); availability_filter_->addItems({QStringLiteral("All font types"), QStringLiteral("Variable available"), QStringLiteral("Static only")});
  license_filter_ = filter_combo(QStringLiteral("License filter"), filters_panel_); license_filter_->addItems({QStringLiteral("All licenses"), QStringLiteral("Verified metadata"), QStringLiteral("Unverified metadata")});
  for (auto pair : {std::pair{QStringLiteral("PROVIDER"), provider_filter_}, {QStringLiteral("STYLE"), style_filter_}, {QStringLiteral("CATEGORY"), category_filter_}, {QStringLiteral("LANGUAGE / SCRIPT / SUBSET"), subset_filter_}, {QStringLiteral("VARIABLE AVAILABILITY"), availability_filter_}, {QStringLiteral("LICENSE"), license_filter_}}) {
    auto* label = new QLabel(pair.first, filters_panel_); label->setObjectName(QStringLiteral("fmBrandSubtitle")); filters_layout->addWidget(label); filters_layout->addWidget(pair.second);
  }
  filters_layout->addStretch(); clear_filters_button_ = new QPushButton(QStringLiteral("Clear all filters"), filters_panel_); filters_layout->addWidget(clear_filters_button_);

  library_panel_ = new QFrame(workspace); library_panel_->setObjectName(QStringLiteral("fmLibrary")); library_panel_->setMinimumWidth(255);
  auto* library_layout = new QVBoxLayout(library_panel_); library_layout->setContentsMargins(0, 0, 0, 0); library_layout->setSpacing(0);
  auto* library_header = new QWidget(library_panel_); library_header->setFixedHeight(58); auto* library_header_layout = new QHBoxLayout(library_header); library_header_layout->setContentsMargins(13, 8, 13, 8);
  library_header_layout->addWidget(section_title(QStringLiteral("02"), QStringLiteral("Library"), library_header)); library_count_ = new QLabel(QStringLiteral("0 / 0"), library_header); library_header_layout->addStretch(); library_header_layout->addWidget(library_count_);
  family_list_ = new QListWidget(library_panel_); family_list_->setObjectName(QStringLiteral("fmFamilyList")); family_list_->setAccessibleName(QStringLiteral("Font families")); family_list_->setUniformItemSizes(true);
  library_layout->addWidget(library_header); library_layout->addWidget(family_list_, 1);

  detail_panel_ = new QFrame(workspace); detail_panel_->setObjectName(QStringLiteral("fmDetail")); detail_panel_->setMinimumWidth(360);
  auto* detail_layout = new QVBoxLayout(detail_panel_); detail_layout->setContentsMargins(0, 0, 0, 0); detail_layout->setSpacing(0);
  auto* detail_scroll = new QScrollArea(detail_panel_); detail_scroll->setWidgetResizable(true); detail_scroll->setFrameShape(QFrame::NoFrame);
  auto* detail_content = new QWidget; auto* content = new QVBoxLayout(detail_content); content->setContentsMargins(24, 20, 24, 24); content->setSpacing(13);
  detail_state_ = new QLabel(QStringLiteral("Building the provider index..."), detail_content); detail_state_->setAlignment(Qt::AlignCenter); detail_state_->setWordWrap(true); detail_state_->setMinimumHeight(80); content->addWidget(detail_state_);
  family_provider_ = new QLabel(detail_content); family_provider_->setObjectName(QStringLiteral("fmFamilyProvider"));
  family_name_ = new QLabel(detail_content); family_name_->setObjectName(QStringLiteral("fmFamilyName")); family_name_->setWordWrap(true);
  status_stamps_ = new QLabel(detail_content); status_stamps_->setObjectName(QStringLiteral("fmStamps")); status_stamps_->setWordWrap(true);
  content->addWidget(family_provider_); content->addWidget(family_name_); content->addWidget(status_stamps_);
  auto* proof_title = section_title(QStringLiteral("03"), QStringLiteral("Specimen"), detail_content); content->addWidget(proof_title);
  auto* proof_controls = new QHBoxLayout; sample_text_ = new QLineEdit(detail_content); sample_text_->setPlaceholderText(QStringLiteral("Family name in list / default proof text")); sample_text_->setAccessibleName(QStringLiteral("Custom specimen text"));
  sample_size_ = new QSlider(Qt::Horizontal, detail_content); sample_size_->setRange(12, 144); sample_size_->setValue(54); sample_size_->setAccessibleName(QStringLiteral("Specimen size in pixels"));
  auto* size_value = new QLabel(QStringLiteral("54 px"), detail_content); proof_controls->addWidget(sample_text_, 2); proof_controls->addWidget(sample_size_, 1); proof_controls->addWidget(size_value); content->addLayout(proof_controls);
  auto* selected_controls = new QHBoxLayout; use_selected_text_ = new QCheckBox(QStringLiteral("Use selected text frame"), detail_content); capture_button_ = new QPushButton(QStringLiteral("Refresh"), detail_content); selected_text_state_ = new QLabel(detail_content); selected_controls->addWidget(use_selected_text_); selected_controls->addWidget(capture_button_); selected_controls->addWidget(selected_text_state_, 1); content->addLayout(selected_controls);
  specimen_ = new QLabel(QStringLiteral("Sphinx of black quartz, judge my vow. 0123456789"), detail_content); specimen_->setObjectName(QStringLiteral("fmSpecimen")); specimen_->setWordWrap(true); specimen_->setAlignment(Qt::AlignLeft | Qt::AlignTop); specimen_->setMinimumHeight(190); content->addWidget(specimen_);
  preview_state_ = new QLabel(QStringLiteral("Preview not prepared"), detail_content); preview_state_->setWordWrap(true); content->addWidget(preview_state_);
  auto* detail_columns = new QHBoxLayout; auto* face_box = new QWidget(detail_content); auto* face_layout = new QVBoxLayout(face_box); face_layout->setContentsMargins(0, 4, 10, 0);
  face_layout->addWidget(section_title(QStringLiteral("04"), QStringLiteral("Face and axes"), face_box));
  face_subset_ = filter_combo(QStringLiteral("Subset or script"), face_box); face_style_ = filter_combo(QStringLiteral("Font style"), face_box); asset_choice_ = filter_combo(QStringLiteral("Weight and asset"), face_box);
  auto* form = new QFormLayout; form->addRow(QStringLiteral("Subset / script"), face_subset_); form->addRow(QStringLiteral("Style"), face_style_); form->addRow(QStringLiteral("Weight / asset"), asset_choice_); face_layout->addLayout(form);
  auto* axes = new QWidget(face_box); axes_layout_ = new QVBoxLayout(axes); axes_layout_->setContentsMargins(0, 0, 0, 0); face_layout->addWidget(axes); face_layout->addStretch();
  auto* meta_box = new QWidget(detail_content); auto* meta_layout = new QVBoxLayout(meta_box); meta_layout->setContentsMargins(12, 4, 0, 0); meta_layout->addWidget(section_title(QStringLiteral("05"), QStringLiteral("Provenance"), meta_box)); metadata_ = new QLabel(meta_box); metadata_->setObjectName(QStringLiteral("fmMetadata")); metadata_->setWordWrap(true); metadata_->setTextInteractionFlags(Qt::TextSelectableByMouse); meta_layout->addWidget(metadata_);
  auto* source_actions = new QHBoxLayout; website_button_ = new QPushButton(QStringLiteral("View provider page"), meta_box); reveal_button_ = new QPushButton(QStringLiteral("Show in File Explorer"), meta_box); source_actions->addWidget(website_button_); source_actions->addWidget(reveal_button_); meta_layout->addLayout(source_actions); meta_layout->addStretch();
  detail_columns->addWidget(face_box, 1); detail_columns->addWidget(meta_box, 1); content->addLayout(detail_columns);
  detail_scroll->setWidget(detail_content); detail_layout->addWidget(detail_scroll, 1);
  action_bar_ = new QFrame(detail_panel_); action_bar_->setObjectName(QStringLiteral("fmActions")); action_bar_->setMinimumHeight(78); auto* action_layout = new QHBoxLayout(action_bar_); action_layout->setContentsMargins(18, 10, 18, 10);
  auto* action_copy = new QWidget(action_bar_); auto* action_copy_layout = new QVBoxLayout(action_copy); action_copy_layout->setContentsMargins(0, 0, 0, 0); action_title_ = new QLabel(QStringLiteral("Ready"), action_copy); action_title_->setObjectName(QStringLiteral("fmActionTitle")); action_message_ = new QLabel(QStringLiteral("Select a face to preview or install."), action_copy); action_message_->setObjectName(QStringLiteral("fmActionMessage")); action_message_->setWordWrap(true); action_copy_layout->addWidget(action_title_); action_copy_layout->addWidget(action_message_);
  apply_after_install_box_ = new QCheckBox(QStringLiteral("Apply after install"), action_bar_);
  install_button_ = new QToolButton(action_bar_); install_button_->setObjectName(QStringLiteral("fmPrimary")); install_button_->setText(QStringLiteral("Download Face")); install_button_->setMinimumWidth(150); install_button_->setPopupMode(QToolButton::MenuButtonPopup); auto* install_menu = new QMenu(install_button_); auto* face_action = install_menu->addAction(QStringLiteral("Download / Install Face")); auto* family_action = install_menu->addAction(QStringLiteral("Download / Install Family")); install_button_->setMenu(install_menu);
  apply_button_ = new QPushButton(QStringLiteral("Apply to selected"), action_bar_); apply_button_->setObjectName(QStringLiteral("fmPrimary")); cancel_button_ = new QPushButton(QStringLiteral("Cancel installation"), action_bar_); cancel_button_->hide();
  action_layout->addWidget(action_copy, 1); action_layout->addWidget(apply_after_install_box_); action_layout->addWidget(cancel_button_); action_layout->addWidget(install_button_); action_layout->addWidget(apply_button_); detail_layout->addWidget(action_bar_);
  workspace->addWidget(filters_panel_); workspace->addWidget(library_panel_); workspace->addWidget(detail_panel_); workspace->setSizes({246, 318, 816}); root->addWidget(workspace, 1);

  connect(refresh_button_, &QPushButton::clicked, this, [this] { load_catalog(true); });
  connect(providers_button_, &QPushButton::clicked, this, &FontManagerWindow::show_local_providers);
  connect(installed_button_, &QPushButton::clicked, this, &FontManagerWindow::show_installed_fonts);
  connect(settings_button_, &QPushButton::clicked, this, &FontManagerWindow::show_google_settings);
  connect(search_, &QLineEdit::textChanged, this, [this] { apply_filters(); });
  for (auto* combo : {provider_filter_, style_filter_, category_filter_, subset_filter_, availability_filter_, license_filter_}) connect(combo, &QComboBox::currentIndexChanged, this, [this] { apply_filters(); });
  connect(clear_filters_button_, &QPushButton::clicked, this, [this] { loading_controls_ = true; search_->clear(); for (auto* combo : {provider_filter_, style_filter_, category_filter_, subset_filter_, availability_filter_, license_filter_}) combo->setCurrentIndex(0); loading_controls_ = false; apply_filters(); });
  connect(family_list_, &QListWidget::currentRowChanged, this, &FontManagerWindow::select_family_row);
  connect(face_subset_, &QComboBox::currentTextChanged, this, [this] { if (!loading_controls_) load_selected_family(); });
  connect(face_style_, &QComboBox::currentIndexChanged, this, [this](int) { if (loading_controls_) return; const int style = face_style_->currentData().toInt(); for (int index = 0; index < asset_choice_->count(); ++index) if (asset_choice_->itemData(index, Qt::UserRole + 1).toInt() == style) { asset_choice_->setCurrentIndex(index); break; } });
  connect(asset_choice_, &QComboBox::currentIndexChanged, this, &FontManagerWindow::select_asset);
  connect(sample_text_, &QLineEdit::textChanged, this, [this] { update_specimen(); });
  connect(sample_size_, &QSlider::valueChanged, this, [this, size_value](int value) { size_value->setText(QStringLiteral("%1 px").arg(value)); update_specimen(); });
  connect(use_selected_text_, &QCheckBox::toggled, this, [this](bool checked) { sample_text_->setEnabled(!checked); capture_button_->setVisible(checked); if (checked) capture_button_->click(); else { selected_text_state_->clear(); update_specimen(); } });
  connect(capture_button_, &QPushButton::clicked, this, [this] { const auto text = bridge_.capture_selected_text ? bridge_.capture_selected_text() : std::nullopt; if (text) { selected_text_state_->setProperty("capturedText", *text); selected_text_state_->setText(QStringLiteral("Captured once")); } else { selected_text_state_->setProperty("capturedText", {}); selected_text_state_->setText(QStringLiteral("Select one framed Text object in the associated editor.")); } update_specimen(); });
  connect(preview_selected_, &QCheckBox::toggled, this, [this](bool enabled) {
    if (!enabled && bridge_.stop_preview) bridge_.stop_preview();
    update_actions();
    if (enabled) update_selected_editor_preview();
  });
  connect(website_button_, &QPushButton::clicked, this, &FontManagerWindow::open_provider_website); connect(reveal_button_, &QPushButton::clicked, this, &FontManagerWindow::reveal_selected_asset);
  connect(face_action, &QAction::triggered, this, [this] { install_family_mode_ = false; install_button_->setText(QStringLiteral("Download Face")); begin_install(false); });
  connect(family_action, &QAction::triggered, this, [this] { install_family_mode_ = true; install_button_->setText(QStringLiteral("Download Family")); begin_install(true); });
  connect(install_button_, &QToolButton::clicked, this, [this] { begin_install(install_family_mode_); });
  connect(cancel_button_, &QPushButton::clicked, this, &FontManagerWindow::cancel_transfer);
  connect(apply_after_install_box_, &QCheckBox::toggled, this, [this](bool checked) { apply_after_install_ = checked; });
  connect(apply_button_, &QPushButton::clicked, this, [this] { const auto* asset = selected_asset(); const auto* family = selected_family(); if (!asset || !family || !bridge_.apply_selected) return; if (bridge_.stop_preview) bridge_.stop_preview(); QString error; applying_ = true; const bool ok = bridge_.apply_selected(QString::fromStdString(family->family), family_style(asset->style), asset->weight, &error); applying_ = false; action_title_->setText(ok ? QStringLiteral("Font applied") : QStringLiteral("Font was not applied")); action_message_->setText(ok ? QStringLiteral("The selected text now uses this face. Undo is available in the editor.") : error); });
  capture_button_->hide();
}

void FontManagerWindow::load_catalog(bool force_refresh) {
  cancel_background_tasks(); catalog_busy_ = true; detail_state_->setText(QStringLiteral("Building the provider index...")); refresh_button_->setEnabled(false); family_list_->clear();
  auto canceled = std::make_shared<std::atomic_bool>(false); cancellations_.push_back(canceled); auto service = service_; QPointer<FontManagerWindow> self(this);
  QThreadPool::globalInstance()->start([service, canceled, self, force_refresh] {
    auto result = service->load_catalog(force_refresh, *canceled);
    QMetaObject::invokeMethod(qApp, [self, canceled, result = std::move(result)]() mutable { if (self && !canceled->load()) self->publish_catalog(std::move(result)); }, Qt::QueuedConnection);
  });
}

void FontManagerWindow::publish_catalog(ManagedFontCatalog catalog) {
  catalog_busy_ = false; refresh_button_->setEnabled(true); catalog_ = std::move(catalog); sorted_order_ = application::sorted_font_family_order(catalog_.families); detail_ = {};
  warning_text_->setText(catalog_.warnings.join(QStringLiteral("     "))); warning_bar_->setVisible(!catalog_.warnings.empty());
  if (!catalog_.ok()) { detail_state_->setText(QStringLiteral("Catalog unavailable\n%1").arg(catalog_.error)); provider_line_->setText(QStringLiteral("Available local and installed font services remain accessible")); return; }
  provider_line_->setText(QStringLiteral("Catalog by Google Fonts + Fontsource  •  %1 families indexed").arg(catalog_.families.size()));
  loading_controls_ = true; provider_filter_->clear(); provider_filter_->addItem(QStringLiteral("All providers"), QString{}); category_filter_->clear(); category_filter_->addItem(QStringLiteral("All categories"), QString{}); subset_filter_->clear(); subset_filter_->addItem(QStringLiteral("All subsets"), QString{}); license_filter_->clear(); license_filter_->addItems({QStringLiteral("All licenses"), QStringLiteral("Verified metadata"), QStringLiteral("Unverified metadata")});
  QStringList providers, categories, subsets, licenses;
  for (const auto& family : catalog_.families) { const QString provider = QString::fromStdString(family.provider_label); if (!providers.contains(provider)) { providers.push_back(provider); provider_filter_->addItem(provider, QString::fromStdString(family.provider_id)); } const QString category = QString::fromStdString(family.category); if (!category.isEmpty() && !categories.contains(category)) categories.push_back(category); for (const auto& subset : family.subsets) if (!subsets.contains(QString::fromStdString(subset))) subsets.push_back(QString::fromStdString(subset)); const QString license = QString::fromStdString(family.license.identifier); if (!license.isEmpty() && !licenses.contains(license)) licenses.push_back(license); }
  std::ranges::sort(categories); std::ranges::sort(subsets); std::ranges::sort(licenses); category_filter_->addItems(categories); subset_filter_->addItems(subsets); for (const auto& license : licenses) license_filter_->addItem(license, license); loading_controls_ = false; detail_state_->setText(QStringLiteral("Select a family to open its specimen sheet.")); apply_filters();
}

application::FontCatalogFilters FontManagerWindow::current_filters() const {
  application::FontCatalogFilters result; result.query = search_->text().toStdString(); result.provider_id = provider_filter_->currentData().toString().toStdString(); result.category = category_filter_->currentIndex() > 0 ? category_filter_->currentText().toStdString() : std::string{}; result.subset = subset_filter_->currentIndex() > 0 ? subset_filter_->currentText().toStdString() : std::string{}; result.style_enabled = style_filter_->currentIndex() > 0; result.style = style_filter_->currentIndex() == 2 ? application::FontStyle::italic : application::FontStyle::normal; result.availability = static_cast<application::FontAvailability>(availability_filter_->currentIndex()); if (license_filter_->currentIndex() == 1) result.license = application::FontLicenseFilter::verified; else if (license_filter_->currentIndex() == 2) result.license = application::FontLicenseFilter::unverified; else if (license_filter_->currentIndex() > 2) { result.license = application::FontLicenseFilter::exact_identifier; result.license_identifier = license_filter_->currentData().toString().toStdString(); } return result;
}

void FontManagerWindow::apply_filters() {
  if (loading_controls_ || !catalog_.ok()) return;
  if (sorted_order_.size() != catalog_.families.size()) sorted_order_ = application::sorted_font_family_order(catalog_.families);
  filtered_ = application::filter_font_families(catalog_.families, sorted_order_, current_filters());
  const QSignalBlocker blocker(family_list_); family_list_->clear();
  for (std::size_t row = 0; row < filtered_.size(); ++row) { const auto& family = catalog_.families[filtered_[row]]; const QString weights = [&] { QStringList values; for (const auto weight : family.weights | std::views::take(8)) values << QString::number(weight); return values.join(QStringLiteral(" / ")); }(); auto* item = new QListWidgetItem(QStringLiteral("%1    %2\n%3\n%4 / %5\n%6     %7").arg(row + 1, 3, 10, QChar(u'0')).arg(QString::fromStdString(family.family), QString::fromStdString(family.family), QString::fromStdString(family.category), weights, QString::fromStdString(family.provider_label), family.variable ? QStringLiteral("VAR") : QStringLiteral("STATIC")), family_list_); item->setData(Qt::UserRole, static_cast<qulonglong>(filtered_[row])); item->setSizeHint(QSize(0, 76)); }
  library_count_->setText(QStringLiteral("%1 / %2").arg(filtered_.size()).arg(catalog_.families.size())); clear_filters_button_->setEnabled(!application::font_catalog_filters_empty(current_filters()));
  int selected_row = -1; for (int row = 0; row < family_list_->count(); ++row) if (QString::fromStdString(catalog_.families[family_list_->item(row)->data(Qt::UserRole).toULongLong()].id) == selected_family_id_) { selected_row = row; break; }
  if (selected_row < 0 && family_list_->count() > 0) selected_row = 0; if (selected_row >= 0) family_list_->setCurrentRow(selected_row); else { selected_family_id_.clear(); detail_state_->setText(QStringLiteral("No families match these filters. Clear one or more filters to widen the library.")); }
}

void FontManagerWindow::select_family_row(int row) {
  if (row < 0 || row >= family_list_->count()) return; const auto index = family_list_->item(row)->data(Qt::UserRole).toULongLong(); if (index >= catalog_.families.size()) return; const QString id = QString::fromStdString(catalog_.families[index].id); if (selected_family_id_ == id && detail_.ok() && !detail_.assets.empty()) return; selected_family_id_ = id; selected_asset_id_.clear(); load_selected_family();
}

QString FontManagerWindow::selected_subset() const {
  if (face_subset_->currentIndex() >= 0) return face_subset_->currentText(); const auto* family = selected_family(); if (!family || family->subsets.empty()) return {}; const auto latin = std::ranges::find(family->subsets, std::string("latin")); return QString::fromStdString(latin == family->subsets.end() ? family->subsets.front() : *latin);
}

void FontManagerWindow::load_selected_family() {
  const auto* family = selected_family(); if (!family) return; const QString revision = catalog_.revision, family_id = QString::fromStdString(family->id), subset = selected_subset(); if (subset.isEmpty()) return; detail_busy_ = true; detail_state_->show(); detail_state_->setText(QStringLiteral("Preparing specimen sheet...")); auto canceled = std::make_shared<std::atomic_bool>(false); cancellations_.push_back(canceled); auto service = service_; QPointer<FontManagerWindow> self(this);
  QThreadPool::globalInstance()->start([service, canceled, self, revision, family_id, subset] { auto result = service->load_family(revision, family_id, subset, *canceled); QMetaObject::invokeMethod(qApp, [self, canceled, result = std::move(result)]() mutable { if (self && !canceled->load() && QString::fromStdString(result.family.id) == self->selected_family_id_) self->publish_family(std::move(result)); }, Qt::QueuedConnection); });
}

void FontManagerWindow::publish_family(ManagedFontFamilyDetail detail) {
  detail_busy_ = false; detail_ = std::move(detail); if (!detail_.ok()) { detail_state_->show(); detail_state_->setText(QStringLiteral("Family unavailable\n%1").arg(detail_.error)); return; } detail_state_->hide(); loading_controls_ = true; family_provider_->setText(QStringLiteral("%1 / %2").arg(QString::fromStdString(detail_.family.provider_label), QString::fromStdString(detail_.family.category))); family_name_->setText(QString::fromStdString(detail_.family.family)); status_stamps_->setText(QStringLiteral("%1     %2     %3").arg(detail_.family.variable ? QStringLiteral("VARIABLE FAMILY") : QStringLiteral("STATIC FAMILY"), detail_.family.license.verified ? QStringLiteral("LICENSE VERIFIED") : QStringLiteral("LICENSE UNVERIFIED"), detail_.assets.empty() ? QStringLiteral("NO ASSETS") : QStringLiteral("PREVIEWABLE")));
  face_subset_->clear(); for (const auto& subset : detail_.family.subsets) face_subset_->addItem(QString::fromStdString(subset)); const int subset_index = face_subset_->findText(detail_.assets.empty() ? QString::fromStdString(detail_.family.subsets.front()) : detail_.assets.front().subset); face_subset_->setCurrentIndex(std::max(0, subset_index)); face_style_->clear(); asset_choice_->clear();
  std::vector<application::FontStyle> seen; for (const auto& asset : detail_.assets) { if (std::ranges::find(seen, asset.style) == seen.end()) { seen.push_back(asset.style); face_style_->addItem(family_style(asset.style), static_cast<int>(asset.style)); } asset_choice_->addItem(QStringLiteral("%1 / %2 / %3").arg(asset.weight).arg(asset.subset, asset.axes.empty() ? QStringLiteral("static") : QStringLiteral("variable")), asset.id); asset_choice_->setItemData(asset_choice_->count() - 1, static_cast<int>(asset.style), Qt::UserRole + 1); }
  metadata_->setText(QStringLiteral("<b>Provider attribution</b><br>%1 / %2<br><br><b>License</b><br>%3%4<br><br><b>Subsets / scripts</b><br>%5<br><br><b>Selected asset</b><br>%6").arg(QString::fromStdString(detail_.family.provider_label), QString::fromStdString(detail_.family.license.attribution), QString::fromStdString(detail_.family.license.name), detail_.family.license.identifier.empty() ? QString{} : QStringLiteral(" (%1)").arg(QString::fromStdString(detail_.family.license.identifier)), [&] { QStringList values; for (const auto& value : detail_.family.subsets) values << QString::fromStdString(value); return values.join(QStringLiteral(", ")); }(), detail_.assets.empty() ? QStringLiteral("No asset available") : detail_.assets.front().format.toUpper()));
  website_button_->setVisible(detail_.family.provider != application::FontProvider::local_folder); reveal_button_->setVisible(detail_.family.provider == application::FontProvider::local_folder); loading_controls_ = false; asset_choice_->setCurrentIndex(detail_.assets.empty() ? -1 : 0); select_asset(asset_choice_->currentIndex()); update_specimen(); update_actions();
}

void FontManagerWindow::select_asset(int index) {
  if (loading_controls_ || index < 0 || index >= asset_choice_->count()) return; selected_asset_id_ = asset_choice_->itemData(index).toString(); selected_asset_installed_ = false; while (auto* item = axes_layout_->takeAt(0)) { delete item->widget(); delete item; } const auto* asset = selected_asset(); if (!asset) return; for (const auto& axis : asset->axes) { auto* row = new QWidget; auto* layout = new QHBoxLayout(row); layout->setContentsMargins(0, 0, 0, 0); auto* name = new QLabel(QStringLiteral("%1  %2").arg(QString::fromStdString(axis.name), QString::fromStdString(axis.tag))); auto* slider = new QSlider(Qt::Horizontal); slider->setRange(0, 1000); slider->setValue(axis.maximum == axis.minimum ? 0 : static_cast<int>((axis.default_value - axis.minimum) / (axis.maximum - axis.minimum) * 1000)); auto* value = new QLabel(QString::number(axis.default_value)); layout->addWidget(name); layout->addWidget(slider, 1); layout->addWidget(value); connect(slider, &QSlider::valueChanged, this, [this, value, axis](int position) { const double current = axis.minimum + (axis.maximum - axis.minimum) * position / 1000.0; value->setText(QString::number(current, 'f', 2)); update_selected_editor_preview(); }); axes_layout_->addWidget(row); } prepare_selected_preview(); update_actions();
}

void FontManagerWindow::prepare_selected_preview() {
  const auto* asset = selected_asset(); if (!asset || !asset->previewable) return; const QString revision = detail_.revision, asset_id = asset->id; preview_busy_ = true; preview_state_->setText(QStringLiteral("Preparing safe local preview...")); auto canceled = std::make_shared<std::atomic_bool>(false); cancellations_.push_back(canceled); auto service = service_; QPointer<FontManagerWindow> self(this);
  QThreadPool::globalInstance()->start([service, canceled, self, revision, asset_id] { auto result = service->prepare_preview(revision, asset_id, *canceled); QMetaObject::invokeMethod(qApp, [self, canceled, asset_id, result = std::move(result)]() mutable { if (self && !canceled->load() && self->selected_asset_id_ == asset_id) self->publish_preview(std::move(result), asset_id); }, Qt::QueuedConnection); });
}

void FontManagerWindow::publish_preview(ManagedFontPreview preview, QString) {
  preview_busy_ = false;
  if (!preview.ok()) {
    preview_state_->setText(QStringLiteral("Preview failed · %1").arg(preview.error));
    update_actions(); return;
  }
  const auto installed = service_->installed_fonts();
  selected_asset_installed_ = std::ranges::any_of(installed, [&](const auto& face) {
    return face.id == preview.content_id && face.vecto_owned;
  });
  const auto text_font_id = vecto_text_register_font(
      reinterpret_cast<const std::uint8_t*>(preview.bytes.constData()),
      static_cast<std::size_t>(preview.bytes.size()));
  if (text_font_id == 0) {
    preview_state_->setText(QStringLiteral(
        "The validated font could not be registered with the text shaping engine."));
    update_actions(); return;
  }
  const bool refresh_previous_environment = preview_font_environment_published_;
  if (preview_text_font_id_ != 0) vecto_text_unregister_font(preview_text_font_id_);
  preview_text_font_id_ = text_font_id;
  if (preview_font_id_ >= 0) QFontDatabase::removeApplicationFont(preview_font_id_);
  preview_font_id_ = QFontDatabase::addApplicationFontFromData(preview.bytes);
  const QStringList families = QFontDatabase::applicationFontFamilies(preview_font_id_);
  preview_family_ = families.value(0, preview.family);
  if (preview_font_id_ < 0) {
    vecto_text_unregister_font(preview_text_font_id_); preview_text_font_id_ = 0;
    preview_family_.clear(); preview_font_environment_published_ = false;
    if (refresh_previous_environment && bridge_.installed_fonts_changed)
      bridge_.installed_fonts_changed();
    preview_state_->setText(QStringLiteral(
        "The validated font could not be loaded by the platform font system."));
    update_actions(); return;
  }
  preview_font_environment_published_ = false;
  if (refresh_previous_environment && bridge_.installed_fonts_changed) {
    bridge_.installed_fonts_changed(); preview_font_environment_published_ = true;
  }
  preview_state_->setText(QStringLiteral("Prepared preview active"));
  update_specimen(); update_actions(); update_selected_editor_preview();
}

void FontManagerWindow::update_specimen() {
  QString text = use_selected_text_->isChecked() ? selected_text_state_->property("capturedText").toString() : sample_text_->text(); if (text.trimmed().isEmpty()) text = QStringLiteral("Sphinx of black quartz, judge my vow. 0123456789"); QFont font(preview_family_.isEmpty() ? QStringLiteral("Georgia") : preview_family_); font.setPixelSize(sample_size_->value()); if (const auto* asset = selected_asset()) { font.setWeight(static_cast<QFont::Weight>(std::clamp(asset->weight, 1, 1000))); font.setStyle(asset->style == application::FontStyle::italic ? QFont::StyleItalic : QFont::StyleNormal); } specimen_->setFont(font); specimen_->setText(text.left(256));
}

void FontManagerWindow::update_selected_editor_preview() {
  if (!preview_selected_->isChecked() || preview_busy_ || !bridge_.preview_selected) return; const auto* family = selected_family(); const auto* asset = selected_asset(); if (!family || !asset) return; if (!preview_font_environment_published_ && bridge_.installed_fonts_changed) { bridge_.installed_fonts_changed(); preview_font_environment_published_ = true; } QString error; const QString family_name = preview_family_.isEmpty() ? QString::fromStdString(family->family) : preview_family_; if (!bridge_.preview_selected(family_name, family_style(asset->style), asset->weight, &error)) { action_title_->setText(QStringLiteral("Select editable text to preview")); action_message_->setText(error.isEmpty() ? QStringLiteral("Select one or more Text objects in the associated editor, then choose a face or toggle preview again.") : error); }
}

void FontManagerWindow::update_actions() {
  const auto* asset = selected_asset(); const auto* family = selected_family(); const bool ready = asset && family && !catalog_busy_ && !detail_busy_; install_button_->setVisible(!selected_asset_installed_); install_button_->setEnabled(ready && asset->installable && !install_busy_); apply_button_->setVisible(selected_asset_installed_); apply_button_->setEnabled(ready && !install_busy_); if (!install_busy_) { action_title_->setText(preview_selected_->isChecked() ? QStringLiteral("Preview selected enabled") : QStringLiteral("Ready")); action_message_->setText(preview_selected_->isChecked() ? QStringLiteral("The prepared face appears transiently in the associated editor.") : QStringLiteral("Preview, install, or apply the selected face.")); } cancel_button_->setVisible(install_busy_); apply_after_install_box_->setVisible(!selected_asset_installed_);
}

const application::FontFamilySummary* FontManagerWindow::selected_family() const { const auto found = std::ranges::find(catalog_.families, selected_family_id_.toStdString(), &application::FontFamilySummary::id); return found == catalog_.families.end() ? nullptr : &*found; }
const ManagedFontAsset* FontManagerWindow::selected_asset() const { const auto found = std::ranges::find(detail_.assets, selected_asset_id_, &ManagedFontAsset::id); return found == detail_.assets.end() ? nullptr : &*found; }

void FontManagerWindow::begin_install(bool family_scope) {
  const auto* family = selected_family(); const auto* asset = selected_asset(); if (!family || !asset || install_busy_) return; bool local_ack = false; if (family->provider == application::FontProvider::local_folder) { if (!confirm_action(this, QStringLiteral("Confirm local font license"), QStringLiteral("Vecto cannot verify license information for local folders. Confirm that you have permission to install %1.").arg(family_scope ? QStringLiteral("this family") : QStringLiteral("this face")), QStringLiteral("Install"))) return; local_ack = true; }
  install_busy_ = true; action_title_->setText(QStringLiteral("Installing")); action_message_->setText(QStringLiteral("Downloading and validating font data...")); update_actions(); transfer_cancel_ = std::make_shared<std::atomic_bool>(false); cancellations_.push_back(transfer_cancel_); const QString revision = catalog_.revision, family_id = selected_family_id_, asset_id = selected_asset_id_, subset = selected_subset(); auto service = service_; auto canceled = transfer_cancel_; QPointer<FontManagerWindow> self(this); FontTransferProgress progress = [self](QString phase, std::uint64_t completed, std::optional<std::uint64_t> total) { QMetaObject::invokeMethod(qApp, [self, phase = std::move(phase), completed, total] { if (self) self->action_message_->setText(total ? QStringLiteral("%1 · %2 / %3 bytes").arg(phase).arg(completed).arg(*total) : QStringLiteral("%1 · %2 bytes").arg(phase).arg(completed)); }, Qt::QueuedConnection); };
  QThreadPool::globalInstance()->start([service, canceled, self, family_scope, revision, family_id, asset_id, subset, local_ack, progress] { auto result = family_scope ? service->install_family(revision, family_id, subset, local_ack, *canceled, progress) : service->install_face(revision, asset_id, local_ack, *canceled, progress); QMetaObject::invokeMethod(qApp, [self, result = std::move(result)]() mutable { if (self) self->publish_install(std::move(result)); }, Qt::QueuedConnection); });
}

void FontManagerWindow::publish_install(FontInstallResult result) {
  install_busy_ = false; transfer_cancel_.reset(); cancel_button_->hide(); if (!result.ok()) { action_title_->setText(result.partial ? QStringLiteral("Family partially installed") : QStringLiteral("Installation failed")); action_message_->setText(result.error); update_actions(); return; } action_title_->setText(result.already_installed_count == result.face_count ? QStringLiteral("Face already installed") : QStringLiteral("Installation complete")); action_message_->setText(QStringLiteral("%1 installed, %2 already present, %3 supported faces total.").arg(result.installed_count).arg(result.already_installed_count).arg(result.face_count)); selected_asset_installed_ = !result.installed_face_id.isEmpty(); refresh_installed_editor_fonts(); if (apply_after_install_) apply_button_->click(); update_actions();
}

void FontManagerWindow::cancel_transfer() { if (transfer_cancel_) { transfer_cancel_->store(true); cancel_button_->setEnabled(false); action_message_->setText(QStringLiteral("Cancel requested. Native registration, once started, cannot be interrupted.")); } }
void FontManagerWindow::cancel_background_tasks() { for (const auto& canceled : cancellations_) canceled->store(true); cancellations_.clear(); if (transfer_cancel_) transfer_cancel_->store(true); }

void FontManagerWindow::reveal_selected_asset() { QString error; if (!service_->reveal_local_asset(detail_.revision, selected_asset_id_, &error)) show_message(this, DialogTone::warning, QStringLiteral("Font Manager"), error); }
void FontManagerWindow::open_provider_website() { const auto* family = selected_family(); if (!family) return; QString url; if (family->provider == application::FontProvider::google_fonts) { QString name = QString::fromStdString(family->family); name.replace(u' ', u'+'); url = QStringLiteral("https://fonts.google.com/specimen/") + name; } else url = QStringLiteral("https://fontsource.org/fonts/") + QString::fromStdString(family->family).toLower().replace(u' ', u'-'); QDesktopServices::openUrl(QUrl(url)); }

void FontManagerWindow::refresh_installed_editor_fonts() { if (bridge_.installed_fonts_changed) bridge_.installed_fonts_changed(); }

void FontManagerWindow::closeEvent(QCloseEvent* event) { cancel_background_tasks(); if (bridge_.stop_preview) bridge_.stop_preview(); QWidget::closeEvent(event); }
void FontManagerWindow::keyPressEvent(QKeyEvent* event) { if (event->key() == Qt::Key_Escape) { if (install_busy_) cancel_transfer(); else close(); event->accept(); return; } QWidget::keyPressEvent(event); }

}  // namespace vecto::ui::windows
