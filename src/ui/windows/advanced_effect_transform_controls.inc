// Retained controls using the common FX gesture, animation and Fields adapters.
struct TransformNumber final {
  vecto::ui::ScrubbableDoubleSpinBox* control;
  double core::RasterTransformSettings::* member;
  std::optional<double> core::RasterTransformPatch::* patch;
  double scale;
};
QWidget* transform_controls_{};
MixedStateCheckBox* transform_link_{};
MixedStateCheckBox* transform_wrap_{};
MixedStateCheckBox* transform_anti_alias_{};
QComboBox* transform_edge_{};
QComboBox* transform_resampling_{};
std::vector<TransformNumber> transform_numbers_;

QWidget* transform_number(const char* name,const char* label,
    double core::RasterTransformSettings::* member,std::optional<double> core::RasterTransformPatch::* patch,
    double low,double high,double scale=1.);

void setup_transform(QVBoxLayout* root);

void refresh_transform();
