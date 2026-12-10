use unicode_segmentation::UnicodeSegmentation;

// Caller owns the UTF-8 input and output buffer; no shaping or font lookup.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vecto_text_grapheme_boundaries(
    data: *const u8, length: usize, offsets: *mut usize, capacity: usize,
) -> usize {
    if data.is_null() { return 0; }
    let bytes = unsafe { std::slice::from_raw_parts(data, length) };
    let Ok(text) = std::str::from_utf8(bytes) else { return 0; };
    let count = text.graphemes(true).count() + 1;
    if !offsets.is_null() && capacity >= count {
        let output = unsafe { std::slice::from_raw_parts_mut(offsets, count) };
        for (index, (start, _)) in text.grapheme_indices(true).enumerate() {
            output[index] = start;
        }
        output[count - 1] = length;
    }
    count
}
