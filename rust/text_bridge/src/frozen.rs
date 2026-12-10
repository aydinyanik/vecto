use super::*;

thread_local! {
    // Linked-font shapes see the system fonts plus the pinned faces. Enumerating the
    // system fonts per shape dominated its cost, so each thread enumerates them once, as
    // the live engine does, and every linked shape clones this never-queried template:
    // a clone shares the immutable system data and owns its registered fonts.
    static LINKED_TEMPLATE: Collection = {
        let mut collection = Collection::new(CollectionOptions { shared: false, system_fonts: true });
        collection.register_fonts(pinned_sans_blob(), None);
        collection.register_fonts(pinned_arabic_blob(), None);
        collection
    };
}

// Private per-shape collection. No file lookup, process registry or hidden fallback.
pub(super) fn engine(input: &ShapeInput) -> Result<ShapeEngine, String> {
    if (input.frozen_font_count == 0 && input.utf8_length != 0) || input.frozen_font_count > 256 {
        return Err("No accepted font resources available for output".into());
    }
    let resources = unsafe { slice::from_raw_parts(input.frozen_fonts, input.frozen_font_count) };
    let mut collection = if input.font_collection_mode == 1 {
        LINKED_TEMPLATE.with(Collection::clone)
    } else {
        Collection::new(CollectionOptions { shared: false, system_fonts: false })
    };
    let mut total = 0usize;
    for resource in resources {
        total = total.checked_add(resource.length).ok_or("Font byte count overflow")?;
        if total > 128 * 1024 * 1024 || resource.length > 64 * 1024 * 1024 {
            return Err("Frozen font resources exceed 128 MiB".into());
        }
        let data = bytes(resource.data, resource.length)?;
        if collection.register_fonts(Blob::from(data.to_vec()), None).is_empty() {
            return Err("Frozen font contains no supported face".into());
        }
    }
    let mut family_aliases = HashMap::new();
    if input.frozen_family_count > 4096 || (input.frozen_family_count != 0 && input.frozen_families.is_null()) {
        return Err("Invalid frozen font families".into());
    }
    if input.frozen_family_count != 0 {
        for alias in unsafe { slice::from_raw_parts(input.frozen_families, input.frozen_family_count) } {
            total = total.checked_add(alias.requested_length).and_then(|n| n.checked_add(alias.resolved_length))
                .ok_or("Font byte count overflow")?;
            if total > 128 * 1024 * 1024 { return Err("Frozen font resources exceed 128 MiB".into()); }
            let requested = text(alias.requested_utf8, alias.requested_length, "captured font family")?;
            let resolved = text(alias.resolved_utf8, alias.resolved_length, "resolved font family")?;
            family_aliases.insert(requested.to_owned(), resolved.to_owned());
        }
    }
    Ok(ShapeEngine {
        fonts: FontContext { collection, source_cache: SourceCache::default() },
        layouts: LayoutContext::<[u8; 4]>::new(),
        outlines: OutlineCache::new(),
        face_fingerprints: HashMap::new(),
        family_aliases,
        pinned_sans: pinned_sans_fingerprint(),
        pinned_arabic: pinned_arabic_fingerprint(),
        runtime_generation: 0,
        frozen: true,
    })
}

// System aliases belong to a family, not necessarily to the captured face's name
// table: e.g. Segoe UI Black at weight 700 can resolve to a Segoe UI Bold face.
pub(super) fn capture_families(input: &ShapeInput, family: &str, spans: &[StyleSpan],
    engine: &mut ShapeEngine) -> Result<(), String> {
    // Live aliases are per request, never an accumulating preview cache. Frozen
    // output retains the mappings captured with its accepted font bytes.
    if !engine.frozen { engine.family_aliases.clear(); }
    let mut requested = std::collections::BTreeSet::from([family]);
    for span in spans.iter().filter(|span| span.has_font != 0) {
        requested.insert(text(span.family_utf8, span.family_length, "span font family")?);
    }
    for name in requested {
        let resolved = if let Some(resolved) = engine.family_aliases.get(name) {
            resolved.clone()
        } else {
            // Qt disambiguates installed families with a trailing [foundry].
            // That display suffix is not an OpenType family name. Prefer an
            // exact match, then resolve the undecorated family in this collection.
            let id = engine.fonts.collection.family_id(name).or_else(|| {
                let (family, foundry) = name.strip_suffix(']')?.rsplit_once(" [")?;
                if foundry.is_empty() { return None; }
                engine.fonts.collection.family_id(family)
            });
            let Some(id) = id else { continue; };
            engine.fonts.collection.family_name(id).unwrap_or(name).to_owned()
        };
        if name == resolved { continue; }
        engine.family_aliases.insert(name.to_owned(), resolved.clone());
        let Some(sink) = input.font_family_sink else { continue; };
        let alias = FontFamilyAlias { requested_utf8: name.as_ptr(), requested_length: name.len(),
            resolved_utf8: resolved.as_ptr(), resolved_length: resolved.len() };
        if sink(input.font_sink_context, &alias) == 0 {
            return Err("Accepted font families exceed the capture budget".into());
        }
    }
    Ok(())
}
