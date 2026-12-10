#pragma once
#include "property_reset.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/av1_settings.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QLabel>
#include <functional>
#include <cmath>
#include <vector>

namespace vecto::ui::windows {
// Composition of the shared property controls; edits belong to the panel draft.
class OutputAv1Controls final {
 public:
  OutputAv1Controls(QWidget* parent,QVBoxLayout* rows,
      std::function<void(const core::Av1Settings&)> changed,std::function<void()> committed,
      std::function<void()> cancelled)
      : changed_(std::move(changed)),committed_(std::move(committed)),cancelled_(std::move(cancelled)) {
    pane_=new QWidget(parent); pane_->setObjectName("OutputAv1Settings");
    rows_=new QVBoxLayout(pane_); rows_->setContentsMargins(0,0,0,0); rows_->setSpacing(6);
    rows->addWidget(pane_);
    combo("Container","OutputAv1Container",&core::Av1Settings::container,{"WebM (.webm)","MP4 (.mp4)"});
    combo("Rate control","OutputAv1RateControl",&core::Av1Settings::rate_control,
        {"Constant quality","Variable bitrate","Constant bitrate","Lossless YUV"});
    quality_=number("Quality (CRF)","OutputAv1Quality",&core::Av1Settings::quality,0,63,
        "Lower values improve quality and increase size. 0 is best; 63 is smallest.");
    bitrate_=number("Bitrate","OutputAv1Bitrate",&core::Av1Settings::bitrate_kbps,1,1000000,
        "Target video bitrate. Variable mode may vary around the target; constant mode uses a two-second rate buffer.");
    bitrate_->setSuffix(QStringLiteral(" kb/s"));
    number("Speed","OutputAv1Speed",&core::Av1Settings::speed,0,8,
        "libaom AV1: 0 is slowest / best compression; 8 is fastest. This changes encoding effort, not playback speed.");
    combo("Bit depth","OutputAv1BitDepth",&core::Av1Settings::bit_depth,{"8-bit","10-bit","12-bit"},{8,10,12});
    combo("Chroma","OutputAv1Chroma",&core::Av1Settings::chroma,{"4:2:0","4:2:2","4:4:4"});
    number("Keyframe interval","OutputAv1KeyframeInterval",&core::Av1Settings::keyframe_interval,1,10000,
        "Maximum distance between keyframes in encoded frames; 1 makes every frame a keyframe.");
    number("Lookahead","OutputAv1Lookahead",&core::Av1Settings::lookahead,0,35,
        "Frames buffered by the encoder for compression decisions. Larger values require more memory.");
    combo("Tune","OutputAv1Tune",&core::Av1Settings::tune,{"PSNR","SSIM"});
    aq_=combo("Adaptive quantization","OutputAv1AdaptiveQuantization",&core::Av1Settings::adaptive_quantization,
        {"Off","Variance","Complexity","Cyclic refresh"});
    number("Tile columns (log₂)","OutputAv1TileColumns",&core::Av1Settings::tile_columns,0,6,
        "0 = 1 column, 1 = 2, 2 = 4, etc. More tiles allow parallel work but reduce compression. Must fit the frame.");
    number("Tile rows (log₂)","OutputAv1TileRows",&core::Av1Settings::tile_rows,0,6,
        "0 = 1 row, 1 = 2, 2 = 4, etc. At most 512 tiles total; each tile must fit the frame.");
    number("Threads","OutputAv1Threads",&core::Av1Settings::threads,0,256,
        "0 uses all detected logical CPUs (up to libaom's 256-thread limit). A positive value sets an explicit limit.");
    check("Row multithreading","OutputAv1RowMultithreading",&core::Av1Settings::row_multithreading);
    check("Error resilient","OutputAv1ErrorResilient",&core::Av1Settings::error_resilient);
    pane_->setToolTip(QStringLiteral("AV1 · libaom · SDR video. FPS and frame range come from this render configuration. MP4 supports editorial Opus audio. Lossless applies to converted YUV, not original RGB; AV1 has no alpha channel."));
    refresh();
  }
  void set_value(const core::Av1Settings& value) {
    value_=value; for(const auto& update:updates_) update(); refresh();
  }
  void setVisible(bool visible) { pane_->setVisible(visible); }
  void setEnabled(bool enabled) { pane_->setEnabled(enabled); }
 private:
  void refresh() {
    quality_->setEnabled(value_.rate_control==core::Av1RateControl::constant_quality);
    bitrate_->setEnabled(value_.rate_control==core::Av1RateControl::variable_bitrate ||
        value_.rate_control==core::Av1RateControl::constant_bitrate);
    aq_->setEnabled(value_.rate_control!=core::Av1RateControl::lossless);
  }
  ScrubbableDoubleSpinBox* number(const char* label,const char* name,std::uint32_t core::Av1Settings::* member,
      unsigned low,unsigned high,const char* tooltip) {
    auto* field=new ScrubbableDoubleSpinBox(pane_); field->setObjectName(name);
    field->setFieldLabel(QString::fromUtf8(label)); field->setAccessibleName(QStringLiteral("AV1 ")+QString::fromUtf8(label));
    field->setRange(low,high); field->setDecimals(0); field->QDoubleSpinBox::setDecimals(0);
    field->setSingleStep(1); field->setScrubStep(1); field->setScrubModifierSteps(1,10);
    field->setDefaultValue(core::Av1Settings{}.*member); field->setValue(value_.*member);
    field->setToolTip(QString::fromUtf8(tooltip)); rows_->addWidget(field);
    updates_.push_back([this,field,member] { const QSignalBlocker block(field); field->setValue(value_.*member); });
    QObject::connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),pane_,[this,member](double value) {
      value_.*member=static_cast<std::uint32_t>(std::lround(value)); changed_(value_);
    });
    QObject::connect(field,&QDoubleSpinBox::editingFinished,pane_,[this]{committed_();});
    field->setEditingCanceledCallback([this]{cancelled_();});
    return field;
  }
  template<class T> QComboBox* combo(const char* label,const char* name,T core::Av1Settings::* member,
      const QStringList& options,std::vector<int> values={}) {
    auto* row=new QHBoxLayout; auto* field=new QComboBox(pane_); field->setObjectName(name);
    field->setAccessibleName(QStringLiteral("AV1 ")+QString::fromUtf8(label));
    for(int i=0;i<options.size();++i) field->addItem(options[i],values.empty()?i:values[i]);
    const int initial=field->findData(static_cast<int>(value_.*member));
    field->setCurrentIndex(initial); bind_combo_default(field,initial);
    row->addWidget(new QLabel(QString::fromUtf8(label),pane_)); row->addWidget(field,1); rows_->addLayout(row);
    updates_.push_back([this,field,member] { const QSignalBlocker block(field); field->setCurrentIndex(field->findData(static_cast<int>(value_.*member))); });
    QObject::connect(field,qOverload<int>(&QComboBox::currentIndexChanged),pane_,[this,field,member](int) {
      value_.*member=static_cast<T>(field->currentData().toInt()); refresh(); changed_(value_); committed_();
    });
    return field;
  }
  void check(const char* label,const char* name,bool core::Av1Settings::* member) {
    auto* field=new QCheckBox(QString::fromUtf8(label),pane_); field->setObjectName(name);
    field->setAccessibleName(QStringLiteral("AV1 ")+QString::fromUtf8(label));
    field->setChecked(value_.*member); bind_check_default(field,core::Av1Settings{}.*member); rows_->addWidget(field);
    updates_.push_back([this,field,member] { const QSignalBlocker block(field); field->setChecked(value_.*member); });
    QObject::connect(field,&QCheckBox::toggled,pane_,[this,member](bool value) {
      value_.*member=value; changed_(value_); committed_();
    });
  }
  QWidget* pane_{};
  QVBoxLayout* rows_{};
  ScrubbableDoubleSpinBox *quality_{},*bitrate_{};
  QComboBox* aq_{};
  core::Av1Settings value_;
  std::vector<std::function<void()>> updates_;
  std::function<void(const core::Av1Settings&)> changed_;
  std::function<void()> committed_,cancelled_;
};
} // namespace vecto::ui::windows
