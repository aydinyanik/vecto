#pragma once

#include "byte_source.hpp"

#include <OpenImageIO/imageio.h>

#include <cstdint>
#include <memory>
#include <span>

namespace vecto::image_io::detail {

// Photoshop reader for decode(): RGB and grayscale documents, raw or RLE channels,
// the composite as subimage 0 and layer record i as subimage i + 1. Unlike the
// OIIO plugin it accepts the empty records Photoshop writes for folders and empty
// layers. Returns null for other color modes, which stay with the OIIO plugin.
// The source must outlive the reader; a file source is read one row at a time.
[[nodiscard]] std::unique_ptr<OIIO::ImageInput> make_psd_input(const ByteSource& source);

}  // namespace vecto::image_io::detail
