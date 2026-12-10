QWidget* pixel_sort_{};
QWidget* pixel_sort_polar_{};
MixedStateCheckBox* pixel_sort_invert_{};
std::vector<EffectNumber> pixel_sort_numbers_;
std::vector<std::pair<std::string_view, QWidget*>> pixel_sort_rows_;
std::vector<std::function<void()>> pixel_sort_combo_refresh_;
void setup_pixel_sort(QVBoxLayout* root);
void refresh_pixel_sort();
