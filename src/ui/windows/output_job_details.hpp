#pragma once
#include "ui_theme.hpp"
#include "window_header.hpp"
#include "vecto/application/output_batch.hpp"
#include <QtGui/QClipboard>
#include <QtWidgets/QApplication>
#include <QtWidgets/QDialog>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
// One reusable metadata-only window. No file access or retained rendering resources.
class OutputJobDetails final : public QDialog {
 public:
  explicit OutputJobDetails(QWidget* parent) : QDialog(parent) {
    setObjectName("OutputJobDetails"); setWindowTitle(QStringLiteral("Output Job Details — Snapshot"));
    setStyleSheet(product_theme()); setModal(false); resize(880,480);
    auto* layout=new QVBoxLayout(this);
    heading_=new QLabel(this); heading_->setTextFormat(Qt::PlainText);
    heading_->setWordWrap(true); layout->addWidget(heading_);
    files_=new QTreeWidget(this); files_->setObjectName("OutputJobFiles");
    files_->setAccessibleName(QStringLiteral("Captured output files and status"));
    files_->setRootIsDecorated(false); files_->setAlternatingRowColors(true);
    files_->setHeaderLabels({QStringLiteral("Artboard"),QStringLiteral("Status"),QStringLiteral("Pixels"),
        QStringLiteral("Format"),QStringLiteral("Frame / revision"),QStringLiteral("Destination")});
    files_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    files_->header()->setSectionResizeMode(QHeaderView::Interactive);
    for(int col=0;col<5;++col) files_->setColumnWidth(col,col==0?150:130);
    files_->header()->setStretchLastSection(true); layout->addWidget(files_,1);
    diagnostic_=new QPlainTextEdit(this); diagnostic_->setReadOnly(true); diagnostic_->setMaximumHeight(100);
    diagnostic_->setAccessibleName(QStringLiteral("Job and selected file diagnostics")); layout->addWidget(diagnostic_);
    auto* actions=new QHBoxLayout;
    auto* copy=new QPushButton(QStringLiteral("Copy Destination"),this); copy->setEnabled(false);
    manifest_=new QPushButton(QStringLiteral("Copy Manifest Path"),this);
    auto* close=new QPushButton(QStringLiteral("Close"),this);
    for(auto* button:{copy,manifest_,close}) { button->setAutoDefault(false); actions->addWidget(button); }
    layout->addLayout(actions);
    connect(copy,&QPushButton::clicked,this,[this]{
      if(const auto* row=files_->currentItem()) QApplication::clipboard()->setText(row->text(5));
    });
    connect(manifest_,&QPushButton::clicked,this,[this]{QApplication::clipboard()->setText(manifest_path_);});
    connect(close,&QPushButton::clicked,this,&QDialog::reject);
    connect(files_,&QTreeWidget::currentItemChanged,this,[this,copy](QTreeWidgetItem* row,QTreeWidgetItem*){
      copy->setEnabled(row); diagnostic_->setPlainText(job_diagnostic_+QStringLiteral("\n")+
          (row?row->data(0,Qt::UserRole).toString():QString{}));
    });
    install_title_bar(*this,{},true);
  }
  void reject() override {
    files_->clear(); diagnostic_->clear(); heading_->clear();
    manifest_path_.clear(); job_diagnostic_.clear(); manifest_->setEnabled(false);
    QDialog::reject();
  }
  void set_summary(const application::OutputJobSummary& summary) {
    files_->clear(); diagnostic_->clear();
    heading_->setText(QStringLiteral("Snapshot · %1 · %2")
        .arg(QString::fromStdString(summary.job.text()),QString::fromStdString(summary.state)));
    job_diagnostic_=QString::fromStdString(summary.diagnostic); diagnostic_->setPlainText(job_diagnostic_);
    manifest_path_=QString::fromStdWString(summary.manifest.wstring());
    manifest_->setEnabled(!manifest_path_.isEmpty()); manifest_->setToolTip(manifest_path_);
    for(const auto& file:summary.files) {
      const auto format=file.preset.format==core::OutputFormat::png?QStringLiteral("PNG · %1-bit").arg(file.preset.bit_depth):
          file.preset.format==core::OutputFormat::jpeg?QStringLiteral("JPEG · sRGB · Q%1").arg(file.preset.jpeg_quality):
          file.preset.format==core::OutputFormat::tiff?QStringLiteral("TIFF · 16-bit"):
          file.preset.format==core::OutputFormat::svg?QStringLiteral("SVG · Vector · raster %1 ×").arg(file.preset.svg_raster_scale):
          file.preset.format==core::OutputFormat::pdf?QStringLiteral("PDF · %1%2").arg(QString::fromLatin1(core::pdf_color_mode_name(file.preset.pdf.color).data())).arg(file.preset.pdf.standard==core::PdfStandard::pdf_x4?QStringLiteral(" · PDF/X-4"):QString()):
          file.preset.format==core::OutputFormat::ffmpeg?QString::fromStdString(file.preset.ffmpeg.encoder+" · "+file.preset.ffmpeg.container):
          file.preset.format==core::OutputFormat::av1?QStringLiteral("AV1 · %1 · %2-bit SDR")
              .arg(file.preset.av1.container==core::Av1Container::mp4?QStringLiteral("MP4"):QStringLiteral("WebM")).arg(file.preset.av1.bit_depth):
          file.preset.exr_full_float?QStringLiteral("EXR · float linear sRGB"):QStringLiteral("EXR · half linear sRGB");
      auto* row=new QTreeWidgetItem(files_,{QString::fromStdString(file.name),QString::fromStdString(file.state),
          QStringLiteral("%1 × %2").arg(file.size.width).arg(file.size.height),format,
          QStringLiteral("%1 / %2").arg(file.frame).arg(file.revision),QString::fromStdWString(file.destination.wstring())});
      const auto detail=QStringLiteral("Artboard %1\nRequested: %2\nResolved: %3\n%4")
          .arg(QString::fromStdString(file.artboard.text()),QString::fromStdWString(file.requested.wstring()),
              QString::fromStdWString(file.destination.wstring()),QString::fromStdString(file.diagnostic));
      row->setData(0,Qt::UserRole,detail); row->setToolTip(0,detail); row->setToolTip(5,row->text(5));
      row->setData(0,Qt::AccessibleTextRole,row->text(0)+QStringLiteral(" · ")+row->text(1)+QStringLiteral(" · ")+detail);
    }
    for(const auto& sidecar:summary.sidecars) {
      const auto diagnostic=QString::fromStdString(sidecar.diagnostic);
      auto* row=new QTreeWidgetItem(files_,{QStringLiteral("OTIO sidecar"),QString::fromStdString(sidecar.state),{},
          QStringLiteral("OpenTimelineIO"),{},QString::fromStdWString(sidecar.destination.wstring())});
      row->setData(0,Qt::UserRole,diagnostic); row->setToolTip(0,diagnostic); row->setToolTip(5,row->text(5));
      row->setData(0,Qt::AccessibleTextRole,row->text(0)+QStringLiteral(" · ")+row->text(1)+QStringLiteral(" · ")+diagnostic);
    }
    if(files_->topLevelItemCount()) files_->setCurrentItem(files_->topLevelItem(0));
  }
 private:
  QLabel* heading_{};
  QPlainTextEdit* diagnostic_{};
  QTreeWidget* files_{};
  QPushButton* manifest_{};
  QString manifest_path_,job_diagnostic_;
};
} // namespace vecto::ui::windows
