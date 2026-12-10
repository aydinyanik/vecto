// Built-in brush tip and grain masks (assets/brushes), embedded in the bridge
// like the pinned fonts and decoded on demand to 8-bit luminance masks for the
// framework-free brush library. White is paint.
use std::panic::{AssertUnwindSafe, catch_unwind};

type Asset = (&'static str, &'static str, &'static [u8]);
const ASSETS: [Asset; 130] = [
    ("acrylic-gouache/grains/gouache-wash", "Gouache wash", include_bytes!("../../../assets/brushes/acrylic-gouache/grains/gouache-wash.png")),
    ("acrylic-gouache/tips/acrylic-dab", "Acrylic dab", include_bytes!("../../../assets/brushes/acrylic-gouache/tips/acrylic-dab.png")),
    ("acrylic-gouache/tips/acrylic-impress", "Acrylic impress", include_bytes!("../../../assets/brushes/acrylic-gouache/tips/acrylic-impress.png")),
    ("acrylic-gouache/tips/gouache-dry-streak", "Gouache dry streak", include_bytes!("../../../assets/brushes/acrylic-gouache/tips/gouache-dry-streak.png")),
    ("acrylic-gouache/tips/gouache-flat-dab", "Gouache flat dab", include_bytes!("../../../assets/brushes/acrylic-gouache/tips/gouache-flat-dab.png")),
    ("acrylic-gouache/tips/gouache-splatter", "Gouache splatter", include_bytes!("../../../assets/brushes/acrylic-gouache/tips/gouache-splatter.png")),
    ("acrylic-gouache/tips/paint-mess", "Paint mess", include_bytes!("../../../assets/brushes/acrylic-gouache/tips/paint-mess.png")),
    ("basic/tips/diamond", "Diamond", include_bytes!("../../../assets/brushes/basic/tips/diamond.png")),
    ("basic/tips/hard-flat", "Hard flat", include_bytes!("../../../assets/brushes/basic/tips/hard-flat.png")),
    ("basic/tips/slanted-oval", "Slanted oval", include_bytes!("../../../assets/brushes/basic/tips/slanted-oval.png")),
    ("basic/tips/soft-flat", "Soft flat", include_bytes!("../../../assets/brushes/basic/tips/soft-flat.png")),
    ("basic/tips/soft-round", "Soft round", include_bytes!("../../../assets/brushes/basic/tips/soft-round.png")),
    ("basic/tips/speckled-round", "Speckled round", include_bytes!("../../../assets/brushes/basic/tips/speckled-round.png")),
    ("basic/tips/square-block", "Square block", include_bytes!("../../../assets/brushes/basic/tips/square-block.png")),
    ("basic/tips/wedge", "Wedge", include_bytes!("../../../assets/brushes/basic/tips/wedge.png")),
    ("canvas/grains/canvas", "Canvas", include_bytes!("../../../assets/brushes/canvas/grains/canvas.png")),
    ("canvas/grains/oil-canvas", "Oil canvas", include_bytes!("../../../assets/brushes/canvas/grains/oil-canvas.png")),
    ("canvas/grains/raw-canvas", "Raw canvas", include_bytes!("../../../assets/brushes/canvas/grains/raw-canvas.png")),
    ("charcoal-pastel/grains/burnt-charcoal", "Burnt charcoal", include_bytes!("../../../assets/brushes/charcoal-pastel/grains/burnt-charcoal.png")),
    ("charcoal-pastel/grains/coarse-charcoal", "Coarse charcoal", include_bytes!("../../../assets/brushes/charcoal-pastel/grains/coarse-charcoal.png")),
    ("charcoal-pastel/grains/oil-pastel", "Oil pastel", include_bytes!("../../../assets/brushes/charcoal-pastel/grains/oil-pastel.png")),
    ("charcoal-pastel/grains/pastel-board-wash", "Pastel board wash", include_bytes!("../../../assets/brushes/charcoal-pastel/grains/pastel-board-wash.png")),
    ("charcoal-pastel/grains/pastel-board", "Pastel board", include_bytes!("../../../assets/brushes/charcoal-pastel/grains/pastel-board.png")),
    ("charcoal-pastel/grains/pastel-paper", "Pastel paper", include_bytes!("../../../assets/brushes/charcoal-pastel/grains/pastel-paper.png")),
    ("charcoal-pastel/tips/chalk-blotch", "Chalk blotch", include_bytes!("../../../assets/brushes/charcoal-pastel/tips/chalk-blotch.png")),
    ("charcoal-pastel/tips/chalk-side", "Chalk side", include_bytes!("../../../assets/brushes/charcoal-pastel/tips/chalk-side.png")),
    ("charcoal-pastel/tips/charcoal-block", "Charcoal block", include_bytes!("../../../assets/brushes/charcoal-pastel/tips/charcoal-block.png")),
    ("charcoal-pastel/tips/charcoal-pencil-point", "Charcoal pencil point", include_bytes!("../../../assets/brushes/charcoal-pastel/tips/charcoal-pencil-point.png")),
    ("charcoal-pastel/tips/charcoal-side", "Charcoal side", include_bytes!("../../../assets/brushes/charcoal-pastel/tips/charcoal-side.png")),
    ("charcoal-pastel/tips/compressed-charcoal-end", "Compressed charcoal end", include_bytes!("../../../assets/brushes/charcoal-pastel/tips/compressed-charcoal-end.png")),
    ("charcoal-pastel/tips/conte-stick", "Conte stick", include_bytes!("../../../assets/brushes/charcoal-pastel/tips/conte-stick.png")),
    ("charcoal-pastel/tips/oil-pastel-dab", "Oil pastel dab", include_bytes!("../../../assets/brushes/charcoal-pastel/tips/oil-pastel-dab.png")),
    ("charcoal-pastel/tips/pastel-pencil-point", "Pastel pencil point", include_bytes!("../../../assets/brushes/charcoal-pastel/tips/pastel-pencil-point.png")),
    ("charcoal-pastel/tips/round-chalk-end", "Round chalk end", include_bytes!("../../../assets/brushes/charcoal-pastel/tips/round-chalk-end.png")),
    ("charcoal-pastel/tips/soft-pastel-end", "Soft pastel end", include_bytes!("../../../assets/brushes/charcoal-pastel/tips/soft-pastel-end.png")),
    ("charcoal-pastel/tips/soft-pastel-side", "Soft pastel side", include_bytes!("../../../assets/brushes/charcoal-pastel/tips/soft-pastel-side.png")),
    ("charcoal-pastel/tips/vine-charcoal", "Vine charcoal", include_bytes!("../../../assets/brushes/charcoal-pastel/tips/vine-charcoal.png")),
    ("charcoal-pastel/tips/wax-crayon", "Wax crayon", include_bytes!("../../../assets/brushes/charcoal-pastel/tips/wax-crayon.png")),
    ("graphite/grains/fine-noise", "Fine noise", include_bytes!("../../../assets/brushes/graphite/grains/fine-noise.png")),
    ("graphite/grains/paper-tooth", "Paper tooth", include_bytes!("../../../assets/brushes/graphite/grains/paper-tooth.png")),
    ("graphite/tips/ballpoint", "Ballpoint", include_bytes!("../../../assets/brushes/graphite/tips/ballpoint.png")),
    ("graphite/tips/blending-stump", "Blending stump", include_bytes!("../../../assets/brushes/graphite/tips/blending-stump.png")),
    ("graphite/tips/brick", "Brick", include_bytes!("../../../assets/brushes/graphite/tips/brick.png")),
    ("graphite/tips/carpenter-lead", "Carpenter lead", include_bytes!("../../../assets/brushes/graphite/tips/carpenter-lead.png")),
    ("graphite/tips/colored-pencil-point", "Colored pencil point", include_bytes!("../../../assets/brushes/graphite/tips/colored-pencil-point.png")),
    ("graphite/tips/distressed-round", "Distressed round", include_bytes!("../../../assets/brushes/graphite/tips/distressed-round.png")),
    ("graphite/tips/graphite-scribble", "Graphite scribble", include_bytes!("../../../assets/brushes/graphite/tips/graphite-scribble.png")),
    ("graphite/tips/graphite-stick-edge", "Graphite stick edge", include_bytes!("../../../assets/brushes/graphite/tips/graphite-stick-edge.png")),
    ("graphite/tips/lead-point", "Lead point", include_bytes!("../../../assets/brushes/graphite/tips/lead-point.png")),
    ("graphite/tips/mechanical-pencil-point", "Mechanical pencil point", include_bytes!("../../../assets/brushes/graphite/tips/mechanical-pencil-point.png")),
    ("graphite/tips/pencil-side", "Pencil side", include_bytes!("../../../assets/brushes/graphite/tips/pencil-side.png")),
    ("graphite/tips/small-point", "Small point", include_bytes!("../../../assets/brushes/graphite/tips/small-point.png")),
    ("graphite/tips/woodless-graphite-side", "Woodless graphite side", include_bytes!("../../../assets/brushes/graphite/tips/woodless-graphite-side.png")),
    ("ink/grains/dry-ink", "Dry ink", include_bytes!("../../../assets/brushes/ink/grains/dry-ink.png")),
    ("ink/grains/hard-ink", "Hard ink", include_bytes!("../../../assets/brushes/ink/grains/hard-ink.png")),
    ("ink/tips/chisel-calligraphy-nib", "Chisel calligraphy nib", include_bytes!("../../../assets/brushes/ink/tips/chisel-calligraphy-nib.png")),
    ("ink/tips/cross-hatch-stamp", "Cross-hatch stamp", include_bytes!("../../../assets/brushes/ink/tips/cross-hatch-stamp.png")),
    ("ink/tips/dip-nib-point", "Dip nib point", include_bytes!("../../../assets/brushes/ink/tips/dip-nib-point.png")),
    ("ink/tips/hard-round", "Hard round", include_bytes!("../../../assets/brushes/ink/tips/hard-round.png")),
    ("ink/tips/hatching-stamp", "Hatching stamp", include_bytes!("../../../assets/brushes/ink/tips/hatching-stamp.png")),
    ("ink/tips/ink-blot", "Ink blot", include_bytes!("../../../assets/brushes/ink/tips/ink-blot.png")),
    ("ink/tips/ink-round", "Ink round", include_bytes!("../../../assets/brushes/ink/tips/ink-round.png")),
    ("ink/tips/pointed-round-brush", "Pointed round brush", include_bytes!("../../../assets/brushes/ink/tips/pointed-round-brush.png")),
    ("ink/tips/reed-pen", "Reed pen", include_bytes!("../../../assets/brushes/ink/tips/reed-pen.png")),
    ("ink/tips/split-dry-brush", "Split dry brush", include_bytes!("../../../assets/brushes/ink/tips/split-dry-brush.png")),
    ("ink/tips/split-nib", "Split nib", include_bytes!("../../../assets/brushes/ink/tips/split-nib.png")),
    ("ink/tips/stipple-cluster", "Stipple cluster", include_bytes!("../../../assets/brushes/ink/tips/stipple-cluster.png")),
    ("ink/tips/sumi-brush-side", "Sumi brush side", include_bytes!("../../../assets/brushes/ink/tips/sumi-brush-side.png")),
    ("ink/tips/technical-pen-dot", "Technical pen dot", include_bytes!("../../../assets/brushes/ink/tips/technical-pen-dot.png")),
    ("markers/tips/brush-marker", "Brush marker", include_bytes!("../../../assets/brushes/markers/tips/brush-marker.png")),
    ("markers/tips/bullet-marker", "Bullet marker", include_bytes!("../../../assets/brushes/markers/tips/bullet-marker.png")),
    ("markers/tips/chisel-marker", "Chisel marker", include_bytes!("../../../assets/brushes/markers/tips/chisel-marker.png")),
    ("markers/tips/drying-marker", "Drying marker", include_bytes!("../../../assets/brushes/markers/tips/drying-marker.png")),
    ("markers/tips/highlighter", "Highlighter", include_bytes!("../../../assets/brushes/markers/tips/highlighter.png")),
    ("oil/tips/angle-brush", "Angle brush", include_bytes!("../../../assets/brushes/oil/tips/angle-brush.png")),
    ("oil/tips/bright", "Bright", include_bytes!("../../../assets/brushes/oil/tips/bright.png")),
    ("oil/tips/bristle-comb", "Bristle comb", include_bytes!("../../../assets/brushes/oil/tips/bristle-comb.png")),
    ("oil/tips/fan-brush", "Fan brush", include_bytes!("../../../assets/brushes/oil/tips/fan-brush.png")),
    ("oil/tips/filbert", "Filbert", include_bytes!("../../../assets/brushes/oil/tips/filbert.png")),
    ("oil/tips/fine-rake", "Fine rake", include_bytes!("../../../assets/brushes/oil/tips/fine-rake.png")),
    ("oil/tips/impasto-blob", "Impasto blob", include_bytes!("../../../assets/brushes/oil/tips/impasto-blob.png")),
    ("oil/tips/liner", "Liner", include_bytes!("../../../assets/brushes/oil/tips/liner.png")),
    ("oil/tips/mop-blender", "Mop blender", include_bytes!("../../../assets/brushes/oil/tips/mop-blender.png")),
    ("oil/tips/oil-dab", "Oil dab", include_bytes!("../../../assets/brushes/oil/tips/oil-dab.png")),
    ("oil/tips/oil-dash", "Oil dash", include_bytes!("../../../assets/brushes/oil/tips/oil-dash.png")),
    ("oil/tips/palette-knife-edge", "Palette knife edge", include_bytes!("../../../assets/brushes/oil/tips/palette-knife-edge.png")),
    ("oil/tips/palette-knife-flat", "Palette knife flat", include_bytes!("../../../assets/brushes/oil/tips/palette-knife-flat.png")),
    ("oil/tips/round-bristle", "Round bristle", include_bytes!("../../../assets/brushes/oil/tips/round-bristle.png")),
    ("oil/tips/scumble-patch", "Scumble patch", include_bytes!("../../../assets/brushes/oil/tips/scumble-patch.png")),
    ("oil/tips/soft-synthetic-flat", "Soft synthetic flat", include_bytes!("../../../assets/brushes/oil/tips/soft-synthetic-flat.png")),
    ("oil/tips/stipple-brush", "Stipple brush", include_bytes!("../../../assets/brushes/oil/tips/stipple-brush.png")),
    ("oil/tips/worn-hog-bristle", "Worn hog bristle", include_bytes!("../../../assets/brushes/oil/tips/worn-hog-bristle.png")),
    ("organic-surfaces/grains/bark", "Bark", include_bytes!("../../../assets/brushes/organic-surfaces/grains/bark.png")),
    ("organic-surfaces/grains/grunge", "Grunge", include_bytes!("../../../assets/brushes/organic-surfaces/grains/grunge.png")),
    ("organic-surfaces/grains/rust", "Rust", include_bytes!("../../../assets/brushes/organic-surfaces/grains/rust.png")),
    ("organic-surfaces/tips/sponge", "Sponge", include_bytes!("../../../assets/brushes/organic-surfaces/tips/sponge.png")),
    ("paper/grains/cardboard", "Cardboard", include_bytes!("../../../assets/brushes/paper/grains/cardboard.png")),
    ("paper/grains/crumpled-paper", "Crumpled paper", include_bytes!("../../../assets/brushes/paper/grains/crumpled-paper.png")),
    ("paper/grains/dirty-paper", "Dirty paper", include_bytes!("../../../assets/brushes/paper/grains/dirty-paper.png")),
    ("paper/grains/laid-paper", "Laid paper", include_bytes!("../../../assets/brushes/paper/grains/laid-paper.png")),
    ("paper/grains/paper-pulp", "Paper pulp", include_bytes!("../../../assets/brushes/paper/grains/paper-pulp.png")),
    ("paper/grains/recycled-paper", "Recycled paper", include_bytes!("../../../assets/brushes/paper/grains/recycled-paper.png")),
    ("paper/grains/sketch-paper", "Sketch paper", include_bytes!("../../../assets/brushes/paper/grains/sketch-paper.png")),
    ("paper/grains/stained-paper", "Stained paper", include_bytes!("../../../assets/brushes/paper/grains/stained-paper.png")),
    ("paper/grains/wet-paper", "Wet paper", include_bytes!("../../../assets/brushes/paper/grains/wet-paper.png")),
    ("patterns/grains/bad-spray", "Bad spray", include_bytes!("../../../assets/brushes/patterns/grains/bad-spray.png")),
    ("patterns/grains/camouflage", "Camouflage", include_bytes!("../../../assets/brushes/patterns/grains/camouflage.png")),
    ("patterns/grains/rough-block", "Rough block", include_bytes!("../../../assets/brushes/patterns/grains/rough-block.png")),
    ("patterns/tips/dot-disc", "Dot disc", include_bytes!("../../../assets/brushes/patterns/tips/dot-disc.png")),
    ("patterns/tips/square-dot-grid", "Square-dot grid", include_bytes!("../../../assets/brushes/patterns/tips/square-dot-grid.png")),
    ("printmaking/tips/kneaded-eraser-dab", "Kneaded eraser dab", include_bytes!("../../../assets/brushes/printmaking/tips/kneaded-eraser-dab.png")),
    ("printmaking/tips/linocut-gouge", "Linocut gouge", include_bytes!("../../../assets/brushes/printmaking/tips/linocut-gouge.png")),
    ("printmaking/tips/litho-crayon", "Litho crayon", include_bytes!("../../../assets/brushes/printmaking/tips/litho-crayon.png")),
    ("printmaking/tips/roller-patch", "Roller patch", include_bytes!("../../../assets/brushes/printmaking/tips/roller-patch.png")),
    ("printmaking/tips/sea-sponge", "Sea sponge", include_bytes!("../../../assets/brushes/printmaking/tips/sea-sponge.png")),
    ("printmaking/tips/worn-stamp-block", "Worn stamp block", include_bytes!("../../../assets/brushes/printmaking/tips/worn-stamp-block.png")),
    ("watercolor/grains/clouds", "Clouds", include_bytes!("../../../assets/brushes/watercolor/grains/clouds.png")),
    ("watercolor/tips/big-splash", "Big splash", include_bytes!("../../../assets/brushes/watercolor/tips/big-splash.png")),
    ("watercolor/tips/cloud-blot", "Cloud blot", include_bytes!("../../../assets/brushes/watercolor/tips/cloud-blot.png")),
    ("watercolor/tips/dense-wet-blot", "Dense wet blot", include_bytes!("../../../assets/brushes/watercolor/tips/dense-wet-blot.png")),
    ("watercolor/tips/drip", "Drip", include_bytes!("../../../assets/brushes/watercolor/tips/drip.png")),
    ("watercolor/tips/feathered-wash", "Feathered wash", include_bytes!("../../../assets/brushes/watercolor/tips/feathered-wash.png")),
    ("watercolor/tips/fibre-bleed", "Fibre bleed", include_bytes!("../../../assets/brushes/watercolor/tips/fibre-bleed.png")),
    ("watercolor/tips/fine-splatter", "Fine splatter", include_bytes!("../../../assets/brushes/watercolor/tips/fine-splatter.png")),
    ("watercolor/tips/flicks", "Flicks", include_bytes!("../../../assets/brushes/watercolor/tips/flicks.png")),
    ("watercolor/tips/hake", "Hake", include_bytes!("../../../assets/brushes/watercolor/tips/hake.png")),
    ("watercolor/tips/rimmed-wash", "Rimmed wash", include_bytes!("../../../assets/brushes/watercolor/tips/rimmed-wash.png")),
    ("watercolor/tips/splash-cluster", "Splash cluster", include_bytes!("../../../assets/brushes/watercolor/tips/splash-cluster.png")),
    ("watercolor/tips/splayed-dry-round", "Splayed dry round", include_bytes!("../../../assets/brushes/watercolor/tips/splayed-dry-round.png")),
    ("watercolor/tips/water-bleed", "Water bleed", include_bytes!("../../../assets/brushes/watercolor/tips/water-bleed.png")),
];

fn asset(index: usize) -> Option<&'static Asset> {
    ASSETS.get(index)
}

