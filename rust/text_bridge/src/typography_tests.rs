use super::*;

fn input(content: &str) -> ShapeInput {
    ShapeInput { abi_version: ABI, utf8: content.as_ptr(), utf8_length: content.len(),
        family_utf8: b"Noto Sans".as_ptr(), family_length: 9, style_utf8: b"Regular".as_ptr(), style_length: 7,
        weight: 400., stretch: 100, size: 32., tracking: 0., leading: 1.2, frame_width: 230., frame_height: 1000.,
        alignment: 0, layout_mode: 1, reserved: [0;6], typography: Typography::default(), spans: ptr::null(), span_count: 0,
        frozen_fonts: ptr::null(), frozen_font_count: 0, font_sink: None, font_sink_context: ptr::null_mut(),
        frozen_families: ptr::null(), frozen_family_count: 0, font_family_sink: None, font_collection_mode: 0 }
}
fn geometry(input: &ShapeInput) -> (Vec<Glyph>, Vec<PathCommand>, Vec<Line>, Vec<u32>) {
    let mut result = shape(input).unwrap();
    let output = unsafe { (slice::from_raw_parts(result.glyphs,result.glyph_count).to_vec(),
        slice::from_raw_parts(result.commands,result.command_count).to_vec(),
        slice::from_raw_parts(result.lines,result.line_count).to_vec(),
        slice::from_raw_parts(result.logical_carets,result.logical_caret_count).to_vec()) };
    vecto_text_shape_result_free(&mut result); output
}
fn x_values(commands: &[PathCommand]) -> Vec<f64> {
    commands.iter().filter(|c| c.verb != 3).map(|c| c.x1).collect()
}

#[test]
fn fractional_variable_weight_and_geometric_slant_change_real_outlines() {
    let font = include_bytes!("../../../assets/fonts/Cantarell-VF.otf");
    let frozen = [FontBytes { data: font.as_ptr(), length: font.len() }];
    let mut request = input("Heading"); request.layout_mode = 0;
    request.family_utf8 = b"Cantarell".as_ptr(); request.family_length = 9;
    request.frozen_fonts = frozen.as_ptr(); request.frozen_font_count = 1;
    request.weight = 200.; let thin = geometry(&request);
    request.weight = 450.75; let middle = geometry(&request);
    request.weight = 451.25; let adjacent = geometry(&request);
    request.weight = 800.; let thick = geometry(&request);
    assert_ne!(x_values(&thin.1), x_values(&middle.1));
    assert_ne!(x_values(&middle.1), x_values(&adjacent.1));
    assert_ne!(x_values(&middle.1), x_values(&thick.1));
    request.typography.slant = 12.5; let slanted = geometry(&request);
    assert_eq!(thick.0.iter().map(|g| g.glyph_id).collect::<Vec<_>>(), slanted.0.iter().map(|g| g.glyph_id).collect::<Vec<_>>());
    assert_ne!(x_values(&thick.1), x_values(&slanted.1));
    assert_eq!(thick.1.iter().map(|c| c.y1).collect::<Vec<_>>(), slanted.1.iter().map(|c| c.y1).collect::<Vec<_>>());
    let baseline = f64::from(thick.2[0].baseline);
    let shear = f64::from(request.typography.slant).to_radians().tan();
    assert!(thick.1.iter().any(|command| command.verb == 2));
    for (before, after) in thick.1.iter().zip(&slanted.1) {
        assert_eq!(before.verb, after.verb);
        let count = match before.verb { 0 | 1 => 1, 2 => 3, 3 => 0, _ => panic!("invalid path verb") };
        for ((x, y), (sx, sy)) in [(before.x1,before.y1), (before.x2,before.y2), (before.x3,before.y3)]
            .into_iter().zip([(after.x1,after.y1), (after.x2,after.y2), (after.x3,after.y3)]).take(count) {
            assert_eq!(sy, y, "slant preserves the height of every curve point");
            assert!((sx - (x - (y - baseline) * shear)).abs() < 1e-6,
                "both controls and the cubic endpoint must follow the same shear");
        }
    }
}

