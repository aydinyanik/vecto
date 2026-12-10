#include "vecto/core/cmyk_conversion.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/swatch.hpp"

#include <algorithm>
#include <list>
#include <mutex>

namespace vecto::core {
namespace {
struct Registry final {
  struct Entry { std::string digest; std::shared_ptr<const CmykConverter> converter; };
  std::mutex mutex;
  std::list<Entry> entries;  // Null converters remember rejected profiles.
  CmykConverterFactory factory;
  std::uint64_t factory_generation{};

  auto find(std::string_view digest) {
    const auto found = std::ranges::find(entries, digest, &Entry::digest);
    if (found != entries.end()) entries.splice(entries.begin(), entries, found);
    return found;
  }
  void insert(std::string digest, std::shared_ptr<const CmykConverter> converter) {
    entries.push_front({std::move(digest), std::move(converter)});
    if (entries.size() > kCmykConverterCacheCapacity) entries.pop_back();
  }
};
Registry& registry() {
  static Registry instance;
  return instance;
}
}  // namespace

void register_cmyk_converter(std::string sha256, std::shared_ptr<const CmykConverter> converter) {
  auto& shared = registry();
  const std::scoped_lock lock(shared.mutex);
  if (const auto found = shared.find(sha256); found != shared.entries.end()) shared.entries.erase(found);
  if (converter) shared.insert(std::move(sha256), std::move(converter));
}

void set_cmyk_converter_factory(CmykConverterFactory factory) {
  auto& shared = registry();
  const std::scoped_lock lock(shared.mutex);
  shared.factory = std::move(factory);
  ++shared.factory_generation;
  std::erase_if(shared.entries, [](const auto& entry) { return !entry.converter; });
}

std::shared_ptr<const CmykConverter> find_cmyk_converter(std::string_view sha256) {
  auto& shared = registry();
  const std::scoped_lock lock(shared.mutex);
  const auto found = shared.find(sha256);
  return found == shared.entries.end() ? nullptr : found->converter;
}

std::shared_ptr<const CmykConverter> resolve_cmyk_converter(const IccProfileRef& profile) {
  if (!profile) return nullptr;
  auto& shared = registry();
  CmykConverterFactory factory;
  std::uint64_t generation{};
  {
    const std::scoped_lock lock(shared.mutex);
    if (const auto found = shared.find(profile->sha256); found != shared.entries.end()) return found->converter;
    if (profile->bytes.empty() || !shared.factory) return nullptr;
    factory = shared.factory;
    generation = shared.factory_generation;
  }
  auto built = factory(*profile.resource);  // Compiles transforms outside the lock.
  const std::scoped_lock lock(shared.mutex);
  // A concurrent first use may have registered one already; both are equivalent.
  if (const auto found = shared.find(profile->sha256); found != shared.entries.end()) return found->converter;
  if (generation == shared.factory_generation) shared.insert(profile->sha256, built);
  return built;
}

std::shared_ptr<const CmykConverter> document_cmyk_converter(const Document& document) {
  return resolve_cmyk_converter(document.color.cmyk_profile());
}

std::shared_ptr<const InkTable> document_ink_table(const Document& document, std::optional<double> frame) {
  auto table = std::make_shared<InkTable>();
  for (const auto& swatch : document.swatches.swatches().swatches) {
    if (swatch.type != SwatchType::spot || swatch.kind != SwatchKind::color) continue;
    auto alternate = frame ? sampled_swatch_color(document, swatch.id, *frame).value_or(swatch.color) : swatch.color;
    table->inks.push_back({swatch.id, alternate});
  }
  return table;
}

CmykConversionScope::CmykConversionScope(std::shared_ptr<const CmykConverter> converter) noexcept
    : converter_(std::move(converter)), previous_(detail::active_cmyk_converter),
      previous_inks_(detail::active_ink_table) {
  detail::active_cmyk_converter = converter_.get();
}

CmykConversionScope::CmykConversionScope(std::shared_ptr<const CmykConverter> converter,
                                         std::shared_ptr<const InkTable> inks) noexcept
    : CmykConversionScope(std::move(converter)) {
  inks_ = std::move(inks);
  if (inks_) detail::active_ink_table = inks_.get();
}

CmykConversionScope::CmykConversionScope(const Document& document)
    : CmykConversionScope(document_cmyk_converter(document), document_ink_table(document)) {}

CmykConversionScope::~CmykConversionScope() {
  detail::active_cmyk_converter = previous_;
  detail::active_ink_table = previous_inks_;
}

}  // namespace vecto::core
