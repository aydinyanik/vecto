use super::*;
use parley::layout::{BreakReason, YieldData};
use parley::style::{FontFeatures, OverflowWrap};

pub(super) fn unbroken(input: &ShapeInput, content: &str, family: &str, style: &str,
    spans: &[StyleSpan], engine: &mut ShapeEngine, tabs: &[(std::ops::Range<usize>, f32)]) -> Result<parley::Layout<[u8; 4]>, String> {
    let family = engine.family_aliases.get(family).map(String::as_str).unwrap_or(family);
    let families = [FontFamilyName::Named(Cow::Borrowed(family)), FontFamilyName::Named(Cow::Borrowed("Noto Sans")),
        FontFamilyName::Named(Cow::Borrowed("Noto Sans Arabic"))];
    let mut builder = engine.layouts.ranged_builder(&mut engine.fonts, content, 1.0, false);
    builder.push_default(FontFamily::from(&families[..]));
    builder.push_default(StyleProperty::FontWeight(FontWeight::new(input.weight)));
    builder.push_default(StyleProperty::FontWidth(FontWidth::from_ratio(f32::from(input.stretch) / 100.)));
    builder.push_default(StyleProperty::FontStyle(portable_font_style(style)));
    builder.push_default(StyleProperty::OverflowWrap(OverflowWrap::Anywhere));
    let base = input.typography;
    let properties = |t: Typography, size: f32| -> Vec<StyleProperty<'static, [u8; 4]>> {
        vec![StyleProperty::FontSize(size * t.scale_x),
            StyleProperty::LetterSpacing(t.tracking + if t.kerning == 2 { t.pair_adjustment } else { 0. }),
            StyleProperty::WordSpacing(t.word_spacing),
            StyleProperty::LineHeight(LineHeight::Absolute(size * t.leading * t.scale_y)),
            StyleProperty::FontFeatures(FontFeatures::Source(Cow::Owned(t.features())))]
    };
    for property in properties(base, input.size) { builder.push_default(property); }
    for span in spans {
        let range = span.start..span.end;
        if span.has_font != 0 {
            let family = text(span.family_utf8, span.family_length, "span font family")?;
            let family = engine.family_aliases.get(family).map(String::as_str).unwrap_or(family);
            let style = text(span.style_utf8, span.style_length, "span font style")?;
            let families = [FontFamilyName::Named(Cow::Borrowed(family)), FontFamilyName::Named(Cow::Borrowed("Noto Sans")),
                FontFamilyName::Named(Cow::Borrowed("Noto Sans Arabic"))];
            builder.push(StyleProperty::FontFamily(FontFamily::from(&families[..])), range.clone());
            builder.push(StyleProperty::FontWeight(FontWeight::new(span.weight)), range.clone());
            builder.push(StyleProperty::FontWidth(FontWidth::from_ratio(f32::from(span.stretch) / 100.)), range.clone());
            builder.push(StyleProperty::FontStyle(portable_font_style(style)), range.clone());
        }
        if span.has_typography != 0 || span.has_size != 0 {
            for property in properties(if span.has_typography != 0 { span.typography } else { base },
                if span.has_size != 0 { span.size } else { input.size }) { builder.push(property, range.clone()); }
        }
    }
    for (range, spacing) in tabs { builder.push(StyleProperty::LetterSpacing(*spacing), range.clone()); }
    Ok(builder.build(content))
}

