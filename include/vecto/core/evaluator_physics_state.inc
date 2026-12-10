  bool physics_pending_{};
  std::vector<PhysicsMotorState> physics_motors_;
  std::vector<PhysicsConstraintState> physics_constraints_;
  std::vector<PhysicsFluidFrame> physics_fluids_;
  std::shared_ptr<const std::vector<ParticleFrame>> physics_particles_;
  std::optional<double> physics_particle_frame_;
  std::vector<PhysicsMeshPreview> physics_meshes_;
  std::unordered_map<Uuid, double> physics_masses_;
  std::shared_ptr<PhysicsWorker> physics_simulation_;
  std::shared_ptr<CollisionProxyCache> physics_proxy_cache_;
  std::shared_ptr<class ParticleDefinitionCache> physics_particle_cache_;
  std::shared_ptr<const std::vector<PhysicsDefinition>> physics_definitions_;
  // Authored source the definitions were compiled from. Cached playback frames
  // return before the animation source revision advances; this key does not.
  std::string physics_definitions_document_;
  std::uint64_t physics_definitions_revision_{};
  // Reconstructed liquid surfaces (metric space) by simulation sample and every
  // display input, so scrubbing and replaying simulated frames skip rebuilding.
  struct FluidSurfaceKey final {
    Uuid owner;
    const void* worlds{};
    std::int64_t first{}, last{};
    double blend{}, smoothing{}, tolerance{}, width{}, height{}, units{}, weight{1}, grain_scale{1};
    bool operator==(const FluidSurfaceKey&) const = default;
  };
  std::deque<std::pair<FluidSurfaceKey, std::shared_ptr<const CanonicalPath>>> fluid_surfaces_;
  std::size_t fluid_surface_bytes_{};
  // Data Gradient channel grids (metric space) by simulation sample and grid inputs.
  struct FluidDataKey final {
    Uuid owner;
    const void* worlds{};
    std::int64_t first{}, last{};
    double blend{}, width{}, height{}, units{}, cell_size{}, detail{}, smoothing{};
    bool operator==(const FluidDataKey&) const = default;
  };
  std::deque<std::pair<FluidDataKey, std::pair<std::shared_ptr<const DataGradientGrid>, AffineTransform>>> fluid_data_grids_;
  std::size_t fluid_data_bytes_{};
  std::string physics_definition_warning_;
