  const auto& organization = *document.reference_organization_;
  stream << ",\n  \"reference_organization\": {\"folders\":[";
  bool first_folder = true;
  for (const auto& folder : organization.folders) {
    if (!first_folder) stream << ',';
    first_folder = false;
    stream << "{\"id\":\"" << escaped(folder.id.text()) << "\",\"parent\":\""
           << escaped(folder.parent ? folder.parent->text() : "") << "\",\"name\":\"" << escaped(folder.name)
           << "\",\"color\":" << folder.color << ",\"order\":" << folder.order << '}';
  }
  stream << "],\"placements\":[";
  bool first_placement = true;
  for (const auto& item : organization.placements) {
    if (!first_placement) stream << ',';
    first_placement = false;
    stream << "{\"owner\":\"" << escaped(item.use.owner.text()) << "\",\"kind\":" << static_cast<int>(item.use.kind)
           << ",\"slot\":\"" << escaped(item.use.slot) << "\",\"style\":\"" << escaped(item.use.font_style)
           << "\",\"folder\":\"" << escaped(item.folder ? item.folder->text() : "") << "\",\"order\":" << item.order << '}';
  }
  stream << "]}";
  stream << ",\"fx_branch_sources\":[";
  bool first_branch = true;
  for (const auto& source : document.fx_branch_sources()) {
    if (!first_branch) stream << ',';
    first_branch = false;
    stream << "{\"id\":\"" << escaped(source.id.text()) << "\",\"owner\":\"" << escaped(source.owner.text())
           << "\",\"definition\":\"" << escaped(source.definition.text()) << "\",\"group\":\"" << escaped(source.group.text()) << "\"}";
  }
  stream << ']';