fn break_paragraphs(input: &ShapeInput, content: &str, spans: &[StyleSpan], layout: &mut parley::Layout<[u8; 4]>) {
    let starts: Vec<_> = std::iter::once(0).chain(content.match_indices('\n').map(|(p, _)| p + 1)).collect();
    let mut paragraph = 0;
    let mut first = true;
    let mut breaker = layout.break_lines();
    let area = input.layout_mode == 1;
    let width = if area { input.frame_width } else { f32::MAX };
    breaker.state_mut().set_layout_max_advance(width);
    loop {
        let format = at(input, spans, starts[paragraph.min(starts.len() - 1)]);
        let left = format.indent_left + if first { format.indent_first } else { 0. };
        breaker.state_mut().set_line_max_advance((width - left - format.indent_right).max(0.01));
        breaker.state_mut().set_line_x(left);
        if first {
            let y = breaker.state().line_y() + f64::from(format.paragraph_before);
            breaker.state_mut().set_line_y(y);
        }
        let Some(yielded) = breaker.break_next() else { break; };
        if let YieldData::LineBreak(line) = yielded {
            first = line.reason == BreakReason::Explicit;
            if first {
                let y = breaker.state().line_y() + f64::from(format.paragraph_after);
                breaker.state_mut().set_line_y(y);
                paragraph += 1;
            }
        }
    }
    breaker.finish();
}

pub(crate) fn build(input: &ShapeInput, content: &str, family: &str, style: &str,
    spans: &[StyleSpan], engine: &mut ShapeEngine) -> Result<parley::Layout<[u8; 4]>, String> {
    let mut tabs = Vec::new();
    let mut layout = unbroken(input, content, family, style, spans, engine, &tabs)?;
    // Tab advances are measured in the line's own coordinate space. Resolving
    // them through the builder also feeds the correct width back into wrapping.
    for pass in 0..8 {
        break_paragraphs(input, content, spans, &mut layout);
        if !content.contains('\t') { break; }
        let mut resolved = Vec::new();
        for line in layout.lines() {
            let mut x = 0.;
            for run in line.runs() { for cluster in run.visual_clusters() {
                let range = cluster.text_range();
                if content.get(range.clone()) == Some("\t") {
                    let format = at(input, spans, range.start);
                    let prior = tabs.iter().find(|(r, _)| *r == range).map_or(format.tracking, |(_, v)| *v);
                    let spacing = prior + format.next_tab(x) - x - cluster.advance();
                    resolved.push((range, spacing));
                }
                x += cluster.advance();
            }}
        }
        if resolved.len() == tabs.len() && resolved.iter().zip(&tabs).all(|((a, x), (b, y))| a == b && (x - y).abs() < 0.01) { break; }
        if pass == 7 { return Err("Tab layout did not converge within the interactive layout budget".into()); }
        tabs = resolved;
        layout = unbroken(input, content, family, style, spans, engine, &tabs)?;
    }
    layout.align(Alignment::Left, AlignmentOptions::default());
    Ok(layout)
}

pub(crate) fn line_adjustment(input: &ShapeInput, content: &str, spans: &[StyleSpan],
    line: &parley::layout::Line<'_, [u8; 4]>, point_width: f32) -> (f32, f32, usize) {
    let metrics = line.metrics();
    let paragraph_start = content[..line.text_range().start].rfind('\n').map_or(0, |p| p + 1);
    let format = at(input, spans, paragraph_start);
    let width = if input.layout_mode == 1 { metrics.inline_max_coord - metrics.inline_min_coord }
        else { point_width - metrics.inline_min_coord };
    let trailing = content.get(line.text_range()).unwrap_or("").trim_end_matches(['\n', '\r']);
    let nonspace_end = line.text_range().start + trailing.trim_end().len();
    let mut advance = 0.; let mut spaces = 0;
    for run in line.runs() { for cluster in run.visual_clusters() {
        let range = cluster.text_range();
        if range.start < nonspace_end {
            advance += cluster.advance();
            if content.get(range).is_some_and(|s| s == " ") { spaces += 1; }
        }
    }}
    let remaining = (width - advance).max(0.);
    if input.layout_mode == 1 && format.justify != 0 && line.break_reason() == BreakReason::Regular && spaces > 0 {
        (0., remaining / spaces as f32, nonspace_end)
    } else {
        (match format.alignment { 1 => remaining * 0.5, 2 => remaining, _ => 0. }, 0., nonspace_end)
    }
}
