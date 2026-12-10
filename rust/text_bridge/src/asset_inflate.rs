// Codec only. C++ owns archive structure, limits, catalog state and publication.
use std::io::Read;
use std::panic::{catch_unwind, AssertUnwindSafe};

#[unsafe(no_mangle)]
pub unsafe extern "C" fn vecto_asset_inflate(
    source: *const u8, size: usize, gzip: bool, limit: usize,
    canceled: extern "C" fn(*const std::ffi::c_void) -> bool,
    context: *const std::ffi::c_void, output: *mut *mut u8, length: *mut usize,
) -> bool {
    if source.is_null() || output.is_null() || length.is_null() || limit > 256 * 1024 * 1024 {
        return false;
    }
    let result = catch_unwind(AssertUnwindSafe(|| -> Option<Vec<u8>> {
        let bytes = unsafe { std::slice::from_raw_parts(source, size) };
        let mut decoder: Box<dyn Read + '_> = if gzip {
            Box::new(flate2::read::GzDecoder::new(bytes))
        } else {
            Box::new(flate2::read::DeflateDecoder::new(bytes))
        };
        let mut result = Vec::new();
        let mut chunk = [0u8; 65536];
        loop {
            if canceled(context) { return None; }
            let count = decoder.read(&mut chunk).ok()?;
            if count == 0 { break; }
            if result.len() + count > limit { return None; }
            result.extend_from_slice(&chunk[..count]);
        }
        Some(result)
    }));
    let Ok(Some(bytes)) = result else { return false; };
    let mut bytes = bytes.into_boxed_slice();
    unsafe { *output = bytes.as_mut_ptr(); *length = bytes.len(); }
    std::mem::forget(bytes);
    true
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn vecto_asset_inflate_free(bytes: *mut u8, size: usize) {
    if !bytes.is_null() {
        drop(unsafe { Box::from_raw(std::ptr::slice_from_raw_parts_mut(bytes, size)) });
    }
}
