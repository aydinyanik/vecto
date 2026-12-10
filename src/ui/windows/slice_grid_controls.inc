std::vector<AnimationKeyButton*> grid_keys_;

void setup_grid_controls(QWidget* properties, QVBoxLayout* layout);

std::size_t refresh_grid_controls(
    const std::vector<core::PropertyDescriptor>& descriptors);
