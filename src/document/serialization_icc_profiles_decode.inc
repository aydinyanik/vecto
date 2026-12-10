// ICC profile resource table ("icc_profiles"), read before artboards so that
// artboard settings can resolve "icc:<sha256>" references. Identity is checked
// again by the ICC adapter wherever a resource is used; a mismatch is unresolved.
// An entry whose bytes cannot be loaded is skipped, so its references decode as
// unresolved digests instead of rejecting the document.
using IccProfileTable = std::map<std::string, IccProfileRef>;
thread_local const IccProfileTable* active_icc_profiles{};
struct IccProfileScope final {
  explicit IccProfileScope(const IccProfileTable& table) : previous(active_icc_profiles) {
    active_icc_profiles = &table;
  }
  ~IccProfileScope() { active_icc_profiles = previous; }
  IccProfileScope(const IccProfileScope&) = delete;
  IccProfileScope& operator=(const IccProfileScope&) = delete;
  const IccProfileTable* previous;
};
bool read_icc_profiles(const Json& root, IccProfileTable& table, std::string& error) {
  const auto* list = root.member("icc_profiles");
  if (!list) return true;
  if (!expect_kind(list, Json::Kind::array, "icc_profiles", error) || list->array.size() > 256) return false;
  for (const auto& item : list->array) {
    auto resource = std::make_shared<IccProfileResource>();
    std::string data;
    if (item.kind != Json::Kind::object || !read_string(item, "sha256", resource->sha256, error) ||
        !read_string(item, "description", resource->description, error) ||
        !read_string(item, "bytes", data, error)) return false;
    auto bytes = icc_bytes_from_base64(data);
    if (bytes) resource->bytes = std::move(*bytes);
    IccProfileRef ref{std::move(resource)};
    if (!valid_icc_digest(ref->sha256) || table.contains(ref->sha256)) {
      error = "Invalid or duplicate ICC profile resource";
      return false;
    }
    if (valid_icc_profile_ref(ref)) table.emplace(ref->sha256, std::move(ref));
  }
  return true;
}
// "icc:<sha256>" -> the document's resource, or an unresolved digest-only
// reference (no bytes) when the table lacks it.
IccProfileRef resolved_icc_profile(std::string_view reference) {
  const auto digest = reference.starts_with("icc:") ? reference.substr(4) : reference;
  if (active_icc_profiles) {
    const auto found = active_icc_profiles->find(std::string(digest));
    if (found != active_icc_profiles->end()) return found->second;
  }
  auto missing = std::make_shared<IccProfileResource>();
  missing->sha256 = std::string(digest);
  return IccProfileRef{std::move(missing)};
}
// ICC-004 saved proof setup. A reference absent from the resource table is kept
// as a digest without bytes (visibly unresolved), not a document rejection: proof
// setup is view configuration and never blocks opening the artwork.
// ICC-008 document CMYK profile; a reference absent from the table stays an
// unresolved digest, and CMYK colors then use the uncalibrated fallback.
bool read_cmyk_profile(const Json& root, IccProfileRef& profile, std::string& error) {
  if (!root.member("cmyk_profile")) return true;
  std::string reference;
  if (!read_string(root, "cmyk_profile", reference, error)) return false;
  profile = resolved_icc_profile(reference);
  if (!valid_icc_reference(profile)) { error = "Invalid CMYK profile reference"; return false; }
  return true;
}
bool read_proof_setup(const Json& root, ProofSetup& proof, std::string& error) {
  const auto* object = root.member("proof_setup");
  if (!object) return true;
  static constexpr std::string_view intents[]{"perceptual", "relative_colorimetric", "saturation",
                                              "absolute_colorimetric"};
  std::string reference, intent;
  if (!expect_kind(object, Json::Kind::object, "proof_setup", error) ||
      !read_string(*object, "profile", reference, error) || !read_string(*object, "intent", intent, error) ||
      !read_bool(*object, "simulate_paper", proof.simulate_paper, error) ||
      !read_bool(*object, "simulate_ink", proof.simulate_ink, error)) return false;
  const auto found = std::ranges::find(intents, intent);
  if (found == std::end(intents)) { error = "Unknown proof intent"; return false; }
  proof.intent = static_cast<ProofIntent>(found - std::begin(intents));
  if (!reference.empty()) proof.profile = resolved_icc_profile(reference);
  if (!valid_proof_setup(proof)) { error = "Invalid proof setup"; return false; }
  return true;
}
