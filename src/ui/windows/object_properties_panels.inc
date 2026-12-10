// Shared Basic/Transform/Appearance editors live outside this host. Object pages
// are created on demand and retained by type and compatible property schema.
class ObjectPropertiesControls final : public QWidget {
 public:
  ObjectPropertiesControls(core::EditorServices& editor, std::function<void()> changed,
                           std::function<void()> preview,
                           std::function<void(QString)> failed,
                           std::function<void(core::Uuid)> pick_blend_spine,
                           std::function<void()> add_rig_chain,
                           QWidget* parent = nullptr);
  std::function<void(std::vector<core::Uuid>, bool)> pick_dimension;
  void refresh(QJsonObject* section_timings = nullptr,
                bool position_tangent_preview = false, bool node_tool_active = false);

 private:
  struct CachedPanel {
    std::string key;
    ObjectTypePropertiesPanel* panel{};
    std::uint64_t used{};
  };
  core::EditorServices& editor_;
  PointIdentityControls* point_ids_{};
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  std::function<void(core::Uuid)> pick_blend_spine_;
  std::function<void()> add_rig_chain_;  // Objects › Rig › Add IK (direct or canvas pick)
  QVBoxLayout* layout_{};
  ObjectTypePropertiesPanel* active_{};
  std::vector<CachedPanel> panels_;
  std::uint64_t clock_{};
};
