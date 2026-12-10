  void reset_physics();
  [[nodiscard]] const std::vector<PhysicsDefinition>& physics_definitions() const;
  // Null when no simulation was defined; the definitions themselves are immutable.
  [[nodiscard]] const std::shared_ptr<const std::vector<PhysicsDefinition>>& shared_physics_definitions() const noexcept {
    return physics_definitions_;
  }
  [[nodiscard]] bool physics_pending() const noexcept { return physics_pending_; }
  // The last frame sampled an Optical Flow Field whose analysis has not reached it yet.
  [[nodiscard]] bool optical_flow_pending() const noexcept { return optical_flow_pending_.value; }
  // True when no simulation is active or the frame's result is already retained.
  [[nodiscard]] bool physics_cached(double frame) const;
  [[nodiscard]] const std::vector<PhysicsMeshPreview>& physics_meshes() const noexcept { return physics_meshes_; }
  [[nodiscard]] const std::vector<PhysicsMotorState>& physics_motors() const noexcept { return physics_motors_; }
  [[nodiscard]] const std::vector<PhysicsConstraintState>& physics_constraints() const noexcept { return physics_constraints_; }
  [[nodiscard]] std::optional<AffineTransform> physics_clone_pose(const Uuid& id) const {
    const auto at=physics_clone_poses_.find(id.text());return at==physics_clone_poses_.end()?std::nullopt:std::optional{at->second};
  }
  [[nodiscard]] const std::unordered_map<std::string, AffineTransform>& physics_clone_poses() const noexcept {
    return physics_clone_poses_;
  }
  [[nodiscard]] const std::unordered_map<Uuid, double>& physics_masses() const noexcept { return physics_masses_; }
  [[nodiscard]] std::optional<double> physics_mass(const Uuid& owner) const {
    const auto found = physics_masses_.find(owner);
    return found == physics_masses_.end() ? std::nullopt : std::optional{found->second};
  }
