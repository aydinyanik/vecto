namespace vecto::ui::windows {
namespace {

inline std::int32_t point_cloud_gesture_seed(const core::Uuid& id) noexcept {
  std::uint32_t hash = 0x811c9dc5u;
  for (const unsigned char character : id.text()) {
    hash ^= character;
    hash *= 0x01000193u;
  }
  return static_cast<std::int32_t>(hash & 0x7fffffffU);
}

inline QString point_cloud_brush_label(core::PointCloudBrushMode mode) {
  switch (mode) {
    case core::PointCloudBrushMode::place: return QStringLiteral("Place Point");
    case core::PointCloudBrushMode::spray: return QStringLiteral("Spray Point Cloud");
    case core::PointCloudBrushMode::draw: return QStringLiteral("Draw Point Cloud");
    case core::PointCloudBrushMode::grab: return QStringLiteral("Grab Point Cloud");
    case core::PointCloudBrushMode::erase: return QStringLiteral("Erase Point Cloud");
    case core::PointCloudBrushMode::relax: return QStringLiteral("Relax Point Cloud");
    case core::PointCloudBrushMode::orient: return QStringLiteral("Orient Point Cloud");
    case core::PointCloudBrushMode::value: return QStringLiteral("Paint Point Value");
  }
  return QStringLiteral("Edit Point Cloud");
}

}  // namespace





















}  // namespace vecto::ui::windows
