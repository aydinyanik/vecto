void setup_blend_controls(QWidget* properties, QVBoxLayout* layout);

std::size_t refresh_blend_controls(
    const std::vector<core::PropertyDescriptor>& descriptors,
    bool blend_selected);
