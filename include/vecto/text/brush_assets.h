#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Built-in brush tip and grain masks embedded in the Rust bridge
// (rust/text_bridge/src/brush_assets.rs). Keys are "<category>/<tips|grains>/<name>".
size_t vecto_brush_asset_count(void);
uint8_t vecto_brush_asset_names(size_t index, const uint8_t** key, size_t* key_length,
                                const uint8_t** name, size_t* name_length);
uint8_t vecto_brush_asset_size(size_t index, uint32_t* width, uint32_t* height);
// Decodes width * height 8-bit coverage values (white = paint) into output.
uint8_t vecto_brush_asset_decode(size_t index, uint8_t* output, size_t capacity);

// Lossless 8-bit grayscale PNG codec for persisted brush masks
// (rust/text_bridge/src/png_codec.rs). Encoded bytes are released with vecto_png_free.
uint8_t vecto_png_encode_gray8(const uint8_t* pixels, uint32_t width, uint32_t height,
                               uint8_t** output, size_t* length);
void vecto_png_free(uint8_t* bytes, size_t length);
uint8_t vecto_png_size(const uint8_t* bytes, size_t length, uint32_t* width, uint32_t* height);
uint8_t vecto_png_decode_gray8(const uint8_t* bytes, size_t length, uint8_t* output, size_t capacity);

#ifdef __cplusplus
}
#endif
