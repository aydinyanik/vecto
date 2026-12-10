use parley::fontique::{Blob, Collection, CollectionOptions, SourceCache};
use parley::layout::{Alignment, AlignmentOptions};
use parley::style::{FontFamily, FontFamilyName, FontWeight, FontWidth, LineHeight, StyleProperty};
use parley::{FontContext, LayoutContext};
use skrifa::instance::{LocationRef, Size};
use skrifa::outline::{DrawSettings, OutlinePen};
use skrifa::{FontRef, MetadataProvider};
use std::borrow::Cow;
use std::cell::RefCell;
use std::collections::{HashMap, hash_map::DefaultHasher};
use std::hash::{Hash, Hasher};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::ptr;
use std::slice;
use std::sync::{Mutex, OnceLock};
use unicode_segmentation::UnicodeSegmentation;

const ABI: u32 = 0x0009_0000;
const PINNED_SANS: &[u8] = include_bytes!("../../../assets/fonts/NotoSans-Regular.ttf");
const PINNED_ARABIC: &[u8] = include_bytes!("../../../assets/fonts/NotoSansArabic-Regular.ttf");

// The pinned faces are registered by every engine, including one private engine per
// frozen-font shape. Share one blob and hash each face once per process.
fn pinned_sans_blob() -> Blob<u8> {
    static BLOB: OnceLock<Blob<u8>> = OnceLock::new();
    BLOB.get_or_init(|| Blob::new(std::sync::Arc::new(PINNED_SANS))).clone()
}

fn pinned_arabic_blob() -> Blob<u8> {
    static BLOB: OnceLock<Blob<u8>> = OnceLock::new();
    BLOB.get_or_init(|| Blob::new(std::sync::Arc::new(PINNED_ARABIC))).clone()
}

fn pinned_sans_fingerprint() -> u64 {
    static FINGERPRINT: OnceLock<u64> = OnceLock::new();
    *FINGERPRINT.get_or_init(|| fingerprint(PINNED_SANS, 0))
}

fn pinned_arabic_fingerprint() -> u64 {
    static FINGERPRINT: OnceLock<u64> = OnceLock::new();
    *FINGERPRINT.get_or_init(|| fingerprint(PINNED_ARABIC, 0))
}

mod typography;
mod asset_inflate;
mod graphemes;
mod brush_assets;
mod png_codec;
use typography::Typography;

#[derive(Clone, Copy)]
#[repr(C)]
pub struct StyleSpan {
    start: usize,
    end: usize,
    family_utf8: *const u8,
    family_length: usize,
    style_utf8: *const u8,
    style_length: usize,
    weight: f32,
    stretch: u16,
    size: f32,
    has_font: u8,
    has_size: u8,
    has_typography: u8,
    reserved: [u8; 5],
    typography: Typography,
}

#[repr(C)]
pub struct FontBytes {
    data: *const u8,
    length: usize,
}

#[repr(C)]
pub struct FontFamilyAlias {
    requested_utf8: *const u8,
    requested_length: usize,
    resolved_utf8: *const u8,
    resolved_length: usize,
}

#[derive(Clone, Copy)]
#[repr(C)]
pub struct ShapeInput {
    abi_version: u32,
    utf8: *const u8,
    utf8_length: usize,
    family_utf8: *const u8,
    family_length: usize,
    style_utf8: *const u8,
    style_length: usize,
    weight: f32,
    stretch: u16,
    size: f32,
    tracking: f32,
    leading: f32,
    frame_width: f32,
    frame_height: f32,
    alignment: u8,
    layout_mode: u8,
    reserved: [u8; 6],
    typography: Typography,
    spans: *const StyleSpan,
    span_count: usize,
    frozen_fonts: *const FontBytes,
    frozen_font_count: usize,
    font_sink: Option<extern "C" fn(*mut std::ffi::c_void, u64, *const u8, usize) -> u8>,
    font_sink_context: *mut std::ffi::c_void,
    frozen_families: *const FontFamilyAlias,
    frozen_family_count: usize,
    font_family_sink: Option<extern "C" fn(*mut std::ffi::c_void, *const FontFamilyAlias) -> u8>,
    font_collection_mode: u8,
}

