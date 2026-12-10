use super::*;

pub(crate) struct Prepared {
    pub content: String,
    pub spans: Vec<StyleSpan>,
    starts: Vec<usize>, ends: Vec<usize>,
    pub shifts: Vec<(std::ops::Range<usize>, f32)>,
    width_scales: Vec<(std::ops::Range<usize>, f32)>,
}
impl Prepared {
    pub fn source_range(&self, range: std::ops::Range<usize>) -> std::ops::Range<usize> {
        self.starts[range.start]..if range.end > range.start { self.ends[range.end - 1] } else { self.starts[range.end] }
    }
    pub fn shift(&self, byte: usize) -> f32 {
        self.shifts.iter().find(|(range, _)| range.contains(&byte)).map_or(0., |(_, v)| *v)
    }
    pub fn line_metrics(&self, line: &parley::layout::Line<'_, [u8; 4]>) -> parley::layout::LineMetrics {
        let mut metrics = *line.metrics();
        if self.width_scales.is_empty() { return metrics; }
        let (mut ascent, mut descent) = (0f32, 0f32);
        for run in line.runs() {
            let scale = self.width_scales.iter().find(|(range, _)| range.contains(&run.text_range().start)).map_or(1., |(_, scale)| *scale);
            ascent = ascent.max(run.metrics().ascent / scale);
            descent = descent.max(run.metrics().descent / scale);
        }
        // Horizontal sizing supplies advances before wrapping, but must not
        // move the baseline or shrink the vertical line metrics.
        metrics.baseline += ((ascent - descent) - (metrics.ascent - metrics.descent)) * 0.5;
        metrics.ascent = ascent; metrics.descent = descent;
        metrics.leading = metrics.line_height - ascent - descent;
        metrics.block_min_coord = metrics.baseline - ascent - (metrics.leading * 0.5).max(0.);
        metrics.block_max_coord = metrics.baseline + descent + (metrics.leading * 0.5).max(0.);
        metrics
    }
    fn append(&mut self, text: &str, start: usize, end: usize) {
        self.content.push_str(text);
        self.starts.extend(std::iter::repeat_n(start, text.len()));
        self.ends.extend(std::iter::repeat_n(end, text.len()));
    }
}

