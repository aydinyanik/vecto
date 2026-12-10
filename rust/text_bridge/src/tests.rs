#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn shapes_ligature_arabic_combining_and_bidi_without_unwinding() {
        let content = "office مرحبا a\u{301}";
        let family = "Noto Sans";
        let style = "Regular";
        let input = ShapeInput {
            abi_version: ABI,
            utf8: content.as_ptr(),
            utf8_length: content.len(),
            family_utf8: family.as_ptr(),
            family_length: family.len(),
            style_utf8: style.as_ptr(),
            style_length: style.len(),
            weight: 400.,
            stretch: 100,
            size: 48.0,
            tracking: 0.0,
            leading: 1.2,
            frame_width: 0.0,
            frame_height: 0.0,
            alignment: 0,
            layout_mode: 0,
            reserved: [0; 6],
            typography: Typography::default(),
            spans: ptr::null(),
            span_count: 0,
            frozen_fonts: ptr::null(),
            frozen_font_count: 0,
            font_sink: None,
            font_sink_context: ptr::null_mut(),
            frozen_families: ptr::null(), frozen_family_count: 0, font_family_sink: None, font_collection_mode: 0,
        };
        let result = shape(&input).unwrap();
        assert!(!result.glyphs.is_null());
        assert!(result.glyph_count > 0);
        let mut result = result;
        vecto_text_shape_result_free(&mut result);
    }

    #[test]
    fn process_local_font_registration_shapes_the_requested_family() {
        let mut font = PINNED_SANS.to_vec();
        let source_name = "Noto Sans"
            .encode_utf16()
            .flat_map(u16::to_be_bytes)
            .collect::<Vec<_>>();
        let preview_name = "VectoSans"
            .encode_utf16()
            .flat_map(u16::to_be_bytes)
            .collect::<Vec<_>>();
        for start in 0..=font.len() - source_name.len() {
            if font[start..start + source_name.len()] == source_name {
                font[start..start + source_name.len()].copy_from_slice(&preview_name);
            }
        }
        let registration = vecto_text_register_font(font.as_ptr(), font.len());
        assert_ne!(registration, 0);
        let content = "Preview";
        let family = "VectoSans";
        let style = "Regular";
        let input = ShapeInput {
            abi_version: ABI,
            utf8: content.as_ptr(),
            utf8_length: content.len(),
            family_utf8: family.as_ptr(),
            family_length: family.len(),
            style_utf8: style.as_ptr(),
            style_length: style.len(),
            weight: 400.,
            stretch: 100,
            size: 32.0,
            tracking: 0.0,
            leading: 1.2,
            frame_width: 0.0,
            frame_height: 0.0,
            alignment: 0,
            layout_mode: 0,
            reserved: [0; 6],
            typography: Typography::default(),
            spans: ptr::null(),
            span_count: 0,
            frozen_fonts: ptr::null(),
            frozen_font_count: 0,
            font_sink: None,
            font_sink_context: ptr::null_mut(),
            frozen_families: ptr::null(), frozen_family_count: 0, font_family_sink: None, font_collection_mode: 0,
        };
        let mut result = shape(&input).unwrap();
        assert_eq!(result.fallback_used, 0);
        let expected = result.fingerprint;
        vecto_text_shape_result_free(&mut result);
        assert_eq!(vecto_text_unregister_font(registration), 1);
        assert_eq!(vecto_text_unregister_font(registration), 0);
        // Captured bytes still shape identically after the mutable registry loses
        // the face; no installed or process-local fallback may enter this call.
        let fonts = [FontBytes { data: font.as_ptr(), length: font.len() }];
        let input = ShapeInput { frozen_fonts: fonts.as_ptr(), frozen_font_count: 1, ..input };
        let mut frozen = shape(&input).unwrap();
        assert_eq!(frozen.fallback_used, 0);
        assert_eq!(frozen.fingerprint, expected);
        vecto_text_shape_result_free(&mut frozen);
        let local = ShapeInput { font_collection_mode: 1, ..input };
        let mut bound = shape(&local).unwrap();
        assert_eq!(bound.fingerprint, expected);
        vecto_text_shape_result_free(&mut bound);
        let unrelated = ShapeInput { frozen_fonts: ptr::null(), frozen_font_count: 0, ..input };
        let mut unbound = shape(&unrelated).unwrap();
        assert_ne!(unbound.fallback_used, 0, "document font must not leak into the shared registry");
        vecto_text_shape_result_free(&mut unbound);
        let missing = ShapeInput { frozen_font_count: 0, ..input };
        assert!(shape(&missing).is_err());

        // A system alias can select a face whose bytes do not contain that name.
        // The captured mapping must survive removal of the live font registry.
        let mut preferred = shape(&input).unwrap();
        assert!(preferred.glyph_count > 0 && preferred.command_count > 0);
        let expected = unsafe { std::slice::from_raw_parts(preferred.glyphs, preferred.glyph_count) }
            .iter().map(|g| (g.glyph_id, g.face_fingerprint, g.x, g.y, g.advance))
            .collect::<Vec<_>>();
        let glyph_count = preferred.glyph_count;
        let command_count = preferred.command_count;
        vecto_text_shape_result_free(&mut preferred);
        let alias = "VectoSans Black";
        let families = [FontFamilyAlias { requested_utf8: alias.as_ptr(), requested_length: alias.len(),
            resolved_utf8: family.as_ptr(), resolved_length: family.len() }];
        let input = ShapeInput {
            family_utf8: alias.as_ptr(), family_length: alias.len(),
            frozen_families: families.as_ptr(), frozen_family_count: 1, ..input
        };
        let mut aliased = shape(&input).unwrap();
        assert_eq!(aliased.fallback_used, 0);
        assert_eq!(aliased.glyph_count, glyph_count);
        assert_eq!(aliased.command_count, command_count);
        let actual = unsafe { std::slice::from_raw_parts(aliased.glyphs, aliased.glyph_count) }
            .iter().map(|g| (g.glyph_id, g.face_fingerprint, g.x, g.y, g.advance))
            .collect::<Vec<_>>();
        assert_eq!(actual, expected);
        vecto_text_shape_result_free(&mut aliased);
    }

    #[test]
    fn portable_bold_condensed_oblique_and_combined_styles_reach_shaping() {
        assert_eq!(
            portable_font_style("Oblique"),
            parley::style::FontStyle::Oblique(None)
        );
        assert_eq!(
            portable_font_style("Bold Italic"),
            parley::style::FontStyle::Italic
        );
        assert_eq!(
            portable_font_style("Light"),
            parley::style::FontStyle::Normal
        );
        let content = "Style";
        let family = "Noto Sans";
        let cases = [
            ("Bold", 700, 100),
            ("Condensed", 400, 75),
            ("Oblique", 400, 100),
            ("Bold Italic", 700, 100),
        ];
        let mut fingerprints = std::collections::HashSet::new();
        for (style, weight, stretch) in cases {
            let input = ShapeInput {
                abi_version: ABI,
                utf8: content.as_ptr(),
                utf8_length: content.len(),
                family_utf8: family.as_ptr(),
                family_length: family.len(),
                style_utf8: style.as_ptr(),
                style_length: style.len(),
                weight: weight as f32,
                stretch,
                size: 32.0,
                tracking: 0.0,
                leading: 1.2,
                frame_width: 0.0,
                frame_height: 0.0,
                alignment: 0,
                layout_mode: 0,
                reserved: [0; 6],
                typography: Typography::default(),
                spans: ptr::null(),
                span_count: 0,
            frozen_fonts: ptr::null(),
            frozen_font_count: 0,
            font_sink: None,
            font_sink_context: ptr::null_mut(),
            frozen_families: ptr::null(), frozen_family_count: 0, font_family_sink: None, font_collection_mode: 0,
            };
            let mut result = shape(&input).unwrap();
            assert!(result.glyph_count > 0);
            assert!(fingerprints.insert(result.fingerprint));
            vecto_text_shape_result_free(&mut result);
        }
    }

    #[test]
    fn requested_italic_or_oblique_changes_outline_geometry() {
        let content = "Heading";
        let family = "Noto Sans";
        let regular_style = "Regular";
        let italic_style = "Italic";
        let make_input = |style: &str| ShapeInput {
            abi_version: ABI,
            utf8: content.as_ptr(),
            utf8_length: content.len(),
            family_utf8: family.as_ptr(),
            family_length: family.len(),
            style_utf8: style.as_ptr(),
            style_length: style.len(),
            weight: 400.,
            stretch: 100,
            size: 32.0,
            tracking: 0.0,
            leading: 1.2,
            frame_width: 0.0,
            frame_height: 0.0,
            alignment: 0,
            layout_mode: 0,
            reserved: [0; 6],
            typography: Typography::default(),
            spans: ptr::null(),
            span_count: 0,
            frozen_fonts: ptr::null(),
            frozen_font_count: 0,
            font_sink: None,
            font_sink_context: ptr::null_mut(),
            frozen_families: ptr::null(), frozen_family_count: 0, font_family_sink: None, font_collection_mode: 0,
        };
        let mut regular = shape(&make_input(regular_style)).unwrap();
        let mut italic = shape(&make_input(italic_style)).unwrap();
        let regular_commands =
            unsafe { slice::from_raw_parts(regular.commands, regular.command_count) };
        let italic_commands =
            unsafe { slice::from_raw_parts(italic.commands, italic.command_count) };
        assert_eq!(regular_commands.len(), italic_commands.len());
        assert!(
            regular_commands
                .iter()
                .zip(italic_commands)
                .any(|(left, right)| (left.x1 - right.x1).abs() > 0.01
                    || (left.x2 - right.x2).abs() > 0.01
                    || (left.x3 - right.x3).abs() > 0.01)
        );
        vecto_text_shape_result_free(&mut regular);
        vecto_text_shape_result_free(&mut italic);
    }

    #[test]
    fn ffi_boxed_results_free_and_reset_every_owned_slice() {
        let content = "office مرحبا a\u{301}";
        let family = "Noto Sans";
        let style = "Regular";
        let input = ShapeInput {
            abi_version: ABI,
            utf8: content.as_ptr(),
            utf8_length: content.len(),
            family_utf8: family.as_ptr(),
            family_length: family.len(),
            style_utf8: style.as_ptr(),
            style_length: style.len(),
            weight: 400.,
            stretch: 100,
            alignment: 0,
            layout_mode: 0,
            reserved: [0; 6],
            typography: Typography::default(),
            size: 24.0,
            tracking: 0.0,
            leading: 1.2,
            frame_width: 0.0,
            frame_height: 0.0,
            spans: ptr::null(),
            span_count: 0,
            frozen_fonts: ptr::null(),
            frozen_font_count: 0,
            font_sink: None,
            font_sink_context: ptr::null_mut(),
            frozen_families: ptr::null(), frozen_family_count: 0, font_family_sink: None, font_collection_mode: 0,
        };
        let mut result = ShapeResult::default();
        assert_eq!(vecto_text_shape(&input, &mut result), 0);
        assert!(
            result.glyph_count > 0 && result.command_count > 0 && result.logical_caret_count > 0
        );
        vecto_text_shape_result_free(&mut result);
        assert!(result.glyphs.is_null() && result.commands.is_null());
        assert!(result.logical_carets.is_null() && result.visual_carets.is_null());
        assert_eq!(
            result.glyph_count
                + result.command_count
                + result.logical_caret_count
                + result.visual_caret_count,
            0
        );
        vecto_text_shape_result_free(&mut result);
    }

    #[test]
    fn thread_local_engine_reuses_normalized_outlines_across_sizes() {
        let content = "H";
        let family = "Noto Sans";
        let style = "Regular";
        let make_input = |size| ShapeInput {
            abi_version: ABI,
            utf8: content.as_ptr(),
            utf8_length: content.len(),
            family_utf8: family.as_ptr(),
            family_length: family.len(),
            style_utf8: style.as_ptr(),
            style_length: style.len(),
            weight: 400.,
            stretch: 100,
            size,
            tracking: 0.0,
            leading: 1.2,
            frame_width: 0.0,
            frame_height: 0.0,
            alignment: 0,
            layout_mode: 0,
            reserved: [0; 6],
            typography: Typography::default(),
            spans: ptr::null(),
            span_count: 0,
            frozen_fonts: ptr::null(),
            frozen_font_count: 0,
            font_sink: None,
            font_sink_context: ptr::null_mut(),
            frozen_families: ptr::null(), frozen_family_count: 0, font_family_sink: None, font_collection_mode: 0,
        };
        let mut small = shape(&make_input(24.0)).unwrap();
        let cache_after_small = SHAPE_ENGINE.with(|engine| engine.borrow().outlines.entries.len());
        let mut large = shape(&make_input(48.0)).unwrap();
        let cache_after_large = SHAPE_ENGINE.with(|engine| engine.borrow().outlines.entries.len());
        assert_eq!(small.glyph_count, 1);
        assert_eq!(large.glyph_count, 1);
        assert_eq!(cache_after_large, cache_after_small);
        let small_width = small.max_x - small.min_x;
        let large_width = large.max_x - large.min_x;
        assert!((large_width / small_width - 2.0).abs() < 0.001);
        vecto_text_shape_result_free(&mut small);
        vecto_text_shape_result_free(&mut large);
    }

    #[test]
    fn area_layout_wraps_to_width_and_stops_after_frame_height() {
        let content = "one two three four five six seven eight nine ten";
        let family = "Noto Sans";
        let style = "Regular";
        let input = ShapeInput {
            abi_version: ABI,
            utf8: content.as_ptr(),
            utf8_length: content.len(),
            family_utf8: family.as_ptr(),
            family_length: family.len(),
            style_utf8: style.as_ptr(),
            style_length: style.len(),
            weight: 400.,
            stretch: 100,
            size: 20.0,
            tracking: 0.0,
            leading: 1.2,
            frame_width: 92.0,
            frame_height: 55.0,
            alignment: 0,
            layout_mode: 1,
            reserved: [0; 6],
            typography: Typography::default(),
            spans: ptr::null(),
            span_count: 0,
            frozen_fonts: ptr::null(),
            frozen_font_count: 0,
            font_sink: None,
            font_sink_context: ptr::null_mut(),
            frozen_families: ptr::null(), frozen_family_count: 0, font_family_sink: None, font_collection_mode: 0,
        };
        let mut result = shape(&input).unwrap();
        let lines = unsafe { slice::from_raw_parts(result.lines, result.line_count) };
        assert!(lines.len() >= 2);
        assert!(
            lines
                .iter()
                .all(|line| line.width <= input.frame_width + 0.01)
        );
        assert!(
            lines
                .iter()
                .all(|line| line.baseline - line.ascent < input.frame_height)
        );
        vecto_text_shape_result_free(&mut result);
    }

    #[test]
    fn repeated_success_and_error_results_release_every_ffi_allocation() {
        let content = "office مرحبا a\u{301}";
        let family = "Noto Sans";
        let style = "Regular";
        let input = ShapeInput {
            abi_version: ABI,
            utf8: content.as_ptr(),
            utf8_length: content.len(),
            family_utf8: family.as_ptr(),
            family_length: family.len(),
            style_utf8: style.as_ptr(),
            style_length: style.len(),
            weight: 400.,
            stretch: 100,
            size: 24.0,
            tracking: 0.0,
            leading: 1.2,
            frame_width: 0.0,
            frame_height: 0.0,
            alignment: 0,
            layout_mode: 0,
            reserved: [0; 6],
            typography: Typography::default(),
            spans: ptr::null(),
            span_count: 0,
            frozen_fonts: ptr::null(),
            frozen_font_count: 0,
            font_sink: None,
            font_sink_context: ptr::null_mut(),
            frozen_families: ptr::null(), frozen_family_count: 0, font_family_sink: None, font_collection_mode: 0,
        };
        for _ in 0..128 {
            let mut result = ShapeResult::default();
            assert_eq!(vecto_text_shape(&input, &mut result), 0);
            assert!(result.glyph_count > 0 && result.command_count > 0);
            vecto_text_shape_result_free(&mut result);
            assert!(result.glyphs.is_null() && result.commands.is_null());
            assert_eq!(
                result.glyph_count + result.command_count + result.error_length,
                0
            );
        }

        let invalid = ShapeInput {
            abi_version: 0,
            ..input
        };
        let mut error = ShapeResult::default();
        assert_ne!(vecto_text_shape(&invalid, &mut error), 0);
        assert!(!error.error_utf8.is_null() && error.error_length > 0);
        vecto_text_shape_result_free(&mut error);
        assert!(error.error_utf8.is_null() && error.error_length == 0);
    }
}
