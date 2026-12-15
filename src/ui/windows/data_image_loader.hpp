#pragma once
// Loads the images that Data Source cells name (docs/features/data-sources.md 6.4) for the
// session's image cache: files through the image decoder, https addresses through the shared
// bounded downloader, each address once per session. Runs on the cache's workers.
#include "vecto/core/data_image_cache.hpp"

namespace vecto::ui::windows {

// Holds the bytes of downloaded addresses, so an image dropped from the cache and shown again
// (undo, another column) is not downloaded twice.
[[nodiscard]] core::DataImageDecoder make_data_image_decoder();

}  // namespace vecto::ui::windows