#[derive(Clone, Copy)]
#[repr(C)]
pub struct Glyph {
    glyph_id: u32,
    byte_start: u32,
    byte_end: u32,
    command_start: u32,
    command_end: u32,
    x: f32,
    y: f32,
    advance: f32,
    face_fingerprint: u64,
    word_index: u32,
    rtl: u8,
    reserved: [u8; 3],
}

#[derive(Clone, Copy)]
#[repr(C)]
pub struct PathCommand {
    verb: u8,
    reserved: [u8; 7],
    x1: f64,
    y1: f64,
    x2: f64,
    y2: f64,
    x3: f64,
    y3: f64,
}

#[derive(Clone, Copy)]
#[repr(C)]
pub struct Line {
    byte_start: u32,
    byte_end: u32,
    baseline: f32,
    ascent: f32,
    descent: f32,
    width: f32,
}

#[repr(C)]
pub struct ShapeResult {
    abi_version: u32,
    status: u32,
    glyphs: *mut Glyph,
    glyph_count: usize,
    commands: *mut PathCommand,
    command_count: usize,
    logical_carets: *mut u32,
    logical_caret_count: usize,
    visual_carets: *mut u32,
    visual_caret_count: usize,
    lines: *mut Line,
    line_count: usize,
    min_x: f64,
    min_y: f64,
    max_x: f64,
    max_y: f64,
    fingerprint: u64,
    fallback_used: u8,
    reserved: [u8; 7],
    error_utf8: *mut u8,
    error_length: usize,
}

impl Default for ShapeResult {
    fn default() -> Self {
        Self {
            abi_version: ABI,
            status: 0,
            glyphs: ptr::null_mut(),
            glyph_count: 0,
            commands: ptr::null_mut(),
            command_count: 0,
            logical_carets: ptr::null_mut(),
            logical_caret_count: 0,
            visual_carets: ptr::null_mut(),
            visual_caret_count: 0,
            lines: ptr::null_mut(),
            line_count: 0,
            min_x: 0.0,
            min_y: 0.0,
            max_x: 0.0,
            max_y: 0.0,
            fingerprint: 0,
            fallback_used: 0,
            reserved: [0; 7],
            error_utf8: ptr::null_mut(),
            error_length: 0,
        }
    }
}

include!("outlines.rs");

#[derive(Default)]
struct RuntimeFontRegistry {
    generation: u64,
    next_id: u64,
    fonts: HashMap<u64, Vec<u8>>,
}

fn runtime_fonts() -> &'static Mutex<RuntimeFontRegistry> {
    static REGISTRY: OnceLock<Mutex<RuntimeFontRegistry>> = OnceLock::new();
    REGISTRY.get_or_init(|| Mutex::new(RuntimeFontRegistry::default()))
}

struct ShapeEngine {
    fonts: FontContext,
    layouts: LayoutContext<[u8; 4]>,
    outlines: OutlineCache,
    face_fingerprints: HashMap<(u64, u32), u64>,
    family_aliases: HashMap<String, String>,
    pinned_sans: u64,
    pinned_arabic: u64,
    runtime_generation: u64,
    frozen: bool,
}

impl ShapeEngine {
    fn new() -> Self {
        let mut collection = Collection::new(CollectionOptions {
            shared: false,
            system_fonts: true,
        });
        collection.register_fonts(pinned_sans_blob(), None);
        collection.register_fonts(pinned_arabic_blob(), None);
        Self {
            fonts: FontContext {
                collection,
                source_cache: SourceCache::default(),
            },
            layouts: LayoutContext::<[u8; 4]>::new(),
            outlines: OutlineCache::new(),
            face_fingerprints: HashMap::new(),
            family_aliases: HashMap::new(),
            pinned_sans: pinned_sans_fingerprint(),
            pinned_arabic: pinned_arabic_fingerprint(),
            runtime_generation: 0,
            frozen: false,
        }
    }

