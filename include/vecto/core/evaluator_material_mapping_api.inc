// Shared disposable material transport; included inside vecto::core.
[[nodiscard]] bool material_transport_eligible(
    const FillMaterialIntent& material) noexcept;
// Retain the output-frame rebase separately so paint-only refresh can apply
// updated authored material values without discarding the transported map.
[[nodiscard]] bool rebase_untransported_material(
    FillMaterialIntent& material, Rect mapping_bounds,
    AffineTransform source_to_output,
    AffineTransform* accumulated_rebase = nullptr) noexcept;
[[nodiscard]] std::shared_ptr<const MaterialParameterMesh>
make_material_parameter_mesh(
    Rect local_domain, const std::function<DeformerPointMapResult(Point)>& map,
    const MaterialMeshOptions& options = {});
[[nodiscard]] std::shared_ptr<const MaterialParameterMesh>
transport_material_parameter_mesh(
    const MaterialParameterMesh& input,
    const std::function<DeformerPointMapResult(Point)>& map,
    const MaterialMeshOptions& options = {});
