// Lossless 8-bit luminance PNG codec for embedded brush masks: document and
// brush library persistence and the built-in masks share one decoder.
use std::panic::{AssertUnwindSafe, catch_unwind};

fn reader(bytes: &[u8]) -> Option<png::Reader<std::io::Cursor<&[u8]>>> {
    let mut decoder = png::Decoder::new(std::io::Cursor::new(bytes));
    decoder.set_transformations(png::Transformations::EXPAND | png::Transformations::STRIP_16);
    decoder.read_info().ok()
}

/// Width and height from the PNG header only.
pub(crate) fn size(bytes: &[u8]) -> Option<(u32, u32)> {
    let reader = reader(bytes)?;
    let info = reader.info();
    Some((info.width, info.height))
}

/// Decodes into `target` (width * height bytes, row-major). Colour images become
/// luminance; an alpha channel multiplies coverage.
pub(crate) fn decode(bytes: &[u8], target: &mut [u8]) -> Option<()> {
    let mut reader = reader(bytes)?;
    let mut buffer = vec![0u8; reader.output_buffer_size()];
    let frame = reader.next_frame(&mut buffer).ok()?;
    let (width, height) = (frame.width as usize, frame.height as usize);
    if width * height != target.len() {
        return None;
    }
    let channels = match frame.color_type {
        png::ColorType::Grayscale => 1,
        png::ColorType::GrayscaleAlpha => 2,
        png::ColorType::Rgb => 3,
        png::ColorType::Rgba => 4,
        png::ColorType::Indexed => return None,
    };
    for y in 0..height {
        let row = &buffer[y * frame.line_size..y * frame.line_size + width * channels];
        let out = &mut target[y * width..(y + 1) * width];
        if channels == 1 {
            out.copy_from_slice(row);
            continue;
        }
        for (x, texel) in out.iter_mut().enumerate() {
            let p = &row[x * channels..(x + 1) * channels];
            let (value, alpha) = match channels {
                2 => (p[0] as u32, p[1] as u32),
                3 => ((p[0] as u32 * 54 + p[1] as u32 * 183 + p[2] as u32 * 19) >> 8, 255),
                _ => ((p[0] as u32 * 54 + p[1] as u32 * 183 + p[2] as u32 * 19) >> 8, p[3] as u32),
            };
            *texel = ((value * alpha + 127) / 255) as u8;
        }
    }
    Some(())
}

fn encode(pixels: &[u8], width: u32, height: u32) -> Option<Vec<u8>> {
    let mut bytes = Vec::with_capacity(pixels.len() / 4);
    {
        let mut encoder = png::Encoder::new(&mut bytes, width, height);
        encoder.set_color(png::ColorType::Grayscale);
        encoder.set_depth(png::BitDepth::Eight);
        encoder.set_compression(png::Compression::Default);
        encoder.set_adaptive_filter(png::AdaptiveFilterType::Adaptive);
        let mut writer = encoder.write_header().ok()?;
        writer.write_image_data(pixels).ok()?;
        writer.finish().ok()?;
    }
    Some(bytes)
}

/// Encodes width * height luminance bytes as a grayscale PNG. On success the
/// caller owns `*output` and releases it with `vecto_png_free`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vecto_png_encode_gray8(pixels: *const u8, width: u32, height: u32,
                                                output: *mut *mut u8, length: *mut usize) -> u8 {
    let count = width as usize * height as usize;
    if pixels.is_null() || output.is_null() || length.is_null() || count == 0 {
        return 0;
    }
    let source = unsafe { std::slice::from_raw_parts(pixels, count) };
    let Ok(Some(bytes)) = catch_unwind(|| encode(source, width, height)) else { return 0 };
    let boxed = bytes.into_boxed_slice();
    unsafe {
        *length = boxed.len();
        *output = Box::into_raw(boxed) as *mut u8;
    }
    1
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn vecto_png_free(bytes: *mut u8, length: usize) {
    if !bytes.is_null() {
        drop(unsafe { Box::from_raw(std::ptr::slice_from_raw_parts_mut(bytes, length)) });
    }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn vecto_png_size(bytes: *const u8, length: usize, width: *mut u32, height: *mut u32) -> u8 {
    if bytes.is_null() || width.is_null() || height.is_null() {
        return 0;
    }
    let source = unsafe { std::slice::from_raw_parts(bytes, length) };
    let Ok(Some((w, h))) = catch_unwind(|| size(source)) else { return 0 };
    unsafe {
        *width = w;
        *height = h;
    }
    1
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn vecto_png_decode_gray8(bytes: *const u8, length: usize, output: *mut u8, capacity: usize) -> u8 {
    if bytes.is_null() || output.is_null() {
        return 0;
    }
    let source = unsafe { std::slice::from_raw_parts(bytes, length) };
    let target = unsafe { std::slice::from_raw_parts_mut(output, capacity) };
    matches!(catch_unwind(AssertUnwindSafe(|| decode(source, target))), Ok(Some(()))) as u8
}
