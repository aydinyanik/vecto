struct Pen {
    commands: Vec<PathCommand>,
    current: (f64, f64),
    bounds: Option<(f64, f64, f64, f64)>,
}

impl Pen {
    fn new() -> Self {
        Self {
            commands: Vec::new(),
            current: (0.0, 0.0),
            bounds: None,
        }
    }
    fn point(&mut self, x: f32, y: f32) -> (f64, f64) {
        let point = (f64::from(x), -f64::from(y));
        self.bounds = Some(match self.bounds {
            None => (point.0, point.1, point.0, point.1),
            Some(b) => (
                b.0.min(point.0),
                b.1.min(point.1),
                b.2.max(point.0),
                b.3.max(point.1),
            ),
        });
        point
    }
    fn push(&mut self, verb: u8, p1: (f64, f64), p2: (f64, f64), p3: (f64, f64)) {
        self.commands.push(PathCommand {
            verb,
            reserved: [0; 7],
            x1: p1.0,
            y1: p1.1,
            x2: p2.0,
            y2: p2.1,
            x3: p3.0,
            y3: p3.1,
        });
    }
}

impl OutlinePen for Pen {
    fn move_to(&mut self, x: f32, y: f32) {
        let p = self.point(x, y);
        self.current = p;
        self.push(0, p, p, p);
    }
    fn line_to(&mut self, x: f32, y: f32) {
        let p = self.point(x, y);
        self.current = p;
        self.push(1, p, p, p);
    }
    fn quad_to(&mut self, cx: f32, cy: f32, x: f32, y: f32) {
        let from = self.current;
        let c = self.point(cx, cy);
        let to = self.point(x, y);
        let c1 = (
            from.0 + (c.0 - from.0) * 2.0 / 3.0,
            from.1 + (c.1 - from.1) * 2.0 / 3.0,
        );
        let c2 = (
            to.0 + (c.0 - to.0) * 2.0 / 3.0,
            to.1 + (c.1 - to.1) * 2.0 / 3.0,
        );
        self.current = to;
        self.push(2, c1, c2, to);
    }
    fn curve_to(&mut self, cx0: f32, cy0: f32, cx1: f32, cy1: f32, x: f32, y: f32) {
        let c1 = self.point(cx0, cy0);
        let c2 = self.point(cx1, cy1);
        let to = self.point(x, y);
        self.current = to;
        self.push(2, c1, c2, to);
    }
    fn close(&mut self) {
        self.push(3, self.current, self.current, self.current);
    }
}

#[derive(Clone, Eq, Hash, Ord, PartialEq, PartialOrd)]
struct OutlineKey {
    face_fingerprint: u64,
    glyph_id: u32,
    // Shared per run, with exact coordinate equality (not a lossy location hash).
    location: std::sync::Arc<[i16]>,
}

struct CachedOutline {
    commands: Vec<PathCommand>,
    bounds: Option<(f64, f64, f64, f64)>,
    units_per_em: u16,
    bytes: usize,
    sequence: u64,
}

struct OutlineCache {
    entries: HashMap<OutlineKey, CachedOutline>,
    bytes: usize,
    sequence: u64,
}

impl OutlineCache {
    const BUDGET: usize = 8 * 1024 * 1024;

    fn new() -> Self {
        Self {
            entries: HashMap::new(),
            bytes: 0,
            sequence: 0,
        }
    }

    fn append(
        &mut self,
        face: Option<&FontRef<'_>>,
        face_fingerprint: u64,
        glyph_id: u32,
        location: &std::sync::Arc<[i16]>,
        font_size: f32,
        offset_x: f32,
        baseline: f32,
        synthetic_slant: f64,
        output: &mut Vec<PathCommand>,
    ) -> Option<(f64, f64, f64, f64)> {
        let key = OutlineKey {
            face_fingerprint,
            glyph_id,
            location: location.clone(),
        };
        if !self.entries.contains_key(&key) {
            let coords: Vec<_> = location.iter().map(|&bits|
                skrifa::instance::NormalizedCoord::from_bits(bits)).collect();
            let location_ref = LocationRef::new(&coords);
            let mut pen = Pen::new();
            let units_per_em = face
                .map(|value| {
                    let units = value
                        .metrics(Size::unscaled(), location_ref)
                        .units_per_em;
                    if let Some(outline) =
                        value.outline_glyphs().get(skrifa::GlyphId::new(glyph_id))
                    {
                        let _ = outline.draw(
                            DrawSettings::unhinted(Size::unscaled(), location_ref),
                            &mut pen,
                        );
                    }
                    units
                })
                .unwrap_or_default();
            let bytes = std::mem::size_of::<CachedOutline>()
                + std::mem::size_of::<OutlineKey>()
                + location.len() * std::mem::size_of::<i16>()
                + pen.commands.len() * std::mem::size_of::<PathCommand>();
            self.bytes += bytes;
            self.entries.insert(
                key.clone(),
                CachedOutline {
                    commands: pen.commands,
                    bounds: pen.bounds,
                    units_per_em,
                    bytes,
                    sequence: 0,
                },
            );
        }

        self.sequence = self.sequence.wrapping_add(1);
        let sequence = self.sequence;
        let transformed_bounds = {
            let cached = self
                .entries
                .get_mut(&key)
                .expect("inserted outline is present");
            cached.sequence = sequence;
            let scale = if cached.units_per_em == 0 {
                1.0
            } else {
                f64::from(font_size) / f64::from(cached.units_per_em)
            };
            let transform = |x: f64, y: f64| {
                (
                    f64::from(offset_x) + x * scale - y * scale * synthetic_slant,
                    f64::from(baseline) + y * scale,
                )
            };
            output.extend(cached.commands.iter().map(|command| {
                let p1 = transform(command.x1, command.y1);
                let p2 = transform(command.x2, command.y2);
                let p3 = transform(command.x3, command.y3);
                PathCommand {
                    verb: command.verb,
                    reserved: [0; 7],
                    x1: p1.0,
                    y1: p1.1,
                    x2: p2.0,
                    y2: p2.1,
                    x3: p3.0,
                    y3: p3.1,
                }
            }));
            cached.bounds.map(|value| {
                let corners = [
                    transform(value.0, value.1),
                    transform(value.2, value.1),
                    transform(value.0, value.3),
                    transform(value.2, value.3),
                ];
                corners.iter().fold(
                    (
                        f64::INFINITY,
                        f64::INFINITY,
                        f64::NEG_INFINITY,
                        f64::NEG_INFINITY,
                    ),
                    |bounds, point| {
                        (
                            bounds.0.min(point.0),
                            bounds.1.min(point.1),
                            bounds.2.max(point.0),
                            bounds.3.max(point.1),
                        )
                    },
                )
            })
        };
        self.enforce_budget();
        transformed_bounds
    }

    fn enforce_budget(&mut self) {
        while self.bytes > Self::BUDGET && !self.entries.is_empty() {
            let victim = self
                .entries
                .iter()
                .min_by(|(a, av), (b, bv)|
                    av.sequence.cmp(&bv.sequence).then_with(|| a.cmp(b)))
                .map(|(key, _)| key.clone())
                .expect("nonempty outline cache has a victim");
            if let Some(removed) = self.entries.remove(&victim) {
                self.bytes -= removed.bytes;
            }
        }
    }
}