    fn sync_runtime_fonts(&mut self) {
        if self.frozen { return; }
        let registry = runtime_fonts()
            .lock()
            .unwrap_or_else(|error| error.into_inner());
        if self.runtime_generation == registry.generation {
            return;
        }
        self.fonts.collection.clear();
        self.fonts
            .collection
            .register_fonts(pinned_sans_blob(), None);
        self.fonts
            .collection
            .register_fonts(pinned_arabic_blob(), None);
        for data in registry.fonts.values() {
            self.fonts
                .collection
                .register_fonts(Blob::from(data.clone()), None);
        }
        self.fonts.source_cache = SourceCache::default();
        self.outlines = OutlineCache::new();
        self.face_fingerprints.clear();
        self.runtime_generation = registry.generation;
    }

    fn face_fingerprint(&mut self, blob_id: u64, data: &[u8], index: u32) -> u64 {
        *self
            .face_fingerprints
            .entry((blob_id, index))
            .or_insert_with(|| fingerprint(data, index))
    }
}

thread_local! {
    static SHAPE_ENGINE: RefCell<ShapeEngine> = RefCell::new(ShapeEngine::new());
}

fn leak_vec<T>(values: Vec<T>) -> (*mut T, usize) {
    let boxed = values.into_boxed_slice();
    let length = boxed.len();
    (Box::into_raw(boxed).cast::<T>(), length)
}

unsafe fn reclaim<T>(pointer: *mut T, length: usize) {
    if !pointer.is_null() {
        let slice = std::ptr::slice_from_raw_parts_mut(pointer, length);
        unsafe {
            drop(Box::from_raw(slice));
        }
    }
}

fn bytes<'a>(pointer: *const u8, length: usize) -> Result<&'a [u8], String> {
    if pointer.is_null() && length != 0 {
        return Err("null input pointer".into());
    }
    Ok(if length == 0 {
        &[]
    } else {
        unsafe { slice::from_raw_parts(pointer, length) }
    })
}

fn text<'a>(pointer: *const u8, length: usize, label: &str) -> Result<&'a str, String> {
    std::str::from_utf8(bytes(pointer, length)?).map_err(|_| format!("{label} is not UTF-8"))
}

fn style_spans<'a>(pointer: *const StyleSpan, length: usize) -> Result<&'a [StyleSpan], String> {
    if pointer.is_null() && length != 0 {
        return Err("null style span input".into());
    }
    Ok(if length == 0 {
        &[]
    } else {
        unsafe { slice::from_raw_parts(pointer, length) }
    })
}

fn fingerprint(data: &[u8], index: u32) -> u64 {
    let mut hash = DefaultHasher::new();
    data.hash(&mut hash);
    index.hash(&mut hash);
    hash.finish()
}