pub(crate) fn prepare(input: &ShapeInput, content: &str, family: &str, style: &str,
    spans: &[StyleSpan], engine: &mut ShapeEngine) -> Result<Prepared, String> {
    let base = input.typography;
    if !base.valid() || spans.iter().any(|s| s.has_typography != 0 && !s.typography.valid()) {
        return Err("Invalid typography layout values".into());
    }
    let needs_fallback = base.caps != 0 || base.script != 0 || input.stretch != 100 ||
        spans.iter().any(|s| (s.has_typography != 0 && (s.typography.caps != 0 || s.typography.script != 0)) || (s.has_font != 0 && s.stretch != 100));
    let mut capabilities = Vec::new();
    let mut widths = Vec::new();
    if needs_fallback {
        let mut probe = layout::unbroken(input, content, family, style, spans, engine, &[])?;
        probe.break_all_lines(None);
        for line in probe.lines() { for run in line.runs() {
            let font = run.font();
            if let Ok(face) = FontRef::from_index(font.data.as_ref(), font.index) {
                capabilities.push((run.text_range(), [supports(&face, b"smcp"), supports(&face, b"c2sc"),
                    supports(&face, b"sups"), supports(&face, b"subs")]));
                let requested = spans.iter().find(|s| s.has_font != 0 && s.start <= run.text_range().start && run.text_range().start < s.end)
                    .map_or(input.stretch, |s| s.stretch) as f32;
                if requested != 100. {
                    // Prefer a real width face/axis; synthesize only its missing
                    // width so static families still respond to Font Width.
                    let native = face.axes().get_by_tag(skrifa::Tag::new(b"wdth"))
                        .map_or_else(|| face.attributes().stretch.percentage(), |axis| requested.clamp(axis.min_value(), axis.max_value()));
                    widths.push((run.text_range(), requested / native.max(1.)));
                }
            }
        }}
    }
    let mut result = Prepared { content: String::new(), spans: Vec::new(), starts: Vec::new(), ends: Vec::new(), shifts: Vec::new(), width_scales: Vec::new() };
    let word_starts: std::collections::HashSet<_> = content.unicode_word_indices().map(|(p, _)| p).collect();
    let mut paragraph_start = true;
    let mut forced_direction = false;
    for (offset, ch) in content.char_indices() {
        let format = at(input, spans, offset);
        let start = result.content.len();
        if paragraph_start && format.direction != 0 {
            result.append(if format.direction == 1 { "\u{202a}\u{200e}" } else { "\u{202b}\u{200f}" }, offset, offset);
            forced_direction = true;
        }
        if ch == '\n' && forced_direction {
            result.append("\u{202c}", offset, offset); forced_direction = false;
        }
        let support = capabilities.iter().find(|(range, _)| range.contains(&offset)).map_or([false; 4], |(_, value)| *value);
        let mut display: String = match format.capitalization {
            1 => ch.to_uppercase().collect(), 2 => ch.to_lowercase().collect(),
            3 if word_starts.contains(&offset) => ch.to_uppercase().collect(),
            3 => ch.to_lowercase().collect(), _ => ch.to_string(),
        };
        let mut scale = 1.; let mut shift = 0.;
        if format.caps != 0 && ((!support[0] && ch.is_lowercase()) || (format.caps == 2 && !support[1] && ch.is_uppercase())) {
            display = display.to_uppercase(); scale *= 0.75;
        }
        if (format.script == 1 && !support[2]) || (format.script == 2 && !support[3]) {
            scale *= 0.65;
            shift = size_at(input, spans, offset) * if format.script == 1 { 0.4 } else { -0.2 };
        }
        result.append(&display, offset, offset + ch.len_utf8());
        let end = result.content.len();
        let source_span = spans.iter().find(|s| s.start <= offset && offset < s.end);
        let mut span = source_span.copied().unwrap_or(StyleSpan { start, end, family_utf8: ptr::null(), family_length: 0,
            style_utf8: ptr::null(), style_length: 0, weight: 0., stretch: 0, size: 0., has_font: 0, has_size: 0,
            has_typography: 0, reserved: [0; 5], typography: base });
        span.start = start; span.end = end;
        let width_scale = widths.iter().find(|(range, _)| range.contains(&offset)).map_or(1., |(_, scale)| *scale);
        if width_scale != 1. {
            span.typography = format; span.typography.scale_x *= width_scale; span.has_typography = 1;
            if let Some((range, _)) = result.width_scales.last_mut().filter(|(range, scale)| range.end == start && *scale == width_scale) {
                range.end = end;
            } else { result.width_scales.push((start..end, width_scale)); }
        }
        if scale != 1. { span.size = size_at(input, spans, offset) * scale; span.has_size = 1; }
        if shift != 0. { result.shifts.push((start..end, shift)); }
        if span.has_font != 0 || span.has_size != 0 || span.has_typography != 0 {
            // Coalesce equal adjacent character styles: a capitalization mapping
            // must not turn every character into an independent shaping run.
            let same = result.spans.last().is_some_and(|last|
                last.end == start && last.family_utf8 == span.family_utf8 && last.style_utf8 == span.style_utf8
                && last.weight == span.weight && last.stretch == span.stretch && last.size == span.size
                && last.has_font == span.has_font && last.has_size == span.has_size && last.has_typography == span.has_typography
                && last.typography == span.typography);
            if same { result.spans.last_mut().unwrap().end = end; } else { result.spans.push(span); }
        }
        paragraph_start = ch == '\n';
    }
    if forced_direction { result.append("\u{202c}", content.len(), content.len()); }
    result.starts.push(content.len()); result.ends.push(content.len());
    Ok(result)
}
