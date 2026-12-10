// SVG codec adapter only. C++ owns imported document intent and all editing.
use resvg::{tiny_skia, usvg};
use std::{panic::AssertUnwindSafe, slice};

mod system_fonts;

type Result<T> = std::result::Result<T, String>;
const MAX_BYTES: usize = 64 * 1024 * 1024;
struct Writer { bytes: Vec<u8>, nodes: u32, rasters: u32, texts: u32, pixels: u64 }
impl Writer {
    fn u32(&mut self, v: u32) { self.bytes.extend(v.to_le_bytes()); }
    fn f64(&mut self, v: impl Into<f64>) { self.bytes.extend(v.into().to_le_bytes()); }
    fn blob(&mut self, v: &[u8]) { self.u32(v.len() as u32); self.bytes.extend(v); }
    fn string(&mut self, v: &str) { self.blob(v.as_bytes()); }
    fn matrix(&mut self, t: tiny_skia::Transform) {
        for v in [t.sx,t.ky,t.kx,t.sy,t.tx,t.ty] { self.f64(v); }
    }
    fn color(&mut self, c: usvg::Color, alpha: f32) {
        for v in [c.red,c.green,c.blue] { self.f64(f64::from(v)/255.0); }
        self.f64(alpha);
    }
    fn header(&mut self, kind: u32, name: &str, t: tiny_skia::Transform, opacity: f32, blend: &str) -> Result<()> {
        self.nodes += 1;
        if self.nodes > 100_000 || self.bytes.len() > MAX_BYTES { return Err("SVG exceeds the import budget".into()); }
        self.u32(kind); self.string(name); self.matrix(t); self.f64(opacity); self.string(blend);
        Ok(())
    }
    fn paint(&mut self, paint: &usvg::Paint, opacity: f32) -> Result<()> {
        let (base, transform, kind) = match paint {
            usvg::Paint::Color(c) => { self.u32(0); self.color(*c, opacity); return Ok(()); }
            usvg::Paint::LinearGradient(g) => {
                let dx = g.x2()-g.x1(); let dy = g.y2()-g.y1();
                (g.as_ref() as &usvg::BaseGradient,
                 g.transform().pre_concat(tiny_skia::Transform::from_row(dx,dy,-dy,dx,g.x1(),g.y1())),1)
            }
            usvg::Paint::RadialGradient(g) => {
                (g.as_ref() as &usvg::BaseGradient,
                 g.transform().pre_concat(tiny_skia::Transform::from_row(g.r().get(),0.0,0.0,g.r().get(),g.cx(),g.cy())),2)
            }
            _ => return Err("Unsupported SVG paint".into()),
        };
        self.u32(kind); self.f64(opacity);
        self.matrix(transform.invert().ok_or("Singular SVG gradient")?);
        self.u32(match base.spread_method() { usvg::SpreadMethod::Pad=>0, usvg::SpreadMethod::Repeat=>1, usvg::SpreadMethod::Reflect=>2 });
        // Native gradients interpolate premultiplied linear RGB. Densify sRGB
        // stops at the codec boundary, retaining an editable native gradient.
        let mut stops = Vec::new();
        let steps=(255/base.stops().len().saturating_sub(1).max(1)).clamp(1,16);
        for pair in base.stops().windows(2) {
            let a=pair[0]; let b=pair[1];
            for i in 0..steps {
                let t=i as f32/steps as f32;
                let mix=|a:f32,b:f32| a+(b-a)*t;
                stops.push((mix(a.offset().get(),b.offset().get()),
                    [mix(a.color().red as f32,b.color().red as f32)/255.0,
                     mix(a.color().green as f32,b.color().green as f32)/255.0,
                     mix(a.color().blue as f32,b.color().blue as f32)/255.0,
                     mix(a.opacity().get(),b.opacity().get())]));
            }
        }
        if let Some(s)=base.stops().last() { stops.push((s.offset().get(),[s.color().red as f32/255.0,s.color().green as f32/255.0,s.color().blue as f32/255.0,s.opacity().get()])); }
        self.u32(stops.len() as u32);
        for (offset,rgba) in stops { self.f64(offset); for v in rgba { self.f64(v); } }
        Ok(())
    }
    fn path(&mut self, p: &usvg::Path, parent: tiny_skia::Transform) -> Result<()> {
        let t=parent.invert().ok_or("Singular SVG parent transform")?.pre_concat(p.abs_transform());
        self.header(1,p.id(),t,1.0,"normal")?;
        self.u32(u32::from(p.fill().is_some_and(|f| f.rule()==usvg::FillRule::EvenOdd)));
        let b=p.bounding_box(); for v in [b.x(),b.y(),b.width(),b.height()] {self.f64(v);}
        let segments:Vec<_>=p.data().segments().collect(); self.u32(segments.len() as u32);
        for s in segments {
            use tiny_skia::PathSegment::*;
            let (kind,points)=match s {
                MoveTo(p)=>(0,vec![p]), LineTo(p)=>(1,vec![p]), QuadTo(a,b)=>(2,vec![a,b]),
                CubicTo(a,b,c)=>(3,vec![a,b,c]), Close=>(4,vec![]),
            };
            self.u32(kind); for p in points { self.f64(p.x); self.f64(p.y); }
        }
        self.u32(u32::from(p.fill().is_some())+u32::from(p.stroke().is_some()));
        let stroke_first=p.paint_order()==usvg::PaintOrder::StrokeAndFill;
        for stroke in [stroke_first,!stroke_first] {
            if stroke {
                if let Some(s)=p.stroke() {
                    self.u32(1); self.paint(s.paint(),s.opacity().get())?;
                    self.f64(s.width().get()); self.f64(s.miterlimit().get());
                    self.u32(match s.linecap(){usvg::LineCap::Butt=>0,usvg::LineCap::Round=>1,usvg::LineCap::Square=>2});
                    self.u32(match s.linejoin(){usvg::LineJoin::Round=>1,usvg::LineJoin::Bevel=>2,_=>0});
                    self.f64(s.dashoffset()); self.u32(s.dasharray().map_or(0,|a|a.len()) as u32);
                    if let Some(d)=s.dasharray(){for v in d {self.f64(*v);}}
                }
            } else if let Some(f)=p.fill() { self.u32(0); self.paint(f.paint(),f.opacity().get())?; }
        }
        Ok(())
    }
    fn raster(&mut self, node: &usvg::Node, parent: tiny_skia::Transform) -> Result<()> {
        let b=node.abs_layer_bounding_box().ok_or("Empty SVG raster scope")?;
        let scale=2.0_f32; // 192 dpi for unsupported import scopes, independent of the viewport.
        let w=(b.width()*scale).ceil() as u32; let h=(b.height()*scale).ceil() as u32;
        let pixels=u64::from(w)*u64::from(h); self.pixels+=pixels;
        if pixels>16*1024*1024 || self.pixels>64*1024*1024 {return Err("SVG raster fallback exceeds the image budget".into());}
        let mut pixmap=tiny_skia::Pixmap::new(w,h).ok_or("Unable to allocate SVG raster fallback")?;
        // render_node removes its absolute bounds but expects the parent CTM.
        let t=tiny_skia::Transform::from_scale(scale,scale).pre_translate(-b.x(),-b.y())
            .pre_concat(parent).pre_translate(b.x(),b.y());
        resvg::render_node(node,t,&mut pixmap.as_mut()).ok_or("Unable to render SVG element")?;
        let width=w as f32/scale; let height=h as f32/scale;
        let placement=parent.invert().ok_or("Singular SVG parent transform")?
            .pre_translate(b.x()+width/2.0,b.y()+height/2.0);
        let mode=if let usvg::Node::Group(g)=node {blend(g.blend_mode())} else {"normal"};
        self.header(2,node.id(),placement,1.0,mode)?;
        self.f64(width); self.f64(height);
        self.blob(&pixmap.encode_png().map_err(|e|e.to_string())?);
        if !matches!(node,usvg::Node::Image(_)) {self.rasters+=1;}
        Ok(())
    }
    fn image(&mut self, image:&usvg::Image, parent:tiny_skia::Transform, data:&[u8]) -> Result<()> {
        let size=image.size();
        let t=parent.invert().ok_or("Singular SVG image parent")?.pre_concat(image.abs_transform())
            .pre_translate(size.width()/2.0,size.height()/2.0);
        self.header(2,image.id(),t,1.0,"normal")?;
        self.f64(size.width());self.f64(size.height());self.blob(data);Ok(())
    }
    fn group(&mut self, g:&usvg::Group, parent:tiny_skia::Transform, depth:u32) -> Result<()> {
        if depth>128 {return Err("SVG hierarchy exceeds 128 levels".into());}
        let relative=parent.invert().ok_or("Singular SVG parent transform")?.pre_concat(g.abs_transform());
        let mode=if g.blend_mode()==usvg::BlendMode::Normal && !g.isolate() && g.opacity().get()==1.0 {"pass_through"} else {blend(g.blend_mode())};
        self.header(0,g.id(),relative,g.opacity().get(),mode)?;
        let children:Vec<_>=g.children().iter().filter(|n|!matches!(n,usvg::Node::Path(p) if !p.is_visible()) && !matches!(n,usvg::Node::Image(i) if !i.is_visible())).collect();
        self.u32(children.len() as u32);
        for n in children {
            match n {
                usvg::Node::Group(child) if child.clip_path().is_none() && child.mask().is_none() && child.filters().is_empty() => self.group(child,g.abs_transform(),depth+1)?,
                usvg::Node::Path(p) if p.fill().is_none_or(|f|supported(f.paint())) && p.stroke().is_none_or(|s|supported(s.paint()) && s.linejoin()!=usvg::LineJoin::MiterClip && s.dasharray().is_none_or(|d|d.iter().all(|v|*v>0.0))) => self.path(p,g.abs_transform())?,
                usvg::Node::Text(text) => {self.texts+=1; self.group(text.flattened(),g.abs_transform(),depth+1)?;}
                usvg::Node::Image(image) if matches!(image.kind(),usvg::ImageKind::PNG(_)|usvg::ImageKind::JPEG(_)) => {
                    if let usvg::ImageKind::PNG(data)|usvg::ImageKind::JPEG(data)=image.kind() {self.image(image,g.abs_transform(),data)?;}
                }
                _ => self.raster(n,g.abs_transform())?,
            }
        }
        Ok(())
    }
}
fn supported(p:&usvg::Paint)->bool {
    match p {
        usvg::Paint::Color(_)=>true,
        usvg::Paint::LinearGradient(g)=>g.stops().len()<=256,
        usvg::Paint::RadialGradient(g)=>g.cx()==g.fx() && g.cy()==g.fy() && g.stops().len()<=256,
        _=>false,
    }
}
fn blend(b:usvg::BlendMode)->&'static str {
    use usvg::BlendMode::*;
    match b { Normal=>"normal",Multiply=>"multiply",Screen=>"screen",Overlay=>"overlay",Darken=>"darken",Lighten=>"lighten",ColorDodge=>"color_dodge",ColorBurn=>"color_burn",HardLight=>"hard_light",SoftLight=>"soft_light",Difference=>"difference",Exclusion=>"exclusion",Hue=>"hue",Saturation=>"saturation",Color=>"color",Luminosity=>"luminosity" }
}
fn options(directory:&str)->usvg::Options<'static> {
    let mut options=usvg::Options::default();
    if !directory.is_empty(){options.resources_dir=Some(directory.into());}
    // Fontconfig generic aliases can name fonts absent on this machine. Avoid
    // silently dropping text when the default family query cannot be resolved.
    let default_selector=usvg::FontResolver::default_font_selector();
    options.font_resolver.select_font=Box::new(move |font,db| {
        default_selector(font,db).or_else(|| {
            use usvg::fontdb::{Family,Query};
            db.query(&Query{families:&[Family::Name("Arial"),Family::Name("Helvetica"),
                Family::Name("DejaVu Sans"),Family::Name("Liberation Sans"),Family::Name("Noto Sans")],
                ..Query::default()}).or_else(||db.faces().next().map(|face|face.id))
        })
    });
    options
}
fn decode(data:&[u8],directory:&str)->Result<Vec<u8>> {
    if data.len()>MAX_BYTES {return Err("SVG exceeds the 64 MiB input limit".into());}
    let mut options=options(directory);
    options.fontdb=system_fonts::database();
    let tree=usvg::Tree::from_data(data,&options).map_err(|e|e.to_string())?;
    let mut w=Writer{bytes:Vec::new(),nodes:0,rasters:0,texts:0,pixels:0};
    w.u32(0x31564753); w.f64(tree.size().width()); w.f64(tree.size().height());
    w.group(tree.root(),tiny_skia::Transform::identity(),0)?;
    w.u32(w.rasters); w.u32(w.texts);
    if w.bytes.len()>MAX_BYTES {return Err("SVG exceeds the decoded import budget".into());}
    Ok(w.bytes)
}
/// Returned allocation is owned by this bridge and released with vecto_svg_free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vecto_svg_decode(data:*const u8,len:usize,directory:*const u8,directory_len:usize,out:*mut *mut u8,out_len:*mut usize)->i32 {
    if data.is_null() || directory.is_null() || out.is_null() || out_len.is_null(){return 0;}
    let result=std::panic::catch_unwind(AssertUnwindSafe(||{
        let data=unsafe{slice::from_raw_parts(data,len)};
        let dir=std::str::from_utf8(unsafe{slice::from_raw_parts(directory,directory_len)}).map_err(|e|e.to_string())?;
        decode(data,dir)
    })).unwrap_or_else(|_|Err("SVG codec failed".into()));
    let ok=i32::from(result.is_ok());
    let bytes=result.unwrap_or_else(|e|e.into_bytes()).into_boxed_slice();
    unsafe{*out_len=bytes.len(); *out=Box::into_raw(bytes) as *mut u8;}
    ok
}
/// Preview raster for file browsers: premultiplied RGBA8 fitted inside max_side.
/// System fonts load once per process; the result is never document state.
fn thumbnail(data:&[u8],directory:&str,max_side:u32)->Result<(u32,u32,Vec<u8>)> {
    static FONTS:std::sync::OnceLock<std::sync::Arc<usvg::fontdb::Database>>=std::sync::OnceLock::new();
    if data.len()>MAX_BYTES {return Err("SVG exceeds the 64 MiB input limit".into());}
    let mut options=options(directory);
    options.fontdb=FONTS.get_or_init(||{
        let mut db=usvg::fontdb::Database::new(); db.load_system_fonts(); std::sync::Arc::new(db)
    }).clone();
    let tree=usvg::Tree::from_data(data,&options).map_err(|e|e.to_string())?;
    let size=tree.size();
    let scale=max_side.clamp(1,4096) as f32/size.width().max(size.height());
    let width=((size.width()*scale).round() as u32).max(1);
    let height=((size.height()*scale).round() as u32).max(1);
    let mut pixmap=tiny_skia::Pixmap::new(width,height).ok_or("Invalid SVG thumbnail size")?;
    resvg::render(&tree,tiny_skia::Transform::from_scale(scale,scale),&mut pixmap.as_mut());
    Ok((width,height,pixmap.take()))
}
/// Returned allocation is owned by this bridge and released with vecto_svg_free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vecto_svg_thumbnail(data:*const u8,len:usize,directory:*const u8,directory_len:usize,max_side:u32,
        out:*mut *mut u8,out_len:*mut usize,width:*mut u32,height:*mut u32)->i32 {
    if data.is_null() || directory.is_null() || out.is_null() || out_len.is_null() || width.is_null() || height.is_null(){return 0;}
    let result=std::panic::catch_unwind(AssertUnwindSafe(||{
        let data=unsafe{slice::from_raw_parts(data,len)};
        let dir=std::str::from_utf8(unsafe{slice::from_raw_parts(directory,directory_len)}).map_err(|e|e.to_string())?;
        thumbnail(data,dir,max_side)
    })).unwrap_or_else(|_|Err("SVG codec failed".into()));
    let ok=i32::from(result.is_ok());
    let (w,h,bytes)=result.unwrap_or_else(|e|(0,0,e.into_bytes()));
    let bytes=bytes.into_boxed_slice();
    unsafe{*width=w; *height=h; *out_len=bytes.len(); *out=Box::into_raw(bytes) as *mut u8;}
    ok
}
/// Fixed-size UI icon raster: premultiplied RGBA8, fitted and centered in
/// width x height. No fonts are loaded; icons must not contain text.
fn icon(data:&[u8],width:u32,height:u32)->Result<Vec<u8>> {
    if data.len()>MAX_BYTES {return Err("SVG exceeds the 64 MiB input limit".into());}
    let tree=usvg::Tree::from_data(data,&usvg::Options::default()).map_err(|e|e.to_string())?;
    let size=tree.size();
    let scale=(width as f32/size.width()).min(height as f32/size.height());
    let t=tiny_skia::Transform::from_translate((width as f32-size.width()*scale)*0.5,(height as f32-size.height()*scale)*0.5)
        .pre_scale(scale,scale);
    let mut pixmap=tiny_skia::Pixmap::new(width,height).ok_or("Invalid SVG icon size")?;
    resvg::render(&tree,t,&mut pixmap.as_mut());
    Ok(pixmap.take())
}
/// Returned allocation is owned by this bridge and released with vecto_svg_free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vecto_svg_icon(data:*const u8,len:usize,width:u32,height:u32,out:*mut *mut u8,out_len:*mut usize)->i32 {
    if data.is_null() || out.is_null() || out_len.is_null() || width==0 || height==0 || width>4096 || height>4096 {return 0;}
    let result=std::panic::catch_unwind(AssertUnwindSafe(||icon(unsafe{slice::from_raw_parts(data,len)},width,height)))
        .unwrap_or_else(|_|Err("SVG codec failed".into()));
    let ok=i32::from(result.is_ok());
    let bytes=result.unwrap_or_else(|e|e.into_bytes()).into_boxed_slice();
    unsafe{*out_len=bytes.len(); *out=Box::into_raw(bytes) as *mut u8;}
    ok
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vecto_svg_free(data:*mut u8,len:usize) {
    if !data.is_null(){unsafe{drop(Box::from_raw(std::ptr::slice_from_raw_parts_mut(data,len)));}}
}
