  // Bone / IK section (bone_controls.cpp). Numbers use the shared fields_.
  struct BoneToggle {
    std::string id;
    MixedStateCheckBox* field{};
    AnimationKeyButton* key{};
  };
  std::vector<BoneToggle> bone_toggles_;
  RigBoneInfluenceControls* bone_influence_{};
  void setup_bone_controls(QWidget* parent, QVBoxLayout* layout);
  std::size_t refresh_bone_controls(const std::vector<core::PropertyDescriptor>& descriptors);