#[test]
fn static_font_width_changes_geometry_and_wrapping_without_changing_height() {
    let frozen = [FontBytes { data: PINNED_SANS.as_ptr(), length: PINNED_SANS.len() }];
    let mut request = input("Heading"); request.layout_mode = 0;
    request.frozen_fonts = frozen.as_ptr(); request.frozen_font_count = 1;
    let normal = geometry(&request);
    request.stretch = 50;
    let narrow = geometry(&request);
    assert!((narrow.2[0].width - normal.2[0].width * 0.5).abs() < 0.02);
    assert_eq!(normal.1.len(), narrow.1.len());
    for (before, after) in normal.1.iter().zip(&narrow.1) {
        let count = match before.verb { 0 | 1 => 1, 2 => 3, _ => 0 };
        for ((x, y), (nx, ny)) in [(before.x1,before.y1), (before.x2,before.y2), (before.x3,before.y3)]
            .into_iter().zip([(after.x1,after.y1), (after.x2,after.y2), (after.x3,after.y3)]).take(count) {
            assert!((nx - x * 0.5).abs() < 0.02);
            assert!((ny - y).abs() < 0.02, "width must preserve vertical placement: {ny} vs {y}");
        }
    }
    let content = "one two three four five six seven eight nine ten";
    request.utf8 = content.as_ptr(); request.utf8_length = content.len(); request.layout_mode = 1;
    let narrow = geometry(&request);
    request.stretch = 100;
    assert!(narrow.2.len() < geometry(&request).2.len(), "width participates in area-text wrapping");
}

#[test]
fn justification_keeps_final_paragraph_alignment_and_uses_indented_width() {
    let frozen = [FontBytes { data: PINNED_SANS.as_ptr(), length: PINNED_SANS.len() }];
    let mut request = input("one two three four five six seven eight nine ten\nlast");
    request.frozen_fonts = frozen.as_ptr(); request.frozen_font_count = 1;
    request.typography.justify = 1;
    request.typography.indent_left = 10.; request.typography.indent_right = 20.;
    let left = geometry(&request); assert!(left.2.len() > 3);
    assert!((left.0[0].x - 10.).abs() < 0.01, "left indent applied once: {}", left.0[0].x);
    request.alignment = 1; let center = geometry(&request);
    request.alignment = 2; let right = geometry(&request);
    let first_line = &left.2[0];
    let last_word = left.0.iter().filter(|g| g.byte_start < first_line.byte_end && g.byte_start >= 4).last().unwrap();
    assert!(last_word.x > 10.);
    assert_eq!(left.0[0].x, center.0[0].x);
    let line = left.2.last().unwrap();
    let at_last = |glyphs: &[Glyph]| glyphs.iter().find(|g| g.byte_start == line.byte_start).unwrap().x;
    let remaining = 200. - line.width;
    assert!((at_last(&center.0) - at_last(&left.0) - remaining * 0.5).abs() < 0.02);
    assert!((at_last(&right.0) - at_last(&left.0) - remaining).abs() < 0.02);
    let final_nonspace = left.0.iter().take_while(|g| g.byte_start < first_line.byte_end)
        .filter(|g| request.utf8_length > g.byte_start as usize && unsafe { *request.utf8.add(g.byte_start as usize) } != b' ').last().unwrap();
    assert!((final_nonspace.x + final_nonspace.advance - 210.).abs() < 0.03, "justified line fills usable width");
}

#[test]
fn transformed_case_retains_source_offsets_and_character_and_paragraph_spacing() {
    let frozen = [FontBytes { data: PINNED_SANS.as_ptr(), length: PINNED_SANS.len() }];
    let content = "aß fi\nsecond\tword";
    let mut request = input(content); request.layout_mode = 0;
    request.frozen_fonts = frozen.as_ptr(); request.frozen_font_count = 1;
    let plain = geometry(&request);
    request.typography.capitalization = 1; request.typography.slant = 10.;
    request.typography.paragraph_before = 9.; request.typography.paragraph_after = 13.;
    request.typography.tab_interval = 180.;
    let changed = geometry(&request);
    assert_eq!(plain.3,changed.3);
    assert!(changed.0.iter().all(|g| content.is_char_boundary(g.byte_start as usize) && content.is_char_boundary(g.byte_end as usize)));
    assert!(changed.0.iter().filter(|g| g.byte_start == 1 && g.byte_end == 3).count() >= 2);
    assert!((changed.2[0].baseline - plain.2[0].baseline - 9.).abs() < 0.01);
    assert!((changed.2[1].baseline - plain.2[1].baseline - 31.).abs() < 0.01);
    let word = content.find("word").unwrap() as u32;
    assert!((changed.0.iter().find(|g| g.byte_start == word).unwrap().x - 180.).abs() < 0.02);
    request = input("fi fi"); request.layout_mode = 0;
    request.frozen_fonts = frozen.as_ptr(); request.frozen_font_count = 1;
    let ligatures = geometry(&request);
    request.typography.features = 0; request.typography.word_spacing = 11.;
    let separate = geometry(&request);
    assert!(separate.0.len() > ligatures.0.len());
    assert!(separate.2[0].width > ligatures.2[0].width + 10.);
}
