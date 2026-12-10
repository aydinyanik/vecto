#pragma once
#include "grouped_combo_box.hpp"
#include "property_reset.hpp"
#include "../numeric_field.hpp"
#include "vecto/application/video_encoders.hpp"
#include "vecto/application/video_runtime.hpp"
#include "vecto/core/output_intent.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <array>
#include <functional>
#include <cmath>
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>
#include <thread>
#include <vector>

namespace vecto::ui::windows {
// Capability discovery never runs on the widget thread. The selected encoder is
// authored with the render configuration; its installation remains local state.
class OutputFfmpegControls final {
 public:
  // Fixed rows: PNG, JPEG, EXR, SVG, AV1, TIFF, PDF; FFmpeg encoders follow.
  static constexpr int kPdfRow = 6;
  OutputFfmpegControls(QWidget* parent,QVBoxLayout* rows,QComboBox* format,
      std::function<void(const core::FfmpegSettings&)> changed,std::function<void()> committed,
      std::function<void()> cancelled)
      : format_(format),changed_(std::move(changed)),committed_(std::move(committed)) {
    pane_=new QWidget(parent); pane_->setObjectName("OutputFfmpegSettings");
    auto* fields=new QVBoxLayout(pane_); fields->setContentsMargins(0,0,0,0); fields->setSpacing(6);
    rows->addWidget(pane_);
    auto* row=new QHBoxLayout;
    container_=new QComboBox(pane_); container_->setObjectName("OutputFfmpegContainer");
    container_->setAccessibleName(QStringLiteral("FFmpeg video container"));
    container_->addItem(QStringLiteral("NUT (.nut)"),QStringLiteral("nut")); bind_combo_default(container_,0);
    row->addWidget(new QLabel(QStringLiteral("Container"),pane_)); row->addWidget(container_,1); fields->addLayout(row);
    bitrate_=new ScrubbableDoubleSpinBox(pane_); bitrate_->setObjectName("OutputFfmpegBitrate");
    bitrate_->setFieldLabel(QStringLiteral("Bitrate")); bitrate_->setAccessibleName(QStringLiteral("FFmpeg target video bitrate"));
    bitrate_->setRange(1,1000000); bitrate_->setDecimals(0); bitrate_->QDoubleSpinBox::setDecimals(0);
    bitrate_->setSingleStep(1); bitrate_->setScrubStep(1); bitrate_->setScrubModifierSteps(1,10);
    bitrate_->setDefaultValue(4000); bitrate_->setValue(4000); bitrate_->setSuffix(QStringLiteral(" kb/s"));
    bitrate_->setToolTip(QStringLiteral("Target bitrate for compressed video. Lossless and raw encoders choose their own size."));
    fields->addWidget(bitrate_);
    pane_->setToolTip(QStringLiteral("Uses the FFmpeg installation selected in Settings > Video. SDR, opaque frames; FPS and range come from this render configuration. Hardware encoders require compatible drivers and software-frame input."));
    QObject::connect(container_,qOverload<int>(&QComboBox::currentIndexChanged),pane_,[this](int) {
      value_.ffmpeg.container=container_->currentData().toString().toStdString(); changed_(value_.ffmpeg); committed_();
    });
    QObject::connect(bitrate_,qOverload<double>(&QDoubleSpinBox::valueChanged),pane_,[this](double value) {
      value_.ffmpeg.bitrate_kbps=static_cast<std::uint32_t>(std::lround(value)); changed_(value_.ffmpeg);
    });
    QObject::connect(bitrate_,&QDoubleSpinBox::editingFinished,pane_,[this]{committed_();});
    bitrate_->setEditingCanceledCallback(std::move(cancelled));
    set_value(value_);
  }
  void set_value(const core::RasterExportPreset& value) {
    value_=value;
    const QSignalBlocker format(format_),container(container_),bitrate(bitrate_);
    if(value.format==core::OutputFormat::ffmpeg) {
      auto row=format_->findData(QString::fromStdString(value.ffmpeg.encoder));
      if(row<0) {
        format_->addItem(QString::fromStdString(value.ffmpeg.encoder)+QStringLiteral(" · Unavailable"),QString::fromStdString(value.ffmpeg.encoder));
        row=format_->count()-1;
        if(!value.ffmpeg.codec.empty()) format_->setItemData(row,codec_path(value.ffmpeg.codec),GroupedComboBox::group_role);
      }
      format_->setCurrentIndex(row);
    } else format_->setCurrentIndex(value.format==core::OutputFormat::pdf ? kPdfRow : static_cast<int>(value.format));
    container_->clear();
    for(const auto& name:application::video_encoder_containers(catalog_,value.ffmpeg.codec))
      container_->addItem(container_label(name),QString::fromStdString(name));
    auto row=container_->findData(QString::fromStdString(value.ffmpeg.container));
    if(row<0) {
      container_->addItem(container_label(value.ffmpeg.container)+QStringLiteral(" · Unavailable"),QString::fromStdString(value.ffmpeg.container));
      row=container_->count()-1;
    }
    container_->setCurrentIndex(row); bitrate_->setValue(value.ffmpeg.bitrate_kbps);
    const auto& codec=value.ffmpeg.codec;
    bitrate_->setEnabled(codec!="rawvideo" && codec!="ffv1" && codec!="huffyuv" && codec!="utvideo");
    pane_->setVisible(value.format==core::OutputFormat::ffmpeg);
  }
  [[nodiscard]] core::RasterExportPreset selected(int row,core::RasterExportPreset value) const {
    if(row<0) return value;
    if(row<kPdfRow) { value.format=static_cast<core::OutputFormat>(row); return value; }
    if(row==kPdfRow) { value.format=core::OutputFormat::pdf; return value; }
    const auto name=format_->itemData(row).toString().toStdString();
    const auto encoder=std::ranges::find(catalog_.encoders,name,&application::VideoEncoder::name);
    if(encoder==catalog_.encoders.end()) return value;
    const bool changed=value.format!=core::OutputFormat::ffmpeg || value.ffmpeg.codec!=encoder->codec;
    value.format=core::OutputFormat::ffmpeg; value.ffmpeg.encoder=name; value.ffmpeg.codec=encoder->codec;
    const auto containers=application::video_encoder_containers(catalog_,encoder->codec);
    if(!containers.empty() && (changed || std::ranges::find(containers,value.ffmpeg.container)==containers.end())) value.ffmpeg.container=containers.front();
    return value;
  }
  [[nodiscard]] std::string error(const core::RasterExportPreset& value) const {
    if(!core::video_output_format(value.format)) return {};
    if(loading_) return "Reading video encoders from the selected FFmpeg installation…";
    if(!error_.empty()) return error_;
    const auto& name=value.format==core::OutputFormat::av1?std::string("libaom-av1"):value.ffmpeg.encoder;
    const auto encoder=std::ranges::find(catalog_.encoders,name,&application::VideoEncoder::name);
    if(encoder==catalog_.encoders.end()) return "The selected FFmpeg installation does not provide "+name;
    const auto containers=application::video_encoder_containers(catalog_,encoder->codec);
    const auto container=value.format==core::OutputFormat::av1?(value.av1.container==core::Av1Container::mp4?"mp4":"webm"):value.ffmpeg.container;
    if(std::ranges::find(containers,container)==containers.end()) return "This video container is unavailable in the selected FFmpeg installation";
    return {};
  }
  void setEnabled(bool value) { pane_->setEnabled(value); }
  void poll() {
    const auto executable=application::video_executable("ffmpeg");
    if(executable!=executable_) {
      worker_.request_stop(); worker_=std::jthread{};
      executable_=executable; loading_=true; error_.clear(); catalog_={};
      { std::lock_guard lock(mutex_); pending_.reset(); }
      rebuild();
      worker_=std::jthread([this,executable](std::stop_token stop) {
        Result result;
        try { result.catalog=application::discover_video_encoders(executable,stop); }
        catch(const std::exception& e) { result.error=e.what(); }
        if(!stop.stop_requested()) { std::lock_guard lock(mutex_); pending_=std::move(result); }
      });
    }
    std::optional<Result> ready;
    { std::lock_guard lock(mutex_); ready=std::move(pending_); pending_.reset(); }
    if(ready) { catalog_=std::move(ready->catalog); error_=std::move(ready->error); loading_=false; rebuild(); }
  }
 private:
  // Use-case menus keep the 100+ FFmpeg encoders browsable; unlisted codecs go to Legacy & Other.
  static constexpr std::array<std::pair<const char*,std::string_view>,4> categories{{
    {"Delivery"," h264 hevc av1 vvc vp8 vp9 mpeg4 mpeg2video theora "},
    {"Editing & Intermediate"," prores dnxhd cfhd hap dxv speedhq apv mjpeg dvvideo "},
    {"Lossless & Uncompressed"," ffv1 ffvhuff huffyuv utvideo magicyuv qtrle rawvideo v210 v308 v408 v410 r210 r10k "
        "y41p yuv4 ayuv avrp avui bitpacked zlib zmbv "},
    {"Image & Animation"," png apng gif webp jpegxl jpegxl_anim jpeg2000 jpegls ljpeg tiff exr dpx bmp targa sgi pam pbm "
        "pgm pgmyuv ppm pfm phm pcx qoi sunrast xbm xwd wbmp fits hdr alias_pix vbn "},
  }};
  static std::size_t codec_category(const std::string& codec) {
    const auto padded=" "+codec+" ";
    for(std::size_t i=0;i<categories.size();++i) if(categories[i].second.find(padded)!=std::string_view::npos) return i;
    return categories.size();
  }
  static QStringList codec_path(const std::string& codec) {
    const auto category=codec_category(codec);
    return {category<categories.size()?QString::fromLatin1(categories[category].first):QStringLiteral("Legacy & Other"),
        QString::fromStdString(codec).toUpper()};
  }
  static QString container_label(const std::string& name) {
    return QString::fromStdString(name).toUpper()+QStringLiteral(" (.%1)").arg(QString::fromStdString(name=="matroska"?"mkv":name));
  }
  void rebuild() {
    const QSignalBlocker block(format_);
    while(format_->count()>kPdfRow+1) format_->removeItem(format_->count()-1);
    const bool av1=std::ranges::any_of(catalog_.encoders,[](const auto& e){return e.name=="libaom-av1";});
    format_->setItemText(4,av1?QStringLiteral("AV1 · libaom-av1"):QStringLiteral("AV1 · libaom-av1 · Unavailable"));
    // vnull and wrapped_avframe write no playable video file.
    std::vector<const application::VideoEncoder*> encoders;
    for(const auto& encoder:catalog_.encoders)
      if(encoder.name!="libaom-av1" && encoder.codec!="vnull" && encoder.codec!="wrapped_avframe"
          && !application::video_encoder_containers(catalog_,encoder.codec).empty()) encoders.push_back(&encoder);
    std::ranges::stable_sort(encoders,{},[](const auto* encoder){return std::pair{codec_category(encoder->codec),encoder->codec};});
    for(const auto* encoder:encoders) {
      const auto codec=QString::fromStdString(encoder->codec).toUpper(),name=QString::fromStdString(encoder->name);
      format_->addItem(codec+QStringLiteral(" · ")+name,name);
      const auto row=format_->count()-1;
      format_->setItemData(row,QString::fromStdString(encoder->description),Qt::ToolTipRole);
      format_->setItemData(row,codec_path(encoder->codec),GroupedComboBox::group_role);
      format_->setItemData(row,name,GroupedComboBox::menu_text_role);
    }
    format_->setToolTip(QStringLiteral("Video encoders come from Settings > Video. Only encoding capabilities are listed; decoder-only codecs cannot export."));
    format_->setProperty("ffmpegCatalogReady",!loading_ && error_.empty());
    set_value(value_);
  }
  struct Result { application::VideoEncoderCatalog catalog; std::string error; };
  QWidget* pane_{};
  QComboBox *format_{},*container_{};
  ScrubbableDoubleSpinBox* bitrate_{};
  core::RasterExportPreset value_;
  application::VideoEncoderCatalog catalog_;
  std::filesystem::path executable_;
  bool loading_{true};
  std::string error_;
  std::function<void(const core::FfmpegSettings&)> changed_;
  std::function<void()> committed_;
  std::mutex mutex_;
  std::optional<Result> pending_;
  std::jthread worker_;
};
} // namespace vecto::ui::windows