#[unsafe(no_mangle)]
pub extern "C" fn vecto_brush_asset_count() -> usize {
    ASSETS.len()
}

/// Writes the asset's key (category/kind/name) and display name as UTF-8 views.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vecto_brush_asset_names(index: usize, key: *mut *const u8, key_length: *mut usize,
                                                  name: *mut *const u8, name_length: *mut usize) -> u8 {
    let Some((asset_key, asset_name, _)) = asset(index) else { return 0 };
    if key.is_null() || key_length.is_null() || name.is_null() || name_length.is_null() {
        return 0;
    }
    unsafe {
        *key = asset_key.as_ptr();
        *key_length = asset_key.len();
        *name = asset_name.as_ptr();
        *name_length = asset_name.len();
    }
    1
}

/// Reads only the PNG header: the mask's width and height.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vecto_brush_asset_size(index: usize, width: *mut u32, height: *mut u32) -> u8 {
    if width.is_null() || height.is_null() {
        return 0;
    }
    let size = catch_unwind(|| crate::png_codec::size(asset(index)?.2));
    let Ok(Some((w, h))) = size else { return 0 };
    unsafe {
        *width = w;
        *height = h;
    }
    1
}

/// Decodes the mask into `output` (width * height bytes, row-major). Colour images
/// become luminance; an alpha channel multiplies coverage.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vecto_brush_asset_decode(index: usize, output: *mut u8, capacity: usize) -> u8 {
    if output.is_null() {
        return 0;
    }
    let target = unsafe { std::slice::from_raw_parts_mut(output, capacity) };
    let decoded = catch_unwind(AssertUnwindSafe(|| crate::png_codec::decode(asset(index)?.2, target)));
    matches!(decoded, Ok(Some(()))) as u8
}
