  const auto* branch_sources = root.member("fx_branch_sources");
  if (!expect_kind(branch_sources, Json::Kind::array, "FX branch sources", error) || branch_sources->array.size() > 100000)
    return invalid("Invalid FX branch sources");
  for (const auto& json : branch_sources->array) {
    FxBranchSource source;
    if (!read_string(json,"id",source.id,error) || !read_string(json,"owner",source.owner,error) ||
        !read_string(json,"definition",source.definition,error) || !read_string(json,"group",source.group,error) ||
        !is_uuid_v7(source.id.text()) || !is_uuid_v7(source.owner.text()) || !is_uuid_v7(source.definition.text()) ||
        !is_uuid_v7(source.group.text()) || !identities.insert(source.id.text()).second)
      return invalid("Invalid or duplicate FX branch source");
    decoded.fx_branch_sources_.push_back(std::move(source));
  }
  if (const auto* organization = root.member("reference_organization")) {
    const auto* folders = organization->member("folders");
    const auto* placements = organization->member("placements");
    if (!expect_kind(organization, Json::Kind::object, "reference organization", error) ||
        !expect_kind(folders, Json::Kind::array, "reference folders", error) || folders->array.size() > 4096 ||
        !expect_kind(placements, Json::Kind::array, "reference placements", error) || placements->array.size() > 100000)
      return invalid("Invalid reference organization");
    const auto read_index = [&](const Json& json, std::string_view key, std::uint32_t& out, double maximum) {
      double value{};
      if (!read_number(json, key, value, error) || !is_finite(value) || value < 0 || value > maximum || std::floor(value) != value) return false;
      out = static_cast<std::uint32_t>(value); return true;
    };
    for (const auto& json : folders->array) {
      ReferenceFolder folder; std::string parent;
      if (!read_string(json, "id", folder.id, error) || !read_string(json, "parent", parent, error) ||
          !read_string(json, "name", folder.name, error) || !read_index(json, "color", folder.color, 0xffffff) ||
          !read_index(json, "order", folder.order, 200000)) return invalid("Invalid reference folder");
      if (!parent.empty()) folder.parent = Uuid{std::move(parent)};
      decoded.reference_organization_->folders.push_back(std::move(folder));
    }
    for (const auto& json : placements->array) {
      ReferencePlacement item; std::string folder; std::uint32_t kind{};
      if (!read_string(json, "owner", item.use.owner, error) || !read_index(json, "kind", kind, 6) ||
          !read_string(json, "slot", item.use.slot, error) || !read_string(json, "style", item.use.font_style, error) ||
          !read_string(json, "folder", folder, error) || !read_index(json, "order", item.order, 200000))
        return invalid("Invalid reference placement");
      item.use.kind = static_cast<ReferenceKind>(kind);
      if (!folder.empty()) item.folder = Uuid{std::move(folder)};
      decoded.reference_organization_->placements.push_back(std::move(item));
    }
    if (!valid_reference_organization(*decoded.reference_organization_)) return invalid("Invalid reference folder hierarchy");
  }