fn shape(input: &ShapeInput) -> Result<ShapeResult, String> {
    if input.abi_version != ABI {
        return Err("unsupported text ABI version".into());
    }
    let content = text(input.utf8, input.utf8_length, "content")?;
    let family = text(input.family_utf8, input.family_length, "family")?;
    let style = text(input.style_utf8, input.style_length, "style")?;
    if family.trim().is_empty()
        || input.font_collection_mode > 1
        || (input.frozen_fonts.is_null() && input.frozen_font_count != 0)
        || !input.size.is_finite()
        || input.size < 0.0
        || !input.tracking.is_finite()
        || !input.leading.is_finite()
        || input.leading < 0.0
        || !input.frame_width.is_finite()
        || !input.frame_height.is_finite()
        || input.frame_width < 0.0
        || input.frame_height < 0.0
        || input.layout_mode > 1
        || (input.layout_mode == 1 && (input.frame_width <= 0.0 || input.frame_height <= 0.0))
        || !input.weight.is_finite() || input.weight < 1.0
        || input.weight > 1000.0
        || input.stretch == 0
    {
        return Err("invalid portable text intent".into());
    }
    let raw_spans = style_spans(input.spans, input.span_count)?;
    for span in raw_spans {
        if span.start >= span.end
            || span.end > content.len()
            || !content.is_char_boundary(span.start)
            || !content.is_char_boundary(span.end)
            || (span.has_font > 1 || span.has_size > 1)
        {
            return Err("invalid UTF-8 style span range".into());
        }
        if span.has_font != 0 {
            let family = text(span.family_utf8, span.family_length, "span font family")?;
            let style = text(span.style_utf8, span.style_length, "span font style")?;
            if family.trim().is_empty()
                || style.trim().is_empty()
                || !span.weight.is_finite() || span.weight < 1.0
                || span.weight > 1000.0
                || span.stretch == 0
                || span.stretch > 1000
            {
                return Err("invalid ranged font request".into());
            }
        }
        if span.has_size != 0 && (!span.size.is_finite() || span.size < 0.0) {
            return Err("invalid ranged font size".into());
        }
    }

    if !input.frozen_fonts.is_null() {
        let mut engine = frozen::engine(input)?;
        return shape_with_engine(input, content, family, style, raw_spans, &mut engine);
    }
    SHAPE_ENGINE.with(|engine| {
        let mut engine = engine.borrow_mut();
        shape_with_engine(input, content, family, style, raw_spans, &mut engine)
    })
}

