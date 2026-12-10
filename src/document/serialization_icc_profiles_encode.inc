// ICC-004 saved proof setup; omitted while it is the default (no profile chosen).
void write_proof_setup(std::ostream& stream, const ProofSetup& proof) {
  static constexpr const char* intents[]{"perceptual", "relative_colorimetric", "saturation",
                                         "absolute_colorimetric"};
  if (proof == ProofSetup{}) return;
  stream << ",\n  \"proof_setup\": {\"profile\":\"" << (proof.profile ? "icc:" + proof.profile->sha256 : std::string())
         << "\",\"intent\":\"" << intents[static_cast<int>(proof.intent)] << "\",\"simulate_paper\":"
         << (proof.simulate_paper ? "true" : "false") << ",\"simulate_ink\":" << (proof.simulate_ink ? "true" : "false")
         << '}';
}
// Writes each distinct ICC profile resource once (artboards, stored render settings,
// the ICC-004 proof setup and the ICC-008 document CMYK profile reference it as
// "icc:<sha256>"), then the proof setup and CMYK profile. A missing resource
// (digest without bytes) keeps its reference only.
void write_icc_profiles(std::ostream& stream, const std::vector<ArtboardIntent>& artboards,
                        const ProofSetup& proof, const IccProfileRef& cmyk) {
  std::map<std::string, const IccProfileResource*> unique;
  const auto add = [&](const ArtboardSettings& settings) {
    if (settings.output_icc && !settings.output_icc->bytes.empty()) unique.emplace(settings.output_icc->sha256, settings.output_icc.resource.get());
  };
  for (const auto& artboard : artboards) {
    add(artboard.settings);
    for (const auto& setting : artboard.render_settings) if (setting.inactive) add(setting.inactive->settings);
  }
  if (proof.profile && !proof.profile->bytes.empty())
    unique.emplace(proof.profile->sha256, proof.profile.resource.get());
  if (cmyk && !cmyk->bytes.empty()) unique.emplace(cmyk->sha256, cmyk.resource.get());
  write_proof_setup(stream, proof);
  if (cmyk) stream << ",\n  \"cmyk_profile\": \"icc:" << cmyk->sha256 << '"';
  if (unique.empty()) return;
  stream << ",\n  \"icc_profiles\": [";
  bool first = true;
  for (const auto& [digest, resource] : unique) {
    stream << (first ? "\n" : ",\n") << "    {\"sha256\":\"" << digest << "\",\"description\":\""
           << escaped(resource->description) << "\",\"bytes\":\"" << icc_bytes_base64(resource->bytes) << "\"}";
    first = false;
  }
  stream << "\n  ]";
}
