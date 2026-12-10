use super::*;
#[path = "typography_layout.rs"] mod layout;
#[path = "typography_prepare.rs"] mod prepare;
pub(super) use layout::{build, line_adjustment};
pub(super) use prepare::prepare;

#[derive(Clone, Copy, Debug, PartialEq)]
#[repr(C)]
pub struct Typography {
    pub tracking: f32, pub leading: f32, pub word_spacing: f32, pub pair_adjustment: f32,
    pub slant: f32, pub baseline_shift: f32, pub scale_x: f32, pub scale_y: f32,
    pub paragraph_before: f32, pub paragraph_after: f32,
    pub indent_left: f32, pub indent_right: f32, pub indent_first: f32,
    pub tab_interval: f32, pub tab_stops: *const f32, pub tab_count: usize,
    pub features: u32, pub stylistic_sets: u32,
    pub capitalization: u8, pub caps: u8, pub script: u8, pub kerning: u8,
    pub alignment: u8, pub justify: u8, pub direction: u8, pub reserved: u8,
}
impl Default for Typography {
    fn default() -> Self {
        Self { tracking: 0., leading: 1.2, word_spacing: 0., pair_adjustment: 0.,
            slant: 0., baseline_shift: 0., scale_x: 1., scale_y: 1.,
            paragraph_before: 0., paragraph_after: 0., indent_left: 0., indent_right: 0., indent_first: 0.,
            tab_interval: 96., tab_stops: ptr::null(), tab_count: 0, features: 5, stylistic_sets: 0,
            capitalization: 0, caps: 0, script: 0, kerning: 0, alignment: 0, justify: 0, direction: 0, reserved: 0 }
    }
}
impl Typography {
    pub fn valid(&self) -> bool {
        [self.tracking, self.leading, self.word_spacing, self.pair_adjustment, self.slant,
            self.baseline_shift, self.scale_x, self.scale_y, self.paragraph_before, self.paragraph_after,
            self.indent_left, self.indent_right, self.indent_first, self.tab_interval]
            .iter().all(|v| v.is_finite()) && self.scale_x > 0. && self.scale_y > 0.
            && self.tab_interval > 0. && self.slant.abs() <= 80. && self.capitalization <= 3
            && self.caps <= 2 && self.script <= 2 && self.kerning <= 2 && self.alignment <= 2
            && self.justify <= 1 && self.direction <= 2 && (self.tab_count == 0 || !self.tab_stops.is_null())
            && self.tab_count <= 1024
    }
    pub fn features(&self) -> String {
        let mut result = format!("'kern' {}, 'liga' {}, 'clig' {}, 'dlig' {}, 'calt' {}, 'frac' {}, 'zero' {}",
            u8::from(self.kerning == 0), self.features & 1, self.features & 1,
            (self.features >> 1) & 1, (self.features >> 2) & 1, (self.features >> 3) & 1, (self.features >> 4) & 1);
        for (tag, enabled) in [("smcp", self.caps != 0), ("c2sc", self.caps == 2),
            ("sups", self.script == 1), ("subs", self.script == 2),
            ("lnum", (self.features >> 8) & 3 == 1), ("onum", (self.features >> 8) & 3 == 2),
            ("pnum", (self.features >> 10) & 3 == 1), ("tnum", (self.features >> 10) & 3 == 2)] {
            result.push_str(&format!(", '{tag}' {}", u8::from(enabled)));
        }
        for set in 1..=20 {
            result.push_str(&format!(", 'ss{set:02}' {}", (self.stylistic_sets >> (set - 1)) & 1));
        }
        result
    }
    pub fn next_tab(&self, x: f32) -> f32 {
        let stops = if self.tab_count == 0 { &[] } else { unsafe { slice::from_raw_parts(self.tab_stops, self.tab_count) } };
        stops.iter().copied().find(|stop| *stop > x + 0.01)
            .unwrap_or_else(|| ((x / self.tab_interval).floor() + 1.) * self.tab_interval)
    }
}

pub(super) fn at(input: &ShapeInput, spans: &[StyleSpan], byte: usize) -> Typography {
    spans.iter().find(|s| s.has_typography != 0 && s.start <= byte && byte < s.end)
        .map_or(input.typography, |s| s.typography)
}
pub(super) fn size_at(input: &ShapeInput, spans: &[StyleSpan], byte: usize) -> f32 {
    spans.iter().find(|s| s.has_size != 0 && s.start <= byte && byte < s.end).map_or(input.size, |s| s.size)
}

pub(super) fn supports(face: &FontRef<'_>, tag: &[u8; 4]) -> bool {
    use skrifa::raw::types::Tag;
    for table in [b"GSUB", b"GPOS"] {
        let Some(data) = face.table_data(Tag::new(table)) else { continue; };
        let bytes = data.as_bytes();
        let word = |offset| bytes.get(offset..offset + 2).map(|s| u16::from_be_bytes([s[0], s[1]]) as usize);
        let Some(offset) = word(6) else { continue; };
        let Some(count) = word(offset) else { continue; };
        for index in 0..count {
            if bytes.get(offset + 2 + index * 6..offset + 6 + index * 6) == Some(tag.as_slice()) { return true; }
        }
    }
    false
}

pub(super) fn transform_commands(commands: &mut [PathCommand], x: f32, baseline: f32,
    style: Typography, extra_shift: f32) {
    let ratio = f64::from(style.scale_y / style.scale_x);
    let shear = f64::from(style.slant).to_radians().tan();
    let shift = f64::from(style.baseline_shift + extra_shift);
    for command in commands {
        // The bridge contains cubic curves only: verb 2 has two controls AND
        // an endpoint; verb 3 closes the contour without adding a point.
        let count = match command.verb { 0 | 1 => 1, 2 => 3, _ => 0 };
        for (index, (px, py)) in [(&mut command.x1, &mut command.y1), (&mut command.x2, &mut command.y2),
            (&mut command.x3, &mut command.y3)].into_iter().enumerate() {
            if index >= count { break; }
            let dy = (*py - f64::from(baseline)) * ratio;
            *px = f64::from(x) + (*px - f64::from(x)) - dy * shear;
            *py = f64::from(baseline) + dy - shift;
        }
    }
}

pub(super) fn decoration(commands: &mut Vec<PathCommand>, x: f32, baseline: f32, advance: f32, size: f32,
    style: Typography) {
    for (bit, offset) in [(5, 0.12), (6, -0.3)] {
        if style.features & (1 << bit) == 0 { continue; }
        let y = baseline + size * offset - style.baseline_shift;
        let thickness = (size * 0.05).max(0.5);
        for (verb, px, py) in [(0, x, y), (1, x + advance, y), (1, x + advance, y + thickness), (1, x, y + thickness), (3, 0., 0.)] {
            commands.push(PathCommand { verb, reserved: [0; 7], x1: f64::from(px), y1: f64::from(py), x2: 0., y2: 0., x3: 0., y3: 0. });
        }
    }
}

pub(super) fn command_bounds(commands: &[PathCommand]) -> Option<(f64, f64, f64, f64)> {
    let mut bounds: Option<(f64, f64, f64, f64)> = None;
    for c in commands {
        let count = match c.verb { 0 | 1 => 1, 2 => 3, _ => 0 };
        for (x, y) in [(c.x1, c.y1), (c.x2, c.y2), (c.x3, c.y3)].into_iter().take(count) {
            bounds = Some(bounds.map_or((x, y, x, y), |b| (b.0.min(x), b.1.min(y), b.2.max(x), b.3.max(y))));
        }
    }
    bounds
}