fn shape_with_engine(
    input: &ShapeInput,
    content: &str,
    family: &str,
    style: &str,
    raw_spans: &[StyleSpan],
    engine: &mut ShapeEngine,
) -> Result<ShapeResult, String> {
    engine.sync_runtime_fonts();
    frozen::capture_families(input, family, raw_spans, engine)?;
    let mut effective = *input;
    // A zero-initialized optional typography extension denotes ordinary text.
    if effective.typography.scale_x == 0. && effective.typography.scale_y == 0. {
        effective.typography = Typography::default();
    }
    effective.typography.tracking = input.tracking;
    effective.typography.leading = input.leading;
    effective.typography.alignment = input.alignment;
    let input = &effective;
    let original_content = content;
    let prepared = typography::prepare(input, content, family, style, raw_spans, engine)?;
    let content = prepared.content.as_str();
    let raw_spans = prepared.spans.as_slice();
    let layout = typography::build(input, content, family, style, raw_spans, engine)?;
    let area = input.layout_mode == 1;

    let logical = original_content
        .grapheme_indices(true)
        .map(|(offset, _)| offset as u32)
        .chain(std::iter::once(original_content.len() as u32))
        .collect::<Vec<_>>();
    // Unicode word-boundary segments are disposable shaping metadata. Ignore
    // whitespace segments; punctuation remains an independently effectable
    // segment rather than being lost from Word mode.
    let word_ranges = original_content
        .split_word_bound_indices()
        .filter(|(_, segment)| segment.chars().any(|ch| !ch.is_whitespace()))
        .enumerate()
        .map(|(index, (start, segment))| (start..start + segment.len(), index as u32))
        .collect::<Vec<_>>();
    let mut visual = Vec::new();
    let mut glyphs = Vec::new();
    let mut commands = Vec::new();
    let mut lines = Vec::new();
    let mut bounds: Option<(f64, f64, f64, f64)> = None;
    let mut used_fallback = false;
    let mut collected = std::collections::HashSet::new();
    let requested_at = |offset: usize| -> Result<&str, String> {
        if let Some(span) = raw_spans
            .iter()
            .find(|span| span.has_font != 0 && span.start <= offset && offset < span.end)
        {
            text(span.family_utf8, span.family_length, "span font family")
        } else {
            Ok(family)
        }
    };
    let requested_style_at = |offset: usize| -> Result<&str, String> {
        if let Some(span) = raw_spans
            .iter()
            .find(|span| span.has_font != 0 && span.start <= offset && offset < span.end)
        {
            text(span.style_utf8, span.style_length, "span font style")
        } else {
            Ok(style)
        }
    };
    for line in layout.lines() {
        let metrics = prepared.line_metrics(&line);
        let mut line_start = u32::MAX;
        let mut line_end = 0u32;
        if area && metrics.baseline - metrics.ascent >= input.frame_height {
            break;
        }
        let (alignment_offset, justify_space, nonspace_end) = typography::line_adjustment(input, content, raw_spans, &line, layout.width());
        let mut run_origin = metrics.inline_min_coord + metrics.offset + alignment_offset;
        let mut justified_offset = 0.;
        for run in line.runs() {
            let font_data = run.font();
            if collected.insert(font_data.data.id()) {
                if let Some(sink) = input.font_sink {
                    let data = font_data.data.as_ref();
                    if sink(input.font_sink_context, fingerprint(data, 0), data.as_ptr(), data.len()) == 0 {
                        return Err("Accepted font resources exceed the capture budget".into());
                    }
                }
            }
            let face = FontRef::from_index(font_data.data.as_ref(), font_data.index).ok();
            let face_fingerprint = engine.face_fingerprint(
                font_data.data.id(),
                font_data.data.as_ref(),
                font_data.index,
            );
            let outline_location: std::sync::Arc<[i16]> = run.normalized_coords().into();
            let resolved_slant = run.synthesis().skew()
                .map(|degrees| f64::from(degrees).to_radians().tan()).unwrap_or(0.0);
            let mut cluster_origin = run_origin;
            for cluster in run.visual_clusters() {
                let range = cluster.text_range();
                let source_range = prepared.source_range(range.clone());
                if source_range.is_empty() { cluster_origin += cluster.advance(); continue; }
                let format = typography::at(input, raw_spans, range.start);
                let extra_space = if range.start < nonspace_end && content.get(range.clone()) == Some(" ") { justify_space } else { 0. };
                line_start = line_start.min(source_range.start as u32);
                line_end = line_end.max(source_range.end as u32);
                let requested = requested_at(range.start)?;
                let requested = engine.family_aliases.get(requested).map(String::as_str).unwrap_or(requested).to_lowercase();
                let requested_style = requested_style_at(range.start)?.to_lowercase();
                const SYNTHETIC_SLANT: f64 = 0.20;
                let synthetic_slant = if (face_fingerprint == engine.pinned_sans
                    || face_fingerprint == engine.pinned_arabic)
                    && (requested_style.contains("italic") || requested_style.contains("oblique"))
                {
                    SYNTHETIC_SLANT
                } else {
                    resolved_slant
                };
                used_fallback |= if requested == "noto sans" {
                    face_fingerprint != engine.pinned_sans
                } else if requested == "noto sans arabic" {
                    face_fingerprint != engine.pinned_arabic
                } else {
                    face_fingerprint == engine.pinned_sans
                        || face_fingerprint == engine.pinned_arabic
                };
                let first = logical.partition_point(|offset| *offset < source_range.start as u32);
                let last = logical.partition_point(|offset| *offset <= source_range.end as u32);
                let mut cluster_carets = logical[first..last].to_vec();
                if cluster.is_rtl() {
                    cluster_carets.reverse();
                }
                for caret in cluster_carets {
                    if visual.last().copied() != Some(caret) {
                        visual.push(caret);
                    }
                }
                let mut glyph_offset = 0.0f32;
                let cluster_glyph_count = cluster.glyphs().count();
                for (glyph_index, glyph) in cluster.glyphs().enumerate() {
                    let x = cluster_origin + glyph_offset + glyph.x + justified_offset;
                    let y = metrics.baseline + glyph.y;
                    let command_start = commands.len() as u32;
                    engine.outlines.append(
                        face.as_ref(),
                        face_fingerprint,
                        glyph.id,
                        &outline_location,
                        run.font_size(),
                        x,
                        y,
                        synthetic_slant,
                        &mut commands,
                    );
                    typography::transform_commands(&mut commands[command_start as usize..], x, metrics.baseline,
                        format, prepared.shift(range.start));
                    let advance = if glyph_index + 1 == cluster_glyph_count {
                        cluster.advance() - glyph_offset + extra_space
                    } else { glyph.advance };
                    typography::decoration(&mut commands, x, metrics.baseline, advance, run.font_size(), format);
                    if let Some(b) = typography::command_bounds(&commands[command_start as usize..]) {
                        bounds = Some(match bounds {
                            None => b,
                            Some(old) => (
                                old.0.min(b.0),
                                old.1.min(b.1),
                                old.2.max(b.2),
                                old.3.max(b.3),
                            ),
                        });
                    }
                    let command_end = commands.len() as u32;
                    let word_index = word_ranges
                        .iter()
                        .find(|(word, _)| word.start <= source_range.start && source_range.start < word.end)
                        .map_or(u32::MAX, |(_, index)| *index);
                    glyphs.push(Glyph {
                        glyph_id: glyph.id,
                        byte_start: source_range.start as u32,
                        byte_end: source_range.end as u32,
                        command_start,
                        command_end,
                        x,
                        y,
                        advance,
                        face_fingerprint,
                        word_index,
                        rtl: u8::from(cluster.is_rtl()),
                        reserved: [0; 3],
                    });
                    glyph_offset += glyph.advance;
                }
                cluster_origin += cluster.advance();
                justified_offset += extra_space;
            }
            run_origin += run.advance();
        }
        lines.push(Line {
            byte_start: if line_start == u32::MAX {
                line_end
            } else {
                line_start
            },
            byte_end: line_end,
            baseline: metrics.baseline,
            ascent: metrics.ascent,
            descent: metrics.descent,
            width: metrics.advance + justified_offset,
        });
    }
    let mut hash = DefaultHasher::new();
    content.hash(&mut hash);
    family.hash(&mut hash);
    style.hash(&mut hash);
    input.weight.to_bits().hash(&mut hash);
    input.stretch.hash(&mut hash);
    input.size.to_bits().hash(&mut hash);
    input.tracking.to_bits().hash(&mut hash);
    input.leading.to_bits().hash(&mut hash);
    input.alignment.hash(&mut hash);
    input.layout_mode.hash(&mut hash);
    input.frame_width.to_bits().hash(&mut hash);
    input.frame_height.to_bits().hash(&mut hash);
    for glyph in &glyphs {
        glyph.glyph_id.hash(&mut hash);
        glyph.face_fingerprint.hash(&mut hash);
    }
    for command in &commands {
        for v in [command.x1, command.y1, command.x2, command.y2, command.x3, command.y3] { v.to_bits().hash(&mut hash); }
    }
    let (glyphs_ptr, glyph_count) = leak_vec(glyphs);
    let (commands_ptr, command_count) = leak_vec(commands);
    let (logical_ptr, logical_count) = leak_vec(logical);
    let (visual_ptr, visual_count) = leak_vec(visual);
    let (lines_ptr, line_count) = leak_vec(lines);
    let b = bounds.unwrap_or((0.0, 0.0, 0.0, 0.0));
    Ok(ShapeResult {
        abi_version: ABI,
        status: 0,
        glyphs: glyphs_ptr,
        glyph_count,
        commands: commands_ptr,
        command_count,
        logical_carets: logical_ptr,
        logical_caret_count: logical_count,
        visual_carets: visual_ptr,
        visual_caret_count: visual_count,
        lines: lines_ptr,
        line_count,
        min_x: b.0,
        min_y: b.1,
        max_x: b.2,
        max_y: b.3,
        fingerprint: hash.finish(),
        fallback_used: u8::from(used_fallback),
        reserved: [0; 7],
        error_utf8: ptr::null_mut(),
        error_length: 0,
    })
}

