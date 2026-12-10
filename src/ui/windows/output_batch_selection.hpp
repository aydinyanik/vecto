#pragma once
#include "ui_theme.hpp"
#include "window_header.hpp"
#include "vecto/application/output_batch.hpp"
#include "property_reset.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QLabel>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <optional>
#include <memory>
#include <algorithm>

namespace vecto::ui::windows {
struct OutputBatchSelection final {
  std::vector<core::Uuid> artboards;
  application::OutputCollision collision{application::OutputCollision::stop};
  std::vector<core::RasterExportPreset> presets; // Aligned with selected stable IDs.
};
// Session-only target checklist. Object selections never imply output targets.
inline std::optional<OutputBatchSelection> choose_output_artboards(
    QWidget* parent, const core::Document& document, std::int64_t frame,
    const std::vector<core::Uuid>& prechecked, bool all,
    std::optional<core::RasterExportPreset> replacement = std::nullopt,
    std::optional<core::RasterExportPreset> draft = std::nullopt) {
  QDialog dialog(parent); dialog.setObjectName("OutputArtboardChecklist");
  dialog.setWindowTitle(replacement?QStringLiteral("Apply Settings to Artboards"):
      all?QStringLiteral("Render All Artboards"):QStringLiteral("Render Artboards"));
  dialog.setStyleSheet(product_theme()); dialog.resize(560,420);
  auto* layout=new QVBoxLayout(&dialog);
  auto* search=new QLineEdit(&dialog); search->setPlaceholderText(QStringLiteral("Search artboards"));
  search->setAccessibleName(QStringLiteral("Search output artboards")); layout->addWidget(search);
  auto* list=new QListWidget(&dialog); list->setAccessibleName(QStringLiteral("Output artboard checklist"));
  layout->addWidget(list);
  struct BoardPreview {
    QString name;
    double width{},height{};
    core::Color background;
    core::RasterExportPreset saved;
    core::ArtboardSettings settings;
    std::uint32_t material_output_size{};  // MAT-013: a Material board renders its texture.
  };
  // Metadata stays stable through nested dialogs; callbacks never read the live document.
  auto boards=std::make_shared<std::vector<BoardPreview>>();
  for(const auto& board:document.artboards()) {
    boards->push_back({QString::fromStdString(board.name),board.width,board.height,
        core::artboard_background(board),board.output_preset,board.settings,
        application::material_output_size(document,board.id)});
    auto* item=new QListWidgetItem(list);
    item->setData(Qt::UserRole,QString::fromStdString(board.id.text()));
    item->setData(Qt::UserRole+2,false); // Session-only draft override.
    item->setFlags(item->flags()|Qt::ItemIsUserCheckable);
    item->setCheckState(all || std::ranges::find(prechecked,board.id)!=prechecked.end()?Qt::Checked:Qt::Unchecked);
  }
  const auto effective_preset=[=](int row) {
    const auto& saved=(*boards)[static_cast<std::size_t>(row)].saved;
    return replacement.value_or(list->item(row)->data(Qt::UserRole+2).toBool() && draft?*draft:saved);
  };
  const auto refresh_row=[=](int row) {
    auto* item=list->item(row); const auto& board=(*boards)[static_cast<std::size_t>(row)];
    const auto preset=effective_preset(row);
    QString detail, error;
    try {
      core::ArtboardIntent page; page.width=board.width; page.height=board.height; page.settings=board.settings;
      const auto size=application::resolve_output_size(page,preset,board.material_output_size);
      application::validate_output_preset(preset,board.background);
      const auto format=preset.format==core::OutputFormat::png?QStringLiteral("PNG · %1-bit").arg(preset.bit_depth):
          preset.format==core::OutputFormat::jpeg?QStringLiteral("JPEG · 8-bit sRGB · quality %1").arg(preset.jpeg_quality):
          preset.format==core::OutputFormat::tiff?QStringLiteral("TIFF · 16-bit"):
          preset.format==core::OutputFormat::svg?QStringLiteral("SVG · Vector · raster %1 ×").arg(preset.svg_raster_scale):
          preset.format==core::OutputFormat::pdf?QStringLiteral("PDF · %1%2").arg(QString::fromLatin1(core::pdf_color_mode_name(preset.pdf.color).data())).arg(preset.pdf.standard==core::PdfStandard::pdf_x4?QStringLiteral(" · PDF/X-4"):QString()):
          preset.format==core::OutputFormat::ffmpeg?QString::fromStdString(preset.ffmpeg.encoder+" · "+preset.ffmpeg.container):
          preset.format==core::OutputFormat::av1?QStringLiteral("AV1 · %1 · %2-bit SDR")
              .arg(preset.av1.container==core::Av1Container::mp4?QStringLiteral("MP4"):QStringLiteral("WebM")).arg(preset.av1.bit_depth):
          preset.exr_full_float?QStringLiteral("EXR · float linear sRGB"):QStringLiteral("EXR · half linear sRGB");
      detail=replacement?QStringLiteral("Apply: %1 × %2 px · %3").arg(size.width).arg(size.height).arg(format):
          QStringLiteral("%1 × %2 px · %3 · Still / frame %4")
              .arg(size.width).arg(size.height).arg(format).arg(frame);
    } catch(const std::exception& e) { error=QString::fromUtf8(e.what()); detail=error; }
    if(!replacement) detail.prepend(item->data(Qt::UserRole+2).toBool()?QStringLiteral("Draft override · "):QStringLiteral("Saved · "));
    item->setText(board.name+QStringLiteral("\n")+detail);
    item->setData(Qt::UserRole+1,error); item->setToolTip(detail);
    item->setHidden(!item->text().contains(search->text(),Qt::CaseInsensitive));
  };
  for(int row=0;row<list->count();++row) refresh_row(row);
  auto* summary=new QLabel(&dialog); summary->setObjectName("OutputChecklistSummary");
  summary->setWordWrap(true); layout->addWidget(summary);
  auto* actions=new QHBoxLayout;
  std::vector<std::pair<QPushButton*,bool>> bulk_buttons;
  for(bool all:{true,false}) {
    auto* button=new QPushButton(all?QStringLiteral("Select All"):QStringLiteral("Select None"),&dialog);
    button->setAutoDefault(false); actions->addWidget(button);
    bulk_buttons.emplace_back(button,all);
  }
  layout->addLayout(actions);
  std::vector<std::pair<QPushButton*,bool>> override_buttons;
  if(draft && !replacement) {
    auto* overrides=new QHBoxLayout;
    for(bool use_draft:{true,false}) {
      auto* button=new QPushButton(use_draft?QStringLiteral("Use Draft for Checked"):QStringLiteral("Use Saved for Checked"),&dialog);
      button->setObjectName(use_draft?"UseDraftOutputSettings":"UseSavedOutputSettings");
      button->setToolTip(use_draft?QStringLiteral("Use the complete panel draft captured when this checklist opened; saved settings remain unchanged"):
          QStringLiteral("Reset checked targets to their own saved presets for this batch"));
      button->setAutoDefault(false); overrides->addWidget(button);
      override_buttons.emplace_back(button,use_draft);
    }
    layout->addLayout(overrides);
  }
  auto* policy_row=new QHBoxLayout;
  auto* policy_label=new QLabel(QStringLiteral("Existing files"),&dialog);
  auto* collision=new QComboBox(&dialog); collision->setObjectName("OutputCollisionPolicy");
  collision->setAccessibleName(QStringLiteral("Existing output file policy"));
  collision->addItems({QStringLiteral("Stop"),QStringLiteral("Rename"),QStringLiteral("Skip Existing")});
  bind_combo_default(collision,0); policy_label->setBuddy(collision);
  collision->setToolTip(QStringLiteral("Rename adds the job ID before the extension. Skip Existing does not verify or render existing files. Nothing is overwritten."));
  policy_row->addWidget(policy_label); policy_row->addWidget(collision,1); layout->addLayout(policy_row);
  policy_label->setVisible(!replacement); collision->setVisible(!replacement);
  auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);
  layout->addWidget(buttons); buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
  const auto summarize=[=]{
    int count=0, invalid=0, overrides=0;
    bool mixed=false;
    std::optional<core::RasterExportPreset> common;
    for(int i=0;i<list->count();++i) if(list->item(i)->checkState()==Qt::Checked) {
      ++count; invalid+=!list->item(i)->data(Qt::UserRole+1).toString().isEmpty();
      overrides+=list->item(i)->data(Qt::UserRole+2).toBool();
      if(!common) common=(*boards)[static_cast<std::size_t>(i)].saved;
      else mixed|=*common!=(*boards)[static_cast<std::size_t>(i)].saved;
    }
    buttons->button(QDialogButtonBox::Ok)->setEnabled(count>0 && count<=32 && !invalid);
    buttons->button(QDialogButtonBox::Ok)->setText(replacement?QStringLiteral("Apply to %1 Artboards").arg(count):
        QStringLiteral("Continue (%1 / 32)").arg(count));
    summary->setText(invalid?QStringLiteral("%1 selected artboards cannot use these output settings").arg(invalid):
        count>32?QStringLiteral("Select at most 32 artboards"):
        count==0?QStringLiteral("Select target artboards"):
        replacement?QStringLiteral("%1 artboards · Saved settings: %2 · Whole preset replacement")
            .arg(count).arg(mixed?QStringLiteral("Mixed"):QStringLiteral("Same")):
        QStringLiteral("%1 outputs · %2 draft overrides · %3 saved presets").arg(count).arg(overrides).arg(count-overrides));
    for(const auto& [button,use_draft]:override_buttons) button->setEnabled(count>0);
  };
  QObject::connect(list,&QListWidget::itemChanged,&dialog,summarize);
  for(const auto& [button,check]:bulk_buttons)
    QObject::connect(button,&QPushButton::clicked,&dialog,[=]{
      const QSignalBlocker block(list);
      for(int i=0;i<list->count();++i) list->item(i)->setCheckState(check?Qt::Checked:Qt::Unchecked);
      summarize();
    });
  for(const auto& [button,use_draft]:override_buttons)
    QObject::connect(button,&QPushButton::clicked,&dialog,[=]{
      const QSignalBlocker block(list);
      for(int row=0;row<list->count();++row) if(list->item(row)->checkState()==Qt::Checked) {
        list->item(row)->setData(Qt::UserRole+2,use_draft); refresh_row(row);
      }
      summarize();
    });
  if(draft && !replacement) {
    list->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(list,&QListWidget::customContextMenuRequested,&dialog,[=](QPoint point){
      auto* item=list->itemAt(point); if(!item) item=list->currentItem(); if(!item) return;
      QMenu menu(list);
      auto* use_draft=menu.addAction(QStringLiteral("Use Current Panel Draft"));
      auto* use_saved=menu.addAction(QStringLiteral("Use Saved Settings (Reset to Default)"));
      const auto position=point.x()<0 || point.y()<0?list->visualItemRect(item).center():point;
      const auto* chosen=menu.exec(list->viewport()->mapToGlobal(position));
      if(chosen!=use_draft && chosen!=use_saved) return;
      const QSignalBlocker block(list);
      item->setData(Qt::UserRole+2,chosen==use_draft); refresh_row(list->row(item)); summarize();
    });
  }
  summarize();
  QObject::connect(search,&QLineEdit::textChanged,&dialog,[=](const QString& text){
    for(int i=0;i<list->count();++i) list->item(i)->setHidden(!list->item(i)->text().contains(text,Qt::CaseInsensitive));
  });
  QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
  QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
  install_title_bar(dialog,{},true);
  if(dialog.exec()!=QDialog::Accepted) return std::nullopt;
  OutputBatchSelection selection;
  selection.collision=static_cast<application::OutputCollision>(collision->currentIndex());
  for(int i=0;i<list->count();++i) if(list->item(i)->checkState()==Qt::Checked) {
    selection.artboards.push_back(core::Uuid{list->item(i)->data(Qt::UserRole).toString().toStdString()});
    selection.presets.push_back(effective_preset(i));
  }
  return selection;
}
} // namespace vecto::ui::windows
