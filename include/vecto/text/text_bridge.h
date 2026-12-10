#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VECTO_TEXT_ABI_VERSION 0x00090000u

typedef struct VectoTextTypography {
  float tracking, leading, word_spacing, pair_adjustment;
  float slant, baseline_shift, scale_x, scale_y;
  float paragraph_before, paragraph_after, indent_left, indent_right, indent_first;
  float tab_interval;
  const float* tab_stops;
  size_t tab_count;
  uint32_t features, stylistic_sets;
  uint8_t capitalization, caps, script, kerning;
  uint8_t alignment, justify, direction, reserved;
} VectoTextTypography;

typedef enum VectoTextPathVerb {
  VECTO_TEXT_PATH_MOVE = 0,
  VECTO_TEXT_PATH_LINE = 1,
  VECTO_TEXT_PATH_CUBIC = 2,
  VECTO_TEXT_PATH_CLOSE = 3,
} VectoTextPathVerb;

typedef struct VectoTextStyleSpan {
  size_t start;
  size_t end;
  const uint8_t* family_utf8;
  size_t family_length;
  const uint8_t* style_utf8;
  size_t style_length;
  float weight;
  uint16_t stretch;
  float size;
  uint8_t has_font;
  uint8_t has_size;
  uint8_t has_typography;
  uint8_t reserved[5];
  VectoTextTypography typography;
} VectoTextStyleSpan;

typedef struct VectoTextFontBytes {
  const uint8_t* data;
  size_t length;
} VectoTextFontBytes;
/* Called synchronously once per resolved font blob. Return zero on budget/error. */
typedef uint8_t (*VectoTextFontSink)(void*, uint64_t, const uint8_t*, size_t);

typedef struct VectoTextFontFamilyAlias {
  const uint8_t* requested_utf8;
  size_t requested_length;
  const uint8_t* resolved_utf8;
  size_t resolved_length;
} VectoTextFontFamilyAlias;
/* Uses font_sink_context; strings are valid only for this synchronous call. */
typedef uint8_t (*VectoTextFontFamilySink)(void*, const VectoTextFontFamilyAlias*);

typedef struct VectoTextShapeInput {
  uint32_t abi_version;
  const uint8_t* utf8;
  size_t utf8_length;
  const uint8_t* family_utf8;
  size_t family_length;
  const uint8_t* style_utf8;
  size_t style_length;
  float weight;
  uint16_t stretch;
  float size;
  float tracking;
  float leading;
  float frame_width;
  float frame_height;
  uint8_t alignment;
  uint8_t layout_mode;
  uint8_t reserved[6];
  VectoTextTypography typography;
  const VectoTextStyleSpan* spans;
  size_t span_count;
  /* Non-null: isolated collection, no system fonts or runtime registrations. */
  const VectoTextFontBytes* frozen_fonts;
  size_t frozen_font_count;
  VectoTextFontSink font_sink;
  void* font_sink_context;
  const VectoTextFontFamilyAlias* frozen_families;
  size_t frozen_family_count;
  VectoTextFontFamilySink font_family_sink;
  /* 0: isolated output; 1: document-local bindings plus ordinary system fallback. */
  uint8_t font_collection_mode;
} VectoTextShapeInput;

typedef struct VectoTextGlyph {
  uint32_t glyph_id;
  uint32_t byte_start;
  uint32_t byte_end;
  uint32_t command_start;
  uint32_t command_end;
  float x;
  float y;
  float advance;
  uint64_t face_fingerprint;
  uint32_t word_index; /* UINT32_MAX when the cluster is whitespace-only. */
  uint8_t rtl;
  uint8_t reserved[3];
} VectoTextGlyph;

typedef struct VectoTextPathCommand {
  uint8_t verb;
  uint8_t reserved[7];
  double x1;
  double y1;
  double x2;
  double y2;
  double x3;
  double y3;
} VectoTextPathCommand;

typedef struct VectoTextLine {
  uint32_t byte_start;
  uint32_t byte_end;
  float baseline;
  float ascent;
  float descent;
  float width;
} VectoTextLine;

/* Every pointer is Rust-owned. Call vecto_text_shape_result_free after copying. */
typedef struct VectoTextShapeResult {
  uint32_t abi_version;
  uint32_t status;
  VectoTextGlyph* glyphs;
  size_t glyph_count;
  VectoTextPathCommand* commands;
  size_t command_count;
  uint32_t* logical_carets;
  size_t logical_caret_count;
  uint32_t* visual_carets;
  size_t visual_caret_count;
  VectoTextLine* lines;
  size_t line_count;
  double min_x;
  double min_y;
  double max_x;
  double max_y;
  uint64_t fingerprint;
  uint8_t fallback_used;
  uint8_t reserved[7];
  uint8_t* error_utf8;
  size_t error_length;
} VectoTextShapeResult;

uint32_t vecto_text_abi_version(void);
/* UTF-8 extended-grapheme boundaries, including the final byte length. Returns
   the required count (zero for invalid UTF-8); writes only when capacity fits. */
size_t vecto_text_grapheme_boundaries(const uint8_t* data, size_t length,
                                     size_t* offsets, size_t capacity);
/* Registers validated preview font bytes in the process-local shaping collection. */
uint64_t vecto_text_register_font(const uint8_t* data, size_t length);
/* Removes a process-local preview registration. Returns one when it existed. */
uint8_t vecto_text_unregister_font(uint64_t id);
uint32_t vecto_text_shape(const VectoTextShapeInput* input,
                          VectoTextShapeResult* output);
void vecto_text_shape_result_free(VectoTextShapeResult* result);

#ifdef __cplusplus
}
#endif