fn portable_font_style(style: &str) -> parley::style::FontStyle {
    let normalized = style.to_lowercase();
    if normalized.contains("oblique") {
        parley::style::FontStyle::Oblique(None)
    } else if normalized.contains("italic") {
        parley::style::FontStyle::Italic
    } else {
        parley::style::FontStyle::Normal
    }
}

fn error_result(message: String) -> ShapeResult {
    let (pointer, length) = leak_vec(message.into_bytes());
    ShapeResult {
        status: 1,
        error_utf8: pointer,
        error_length: length,
        ..ShapeResult::default()
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn vecto_text_abi_version() -> u32 {
    ABI
}

#[unsafe(no_mangle)]
pub extern "C" fn vecto_text_register_font(data: *const u8, length: usize) -> u64 {
    let result = catch_unwind(AssertUnwindSafe(|| {
        let source = bytes(data, length)?;
        if source.len() < 12 || source.len() > 64 * 1024 * 1024 {
            return Err("runtime font data is outside the supported bounds".to_string());
        }
        let mut probe = Collection::new(CollectionOptions {
            shared: false,
            system_fonts: false,
        });
        if probe
            .register_fonts(Blob::from(source.to_vec()), None)
            .is_empty()
        {
            return Err("runtime font data contains no supported faces".to_string());
        }
        let mut registry = runtime_fonts()
            .lock()
            .unwrap_or_else(|error| error.into_inner());
        registry.next_id = registry.next_id.wrapping_add(1).max(1);
        let id = registry.next_id;
        registry.fonts.insert(id, source.to_vec());
        registry.generation = registry.generation.wrapping_add(1).max(1);
        Ok(id)
    }));
    result.ok().and_then(Result::ok).unwrap_or(0)
}

#[unsafe(no_mangle)]
pub extern "C" fn vecto_text_unregister_font(id: u64) -> u8 {
    if id == 0 {
        return 0;
    }
    catch_unwind(AssertUnwindSafe(|| {
        let mut registry = runtime_fonts()
            .lock()
            .unwrap_or_else(|error| error.into_inner());
        if registry.fonts.remove(&id).is_none() {
            return 0;
        }
        registry.generation = registry.generation.wrapping_add(1).max(1);
        1
    }))
    .unwrap_or(0)
}

#[unsafe(no_mangle)]
pub extern "C" fn vecto_text_shape(input: *const ShapeInput, output: *mut ShapeResult) -> u32 {
    if input.is_null() || output.is_null() {
        return 1;
    }
    let result = catch_unwind(AssertUnwindSafe(|| shape(unsafe { &*input })))
        .map_err(|_| "text engine panicked".to_string())
        .and_then(|value| value);
    let value = match result {
        Ok(value) => value,
        Err(error) => error_result(error),
    };
    let status = value.status;
    unsafe {
        output.write(value);
    }
    status
}

#[unsafe(no_mangle)]
pub extern "C" fn vecto_text_shape_result_free(result: *mut ShapeResult) {
    if result.is_null() {
        return;
    }
    let result = unsafe { &mut *result };
    unsafe {
        reclaim(result.glyphs, result.glyph_count);
        reclaim(result.commands, result.command_count);
        reclaim(result.logical_carets, result.logical_caret_count);
        reclaim(result.visual_carets, result.visual_caret_count);
        reclaim(result.lines, result.line_count);
        reclaim(result.error_utf8, result.error_length);
    }
    *result = ShapeResult::default();
}

mod frozen;
include!("tests.rs");
#[cfg(test)]
mod typography_tests;
