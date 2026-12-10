#include "environment_cache.hpp"
#include "environment_map.hpp"
#include "environment_presets.hpp"
#include "runtime_files.hpp"
#include <algorithm>
#include <stdexcept>

namespace vecto::solid {
void EnvironmentCache::resolve(SolidFrameInput& input, std::stop_token stop) {
  if (!input.environment_source) {error_.clear();return;}
  const auto& source=*input.environment_source;
  input.environment.reset();
  const auto preset=core::environment_preset_index(source.kind);
  const bool image=source.kind==core::EnvironmentSource::image;
  if (!preset && !image) { error_.clear(); return; } // None: area lights only.
  if (image && (!source.image || source.image->bytes.empty())) {
    error_="Environment image unavailable (none chosen, deleted, or its file is not loaded): no environment light";
    return;
  }
  const auto* identity=image ? source.image.get() : nullptr;
  const auto found=std::ranges::find_if(entries_,[&](const Entry& entry) {
    return entry.kind==source.kind && entry.image==identity && entry.space==input.rendering_space;
  });
  if (found!=entries_.end()) {
    entries_.splice(entries_.begin(),entries_,found);
    input.environment=entries_.front().map;
    error_=entries_.front().error;
    return;
  }
  Entry entry{source.kind,identity,image ? source.image : nullptr,input.rendering_space,nullptr,{}};
  try {
    entry.map=image ? decode_environment(source.image->bytes,source.image_name,input.rendering_space,stop)
                    : load_environment_preset(solid_asset_directory(),*preset,input.rendering_space);
  } catch (const std::exception& e) {
    if (stop.stop_requested()) return;
    entry.error=std::string("Environment unavailable (")+e.what()+"): no environment light";
  }
  input.environment=entry.map;
  error_=entry.error;
  entries_.push_front(std::move(entry));
  while (entries_.size()>capacity) entries_.pop_back();
}
}
