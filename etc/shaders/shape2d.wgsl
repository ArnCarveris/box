// 2D shapes: instanced unit quads shaded with the analytic signed distance of a rounded
// rectangle (Rect, Circle) or a line segment, anti-aliased over the screen footprint of each
// fragment so edges stay crisp at any scale, distance and angle.
//
// The coplanar layers of a group (a screen and the shapes and texts on it, render/plane.c) are
// placed on the plane of its anchor (plane_position) and told apart by their rank in the draw
// order of their tree (ranked_depth).
//
// A shape is seen through the fog between it and the eye as the meshes around it are (fogged):
// the fog of the sector it is in (sectors.wgsl) and that of the fog volumes (fog_blend.wgsl).
//
// In a view that scales or tone maps its image the colors of a shape are display values: they
// are taken back to the HDR values the exposure and the operator of the view map to them
// (displayed), so in clear air a screen shows its authored colors whatever the exposure, and
// its bright strokes are bright HDR values that bloom and that the fog dims less than a lit
// wall. A view without, such as a HUD, draws them as they are.
#include "include/lights.wgsl"
#include "include/render_origin.wgsl"
#include "include/sectors.wgsl"
#include "include/fog_blend.wgsl"
#include "include/tonemap_curve.wgsl"
#include "include/math.wgsl"

// BlendMode of the pipeline: the output is shaped for the blend equation it is drawn with.
override blend_mode: u32 = 0u;

// The instances are polygons (Polygon2D): the vertex stage places the quad on the bounds of the
// polygon record of each instance.
override polygon: bool = false;

@group(0) @binding(0) var<uniform> view: View;

// The clamping trilinear sampler the froxel grid is looked up with (fog_froxels)
@group(0) @binding(10) var aerial_sampler: sampler;

// Depth slope in pixels the depth of an instance is lifted by per rank
const rank_slope: f32 = 1.0 / 64.0;

// Part of the depth of an instance it is lifted by per rank in a perspective view
const rank_depth: f32 = 1.0 / 131072.0;

// The area of a ClipChildren element (box_render_clip_t): x and y are the first two rows of its
// inverse world transform, area its half extents, corner radius and the index of its parent clip.
struct Clip {
    x: vec4f,
    y: vec4f,
    area: vec4f,
};

// Part of the magnitude of the positions involved a vertex may stand off the plane of its layer
// group and still be moved onto it: 16 times the rounding of an f32 value
const plane_tolerance: f32 = 1.0 / 1048576.0;

// Most nested clips a fragment intersects, BOX_RENDER_CLIP_DEPTH
const clip_depth: u32 = 16u;

@group(0) @binding(11) var<storage, read> clips: array<Clip>;

@group(1) @binding(0) var albedo_map: texture_2d<f32>;
@group(1) @binding(2) var distance_map: texture_2d<f32>;
@group(1) @binding(4) var material_sampler: sampler;

// The transform stream of the instance page (InstanceTransform of instance.wgsl): the rows of
// the model matrix and the cell of a world record.
struct Shape2DTransform {
    rows: array<vec4f, 3>,
    cell: vec4i,
};

// Edge of a cell of the grid the instances are placed on (ORIGIN_CELL of instance.wgsl).
const SHAPE2D_CELL: i32 = 1024;

// The shading stream of the 2D instance page (box_render_shading_t, see instance.wgsl) with the
// material words read as integers. color is the linear color and alpha as unorm16x4: r | g << 16,
// b | a << 16.
struct Shape2DShading {
    emissive: vec4f,
    shape: vec4u,
    uv: vec4f,
    color: vec2u,
    ids: vec2u,
    // x: index of the plane record of its layer group in the clip buffer, 0 for none
    plane: vec4u,
};

@group(2) @binding(0) var<storage, read> transforms: array<Shape2DTransform>;
@group(2) @binding(2) var<storage, read> shadings: array<Shape2DShading>;

struct VertexIn {
    @location(0) position: vec3f,
    @location(3) slot: u32,
};

struct VertexOut {
    @builtin(position) pos: vec4f,
    // Position in shape units, the shape centered on the origin
    @location(0) local: vec2f,
    // Texture coordinate across the shape before the UV transform, 0..1 inside the shape
    @location(1) uv: vec2f,
    // Half extents of the shape in shape units
    @location(2) @interpolate(flat) extent: vec2f,
    // Corner radius and border width in shape units
    @location(3) @interpolate(flat) params: vec2f,
    // Border color of a rectangle; x the field offset of a glyph, its bold weight
    @location(4) @interpolate(flat) border: vec4f,
    @location(5) @interpolate(flat) color: vec4f,
    @location(6) @interpolate(flat) emissive: vec3f,
    @location(7) @interpolate(flat) uv_transform: vec4f,
    // 1 for a glyph, 0 for a shape
    @location(8) @interpolate(flat) glyph: f32,
    // World position, which the clips map into the plane of their element
    @location(9) world: vec3f,
    // Clip index, 0 for none
    @location(10) @interpolate(flat) clip: u32,
    // Rank in the draw order of the tree of the instance
    @location(11) @interpolate(flat) rank: u32,
    // Index of the polygon record of a polygon, 0 for any other shape
    @location(12) @interpolate(flat) record: u32,
    // Position relative to the render origin, as the meshes
    // rebuild it: where the fog is looked up
    @location(13) fog_world: vec3f,
    // Unit normal of the plane of the shape, zero for a degenerate model matrix
    @location(14) @interpolate(flat) normal: vec3f,
};

struct FragmentOut {
    @location(0) color: vec4f,
    @builtin(frag_depth) depth: f32,
};

// Pixels the image moves per model unit along a direction, at a projected point.
fn pixels_per_unit(mvp: mat4x4f, clip: vec4f, dir: vec2f) -> f32 {
    let d = mvp * vec4f(dir, 0.0, 0.0);
    let w = max(clip.w, 1e-6);
    let ndc = (d.xy * w - clip.xy * d.w) / (w * w);
    return select(0.0, length(ndc * 0.5 * view.viewport.xy), clip.w > 1e-6);
}

// Clip position of a point of a 2D shape on the plane of its layer group: the plane record
// (box_render_plane_t) at index of the clip buffer holds the origin of the anchor of the group in
// the local frame and the unit normal of its plane.
//
// The layers of a group are coplanar, but the world transform of each one rounds to f32 on its
// own, which puts it off the plane of the anchor by some 1e-7 of its distance from the local
// origin, more than the rank lift of ranked_depth far out. The point is moved onto the plane
// along its normal and placed from the origin of the anchor, which every layer of the group
// projects alike, so the rank alone orders the layers. A point that stands off the plane by more
// than that rounding (plane_tolerance), a layer that is not coplanar, keeps its own position, as
// does a point without a plane record.
//
// model is the model matrix relative to the render origin, point the position in it and own its
// clip position. The anchor of the record is a world position.
fn plane_position(index: u32, model: mat4x4f, point: vec4f, own: vec4f) -> vec4f {
    var result = own;
    if (index != 0u && index < arrayLength(&clips)) {
        let record = clips[index];
        let normal = record.y.xyz;
        let o = render_origin(view.origin);
        let anchor = (record.x.xyz - vec3f(o.whole)) - o.rest;

        // The origins are near each other and their difference exact
        let offset = (model[3].xyz - anchor) + (model * vec4f(point.xy, 0.0, 0.0)).xyz;
        let off = dot(normal, offset);
        let reach = max(max(abs(record.x.x), abs(record.x.y)), abs(record.x.z)) + length(offset);
        if (any(normal != vec3f(0.0)) && abs(off) <= plane_tolerance * reach) {
            let on = offset - normal * off;
            result = view.view_proj * vec4f(anchor, 1.0) + view.view_proj * vec4f(on, 0.0);
        }
    }

    return result;
}

@vertex fn vs(v: VertexIn) -> VertexOut {
    let inst = shadings[v.slot];
    let t = transforms[v.slot];
    let r = t.rows;
    var offset = vec3f(0.0);
    if (t.cell.w != 0) {
        let o = render_origin(view.origin);
        offset = vec3f(t.cell.xyz * SHAPE2D_CELL - o.whole) - o.rest;
    }
    let model = mat4x4f(vec4f(r[0].x, r[1].x, r[2].x, 0.0), vec4f(r[0].y, r[1].y, r[2].y, 0.0),
        vec4f(r[0].z, r[1].z, r[2].z, 0.0),
        vec4f(r[0].w + offset.x, r[1].w + offset.y, r[2].w + offset.z, 1.0));
    let mvp = view.view_proj * model;
    var origin = vec2f(0.0);
    var axis = vec2f(1.0, 0.0);
    var to_model = vec2f(1.0);
    var extent: vec2f;
    var bounds = vec4f(0.0);
    var o: VertexOut;
    o.params = vec2f(0.0);
    o.border = vec4f(0.0);
    o.record = 0u;
    let glyph = !polygon && inst.emissive.w == 0.0;
    if (polygon) {
        let index = u32(max(inst.emissive.w, 0.0) + 0.5);
        if (index != 0u && index < arrayLength(&clips)) {
            bounds = clips[index].x;
        }

        to_model = 1.0 / max(2.0 * (abs(bounds.xy) + bounds.zw), vec2f(1e-20));
        origin = bounds.xy * to_model;
        extent = bounds.zw;
        o.params = vec2f(0.0, bitcast<f32>(inst.shape.y));
        o.border = vec4f(unpack2x16float(inst.shape.z), unpack2x16float(inst.shape.w));
        o.record = index;
    } else if (glyph) {
        extent = vec2f(0.5);
        o.params = vec2f(bitcast<f32>(inst.shape.x), bitcast<f32>(inst.shape.y));
        o.border = vec4f(bitcast<f32>(inst.shape.z), 0.0, 0.0, 0.0);
    } else if (inst.emissive.w < 0.0) {
        let a = bitcast<vec2f>(inst.shape.xy);
        let b = bitcast<vec2f>(inst.shape.zw);
        let len = length(b - a);
        axis = select(vec2f(1.0, 0.0), (b - a) / len, len > 0.0);
        to_model = 1.0 / (2.0 * max(abs(a), abs(b)) + vec2f(-inst.emissive.w));
        origin = (a + b) * 0.5 * to_model;
        extent = vec2f(len, -inst.emissive.w) * 0.5;
    } else {
        let aspect = max(inst.emissive.w, 1e-6);
        extent = select(vec2f(1.0, 1.0 / aspect), vec2f(aspect, 1.0), aspect >= 1.0);
        to_model = 0.5 / extent;
        o.params = vec2f(bitcast<f32>(inst.shape.x), bitcast<f32>(inst.shape.y));
        o.border = vec4f(unpack2x16float(inst.shape.z), unpack2x16float(inst.shape.w));
        if (o.params.y < 0.0) {
            o.border = vec4f(bitcast<f32>(inst.shape.z), bitcast<f32>(inst.shape.w), 0.0, 0.0);
        }
    }

    let dir_x = axis * to_model;
    let dir_y = vec2f(-axis.y, axis.x) * to_model;
    let corner = sign(v.position.xy);
    let edge = corner * extent;
    let clip = mvp * vec4f(origin + dir_x * edge.x + dir_y * edge.y, 0.0, 1.0);
    let ppu = vec2f(pixels_per_unit(mvp, clip, dir_x), pixels_per_unit(mvp, clip, dir_y));
    let limit = 2.0 * max(extent.x, extent.y);
    let grow = min(1.0 / max(ppu, vec2f(1e-9)), vec2f(limit));
    let pad = select(vec2f(0.0), grow, (ppu > vec2f(0.0)) & vec2<bool>(!glyph));
    let q = edge + corner * pad;
    let point = vec4f(origin + dir_x * q.x + dir_y * q.y, 0.0, 1.0);
    o.pos = plane_position(inst.plane.x, model, point, mvp * point);
    o.world = (model * point).xyz;
    o.fog_world = o.world;
    let across = cross(model[0].xyz, model[1].xyz);
    o.normal = select(vec3f(0.0), normalize(across), dot(across, across) > 0.0);
    o.clip = inst.ids.x;
    o.rank = inst.ids.y;
    o.local = q + bounds.xy;
    o.uv = vec2f(q.x / (2.0 * extent.x) + 0.5, 0.5 - q.y / (2.0 * extent.y));
    o.extent = extent;
    o.color = vec4f(unpack2x16unorm(inst.color.x), unpack2x16unorm(inst.color.y));
    o.emissive = inst.emissive.rgb;
    o.uv_transform = inst.uv;
    o.glyph = select(0.0, 1.0, glyph);
    return o;
}

// Signed distance to a rectangle with rounded corners centered on the origin, negative inside.
fn rounded_box(p: vec2f, extent: vec2f, radius: f32) -> f32 {
    let r = clamp(radius, 0.0, min(extent.x, extent.y));
    let q = abs(p) - extent + vec2f(r);
    return length(max(q, vec2f(0.0))) + min(max(q.x, q.y), 0.0) - r;
}

// Error function, the approximation of Abramowitz and Stegun 7.1.27 (error below 5e-4).
fn erf_approx(x: f32) -> f32 {
    let a = abs(x);
    let t = 1.0 + (0.278393 + (0.230389 + (0.000972 + 0.078108 * a) * a) * a) * a;
    let t2 = t * t;
    return sign(x) * (1.0 - 1.0 / (t2 * t2));
}

// Coverage of a shadow: the Gaussian falloff of the signed distance to the shadow box, the quad
// of the given half extents minus 3 standard deviations on each side. The standard deviation is
// widened by the footprint of the pixel, px in shape units, as by a Gaussian of 0.4 pixels (the
// slope of a one pixel ramp), so the edge of a shadow without blur is anti-aliased.
fn shadow_coverage(p: vec2f, extent: vec2f, radius: f32, sigma: f32, px: f32) -> f32 {
    let box_extent = max(extent - vec2f(3.0 * sigma), vec2f(0.0));
    let d = rounded_box(p, box_extent, radius);
    let s = max(sqrt(sigma * sigma + 0.16 * px * px), 1e-9);
    return 0.5 - 0.5 * erf_approx(d / (s * 1.41421356));
}

// Part of a pixel covered by the inside of an edge at a distance, the pixel being px wide.
fn coverage(d: f32, px: f32) -> f32 {
    return clamp(0.5 - d / max(px, 1e-6), 0.0, 1.0);
}

// Weight of a shadow under a pixel its element covers a part cover of with an alpha: the shadow
// left on the part outside the element once the element is drawn over it, 0 where the element
// covers the whole pixel.
fn cutout(cover: f32, alpha: f32) -> f32 {
    let rest = 1.0 - alpha * cover;
    return select(0.0, clamp((1.0 - cover) / max(rest, 1e-6), 0.0, 1.0), rest > 1e-5);
}

// Linear light one step of an 8-bit sRGB target spans at a linear value, from the slope of the
// sRGB curve (constant on its linear segment below 0.0031308).
fn srgb_step(l: f32) -> f32 {
    return 2.4 / (1.055 * 255.0) * pow(max(l, 0.0031308), 1.0 - 1.0 / 2.4);
}

// Dithered alpha of a shadow of a linear color at a pixel: interleaved gradient noise (Jimenez
// 2014) of about one step of an 8-bit sRGB target. The amplitude is the smaller of the step over
// black and over white, so the noise stays within a step over any background, and is bounded by
// the distance of the alpha to 0 and 1, so it never clamps and the average stays the alpha.
fn shadow_dither(alpha: f32, color: vec3f, pos: vec2f) -> f32 {
    let bright = max(max(color.r, color.g), color.b);
    let dark = 1.0 - min(min(color.r, color.g), color.b);
    let over_black = srgb_step(alpha * bright) / max(bright, 1e-6);
    let over_white = srgb_step(1.0 - alpha * dark) / max(dark, 1e-6);
    let amplitude = min(min(over_black, over_white), 2.0 * min(alpha, 1.0 - alpha));
    let n = interleaved_gradient_noise(floor(pos));
    return alpha + (n - 0.5) * amplitude;
}

fn median(v: vec3f) -> f32 {
    return max(min(v.r, v.g), min(max(v.r, v.g), v.b));
}

// Coverage of a glyph after msdfgen's screenPxRange shader: the median of the field at level 0
// (a mip would average the channels and break the median) is the distance to the outline,
// scaled from the range of the page to screen pixels with the Euclidean footprint of a pixel, so
// rotation changes nothing. Below one pixel of range the edge stays one pixel wide and the glyph
// fades with the range instead of aliasing. offset is added to the distance, 0 for a regular
// glyph and the bold weight for a bold one; the coverage is rescaled so the empty field of a
// small bold glyph stays 0.
//
// uv_dx and uv_dy are the derivatives of uv, taken by the caller in uniform control flow.
fn glyph_coverage(uv: vec2f, uv_dx: vec2f, uv_dy: vec2f, range: vec2f, offset: f32) -> f32 {
    let field = textureSampleLevel(distance_map, material_sampler, uv, 0.0);
    let footprint = vec2f(length(vec2f(uv_dx.x, uv_dy.x)), length(vec2f(uv_dx.y, uv_dy.y)));
    let texels = vec2f(1.0) / max(footprint, vec2f(1e-9));
    let px_range = 0.5 * dot(range, texels);
    let scale = max(px_range, 1.0);
    let empty = clamp((offset - 0.5) * scale + 0.5, 0.0, 0.999);
    let cover = clamp((median(field.rgb) - 0.5 + offset) * scale + 0.5, 0.0, 1.0);
    return (cover - empty) / (1.0 - empty) * clamp(px_range, 0.0, 1.0);
}

// sRGB encoding and decoding of a linear value in 0..1.
fn srgb_encode(l: f32) -> f32 {
    return select(1.055 * pow(l, 1.0 / 2.4) - 0.055, 12.92 * l, l <= 0.0031308);
}

fn srgb_decode(e: f32) -> f32 {
    return select(pow((e + 0.055) / 1.055, 2.4), e / 12.92, e <= 0.04045);
}

// Coverage of a glyph of a linear color corrected for the blend in linear light, so dark text on
// a light background is as heavy to the eye as light text on a dark one. The background is not
// known to the shader: a text of display luminance t is taken to lie on a background of 1 - t.
// Light text (t of 0.5 and up) keeps its coverage. Dark text gets the alpha that moves the
// display value of the background toward it by as much as the coverage moves the mirrored pair,
// light text of 1 - t on a background of t: 1 - enc(L + c (B - L)), L and B the linear
// luminances of the text and of the background.
fn glyph_contrast(cover: f32, color: vec3f) -> f32 {
    let lum = clamp(dot(color, vec3f(0.2126, 0.7152, 0.0722)), 0.0, 1.0);
    let t = srgb_encode(lum);
    let b = srgb_decode(1.0 - t);
    let reach = srgb_decode(1.0 - srgb_encode(lum + cover * (b - lum)));
    let alpha = clamp((b - reach) / max(b - lum, 1e-6), 0.0, 1.0);
    return select(alpha, cover, t >= 0.499);
}

// Coverage of a fragment by the clips of its instance, the product over the chain of nested
// clips. The distance to each rounded area, or to the outline of a clip whose negative corner
// radius is the index of its polygon record, is scaled to pixels by the footprint of the fragment
// in the plane of the clip along the gradient of the distance, so the clip edge is anti-aliased
// like the edge of a shape; an empty area covers nothing. The derivatives come in from uniform
// control flow.
fn clip_coverage(first: u32, world: vec3f, world_dx: vec3f, world_dy: vec3f) -> f32 {
    var cover = 1.0;
    var index = first;
    let count = arrayLength(&clips);
    for (var i = 0u; i < clip_depth && index != 0u && index < count; i++) {
        let c = clips[index];
        let p = vec2f(dot(c.x, vec4f(world, 1.0)), dot(c.y, vec4f(world, 1.0)));
        let dx = vec2f(dot(c.x.xyz, world_dx), dot(c.y.xyz, world_dx));
        let dy = vec2f(dot(c.x.xyz, world_dy), dot(c.y.xyz, world_dy));
        if (c.area.z < 0.0) {
            let s = polygon_distance(u32(-c.area.z + 0.5), p);
            let px = length(vec2f(dot(s.yz, dx), dot(s.yz, dy)));
            cover *= coverage(s.x - s.w, px);
        } else {
            let r = clamp(c.area.z, 0.0, min(c.area.x, c.area.y));
            let q = abs(p) - c.area.xy + vec2f(r);
            let d = length(max(q, vec2f(0.0))) + min(max(q.x, q.y), 0.0) - r;
            let corner = (q.x > 0.0) & (q.y > 0.0);
            let side = select(vec2f(0.0, 1.0), vec2f(1.0, 0.0), q.x > q.y);
            let toward = select(side, normalize(max(q, vec2f(1e-20))), corner);
            let g = toward * select(vec2f(1.0), vec2f(-1.0), p < vec2f(0.0));
            let px = length(vec2f(dot(g, dx), dot(g, dy)));
            cover *= select(coverage(d, px), 0.0, min(c.area.x, c.area.y) <= 0.0);
        }

        index = u32(max(c.area.w, 0.0) + 0.5);
    }

    return cover;
}

// The HDR color of a display color in a view that scales or tone maps its image (View.display):
// what the exposure and the operator of the view map back to it. A Multiply, Screen or Min
// color is a factor of the target, not a light, and keeps its value, as do the colors of a view
// without.
fn displayed(color: vec3f) -> vec3f {
    if (view.display.z == 0.0 || blend_mode == 4u || blend_mode == 5u || blend_mode == 7u) {
        return color;
    }

    return display_to_hdr(color, view.display.x, u32(view.display.y + 0.5));
}

fn output(display: vec3f, alpha: f32, cover: f32) -> vec4f {
    let color = displayed(display);
    switch blend_mode {
        case 2u: {
            return vec4f(color * cover, alpha);
        }
        case 4u, 7u: {
            return vec4f(mix(vec3f(1.0), color, alpha), alpha);
        }
        case 5u, 8u: {
            return vec4f(color * alpha, alpha);
        }
        default: {
            return vec4f(color, alpha);
        }
    }
}

// Output of a fragment seen through the fog between it and the eye, shaped for the blend equation
// as sector_fogged and fog_blended shape the color of a mesh (mesh_common.wgsl).
//
// The fog of the sectors is that of the sector on the side of the plane of the shape that faces the
// eye (sector_fragment), so a screen on a wall belongs to the room it is seen from. The fog volumes
// come after it, as for a mesh. Every 2D shape draws after the fog apply draw, an Opaque one with
// the AlphaBlend equation, so each adds the fog volumes in front of itself, whatever its blend
// mode. The shadow of a shape is fogged as a shape: drawn over the surface it falls on, it
// darkens that surface and leaves the fog in front of it.
//
// A view without sectors and fog volumes, such as a HUD, leaves the output as it is.
fn fogged(out: vec4f, f: VertexOut) -> vec4f {
    // A Multiply or Min fragment would tint the fog in front of the target, it is left as it is
    if (blend_mode == 4u || blend_mode == 7u) {
        return out;
    }

    let toward = dot(f.normal, view.camera.xyz - f.fog_world) >= 0.0;
    sector_fragment(f.fog_world, select(-f.normal, f.normal, toward), 0u);
    let sector = sector_fog(f.fog_world);
    let volumes = fog_froxels(f.pos, f.fog_world);

    // The light the sector scatters in passes the fog volumes in front of it
    let transmittance = sector.w * volumes.a;
    let inscatter = sector.rgb * volumes.a + volumes.rgb;
    switch blend_mode {
        case 0u, 1u: {
            return vec4f(out.rgb * transmittance + inscatter, out.a);
        }
        case 2u: {
            return vec4f(out.rgb * transmittance + inscatter * out.a, out.a);
        }
        default: {
            return vec4f(out.rgb * transmittance, out.a);
        }
    }
}

// Depth of a fragment lifted over the coplanar elements of its tree drawn before it. The layers
// of a group lie on one plane (plane_position), so the lift needs to clear only the precision of
// the depth; other coplanar elements of a tree are each off by the rounding of their transform.
// A floating element, with the top bit of its rank set, is nearest in an orthographic view, so it
// draws over everything the view drew before it and under the floating elements drawn after it.
fn ranked_depth(depth: f32, rank: u32) -> f32 {
    let ortho = view.lights.w == 1u;
    let order = rank & 0x7fffffffu;
    let slope = max(abs(dpdx(depth)), abs(dpdy(depth)));
    let part = select(rank_depth, 0.0, ortho);
    let lifted = depth + f32(order) * (rank_slope * slope + part * depth);
    return select(lifted, 1.0, ortho && rank >= 0x80000000u);
}

@fragment fn fs(f: VertexOut) -> FragmentOut {
    if (view_cut(f.pos)) {
        discard;
    }

    let depth = ranked_depth(f.pos.z, f.rank);
    let world_dx = dpdx(f.world);
    let world_dy = dpdy(f.world);
    let footprint = vec2f(
        length(vec2f(dpdx(f.local.x), dpdy(f.local.x))),
        length(vec2f(dpdx(f.local.y), dpdy(f.local.y))));
    let extent = max(f.extent, footprint * 0.5);
    let thin = f.extent.x * f.extent.y / max(extent.x * extent.y, 1e-20);
    let d = rounded_box(f.local, extent, f.params.x);
    let inner_extent = max(extent - vec2f(f.params.y), vec2f(0.0));
    let inner = rounded_box(f.local, inner_extent, f.params.x - f.params.y);
    let px = length(vec2f(dpdx(d), dpdy(d)));
    let inner_px = length(vec2f(dpdx(inner), dpdy(inner)));
    let uv = clamp(f.uv, vec2f(0.0), vec2f(1.0)) * f.uv_transform.xy + f.uv_transform.zw;
    let uv_dx = dpdx(uv);
    let uv_dy = dpdy(uv);
    let texel = textureSample(albedo_map, material_sampler, uv);
    let glyph = f.glyph > 0.5;
    let shape_cover = coverage(d, px);
    let fill = select(1.0, coverage(inner, inner_px), f.params.y > 0.0);
    let shape_color = mix(f.border.rgb, f.color.rgb * texel.rgb, fill);
    let color = select(shape_color, f.color.rgb, glyph) + f.emissive;
    // The glyph coverage and its contrast correction take no derivatives and run only for
    // glyphs; the other shapes discard them.
    var glyph_cover = 0.0;
    if (glyph) {
        glyph_cover = glyph_coverage(uv, uv_dx, uv_dy, f.params, f.border.x);
        if (blend_mode <= 2u) {
            glyph_cover = glyph_contrast(glyph_cover, color);
        }
    }
    let shape_alpha = shape_cover * thin * f.color.a * mix(f.border.a, texel.a, fill);
    var alpha = select(shape_alpha, glyph_cover * f.color.a, glyph);
    var cover = select(shape_cover, glyph_cover, glyph);
    if (f.clip != 0u) {
        let clipped = clip_coverage(f.clip, f.world, world_dx, world_dy);
        alpha *= clipped;
        cover *= clipped;
    }

    if (alpha <= 0.001) {
        discard;
    }

    return FragmentOut(fogged(output(color, alpha, cover), f), depth);
}

// Distance of a point to one edge of a polygon, squared, with the vector from the nearest point of
// the edge to it, and whether a ray from it toward +x crosses the edge (1) or not (0): the edge is
// its start in e.xy and its end in e.zw.
fn polygon_edge(p: vec2f, e: vec4f) -> vec4f {
    let ab = e.zw - e.xy;
    let w = p - e.xy;
    let len = dot(ab, ab);
    let t = select(0.0, clamp(dot(w, ab) / len, 0.0, 1.0), len > 0.0);
    let v = w - ab * t;
    let crosses = (e.y > p.y) != (e.w > p.y) && p.x < e.x + (p.y - e.y) * ab.x / ab.y;
    return vec4f(dot(v, v), v, select(0.0, 1.0, crosses));
}

// The nearest edge of a polygon so far: x its squared distance, yz the vector from it to the
// point, w the edges a ray from the point toward +x crossed.
struct PolygonNearest {
    best: f32,
    dir: vec2f,
    crossings: f32,
};

// Take one edge of a polygon into the nearest edge so far, when it is one of its edges.
fn polygon_step(p: vec2f, e: vec4f, valid: bool, n: ptr<function, PolygonNearest>) {
    if (valid) {
        let d = polygon_edge(p, e);
        (*n).crossings += d.w;
        if (d.x < (*n).best) {
            (*n).best = d.x;
            (*n).dir = d.yz;
        }
    }
}

// Distance of a point to the polygon of a polygon record: x the signed distance to the outline of
// a filled polygon (negative inside by the even-odd rule) or the distance to the polyline of a
// stroke, yz the unit direction it grows in, w half the width of a stroke, 0 for a filled one.
// The edges come in chunks of 5 records, 14 edges after the bounds of the chunk: a chunk whose
// bounds are farther than the nearest edge so far and that the ray toward +x cannot cross (any
// chunk of a stroke, which counts no crossings) is skipped. The nearest distance starts at the
// least distance to the farthest corner of the bounds of a chunk, within which that chunk has an
// edge, so the first chunks are skipped too when they are far.
// The loop is not uniform, so it takes no derivatives; its callers take them before it.
fn polygon_distance(index: u32, p: vec2f) -> vec4f {
    let count = arrayLength(&clips);
    var head = vec4f(0.0);
    if (index != 0u && index < count) {
        head = clips[index].y;
    }

    let edges = u32(max(head.x, 0.0));
    let filled = head.y <= 0.0;
    var bound = 1e30;
    for (var first = 0u; first < edges; first += 14u) {
        let r = index + 1u + first / 14u * 5u;
        if (r + 4u >= count) {
            break;
        }

        let b = clips[r].x;
        let far = max(abs(b.xy - p), abs(b.zw - p));
        bound = min(bound, dot(far, far));
    }

    var n = PolygonNearest(bound * 1.0001 + 1e-12, vec2f(0.0, 1.0), 0.0);
    for (var first = 0u; first < edges; first += 14u) {
        let r = index + 1u + first / 14u * 5u;
        if (r + 4u >= count) {
            break;
        }

        let c = clips[r];
        let outside = max(max(c.x.xy - p, p - c.x.zw), vec2f(0.0));
        let crossed = filled && p.y >= c.x.y && p.y < c.x.w && p.x < c.x.z;
        if (dot(outside, outside) >= n.best && !crossed) {
            continue;
        }

        let left = edges - first;
        polygon_step(p, c.y, true, &n);
        polygon_step(p, c.area, left > 1u, &n);
        for (var k = 1u; k < 5u; k += 1u) {
            let e = clips[r + k];
            polygon_step(p, e.x, left > k * 3u - 1u, &n);
            polygon_step(p, e.y, left > k * 3u, &n);
            polygon_step(p, e.area, left > k * 3u + 1u, &n);
        }
    }

    let d = sqrt(n.best);
    let dir = select(vec2f(0.0, 1.0), n.dir / d, d > 1e-20);
    let inside = filled && fract(n.crossings * 0.5) > 0.25;
    return select(vec4f(d, dir, head.y), vec4f(-d, -dir, 0.0), inside);
}

// Polygon2D shapes: the signed distance to the edges of the polygon record anti-aliased over the
// footprint of the fragment along its gradient, with the border, the image over the bounds, the
// tint and the clip of fs.
@fragment fn fs_polygon(f: VertexOut) -> FragmentOut {
    if (view_cut(f.pos)) {
        discard;
    }

    let depth = ranked_depth(f.pos.z, f.rank);
    let world_dx = dpdx(f.world);
    let world_dy = dpdy(f.world);
    let local_dx = dpdx(f.local);
    let local_dy = dpdy(f.local);
    let uv = clamp(f.uv, vec2f(0.0), vec2f(1.0)) * f.uv_transform.xy + f.uv_transform.zw;
    let texel = textureSample(albedo_map, material_sampler, uv);
    let s = polygon_distance(f.record, f.local);
    let px = length(vec2f(dot(s.yz, local_dx), dot(s.yz, local_dy)));
    var d = s.x;
    var thin = 1.0;
    if (s.w > 0.0) {
        let stroke = max(s.w, px * 0.5);
        d = s.x - stroke;
        thin = s.w / stroke;
    }

    let shape_cover = coverage(d, px);
    let fill = select(1.0, coverage(d + f.params.y, px), f.params.y > 0.0);
    let color = mix(f.border.rgb, f.color.rgb * texel.rgb, fill) + f.emissive;
    var alpha = shape_cover * thin * f.color.a * mix(f.border.a, texel.a, fill);
    var cover = shape_cover;
    if (f.clip != 0u) {
        let clipped = clip_coverage(f.clip, f.world, world_dx, world_dy);
        alpha *= clipped;
        cover *= clipped;
    }

    if (alpha <= 0.001) {
        discard;
    }

    return FragmentOut(fogged(output(color, alpha, cover), f), depth);
}

// The shadows of Polygon2D shapes: the Gaussian falloff of the distance to the outline moved by
// the offset and grown by the spread, cut out by the polygon.
@fragment fn fs_shadow_polygon(f: VertexOut) -> FragmentOut {
    if (view_cut(f.pos)) {
        discard;
    }

    let depth = ranked_depth(f.pos.z, f.rank);
    let world_dx = dpdx(f.world);
    let world_dy = dpdy(f.world);
    let local_dx = dpdx(f.local);
    let local_dy = dpdy(f.local);
    let footprint = vec2f(
        length(vec2f(local_dx.x, local_dy.x)),
        length(vec2f(local_dx.y, local_dy.y)));
    let half = f.uv_transform.z;
    let index = u32(max(f.params.x, 0.0) + 0.5);
    var center = vec2f(0.0);
    if (index != 0u && index < arrayLength(&clips)) {
        center = clips[index].x.xy;
    }

    let p = (f.local - f.uv_transform.xy) * half + center;
    let shift = -f.uv_transform.xy * half;
    let shape = polygon_distance(index, p);
    let moved = polygon_distance(index, p - shift);
    let sigma = -f.params.y * half;
    let px = max(footprint.x, footprint.y) * half;
    let sd = max(sqrt(sigma * sigma + 0.16 * px * px), 1e-9);
    var cover = 0.5 - 0.5 * erf_approx((moved.x - f.border.x) / (sd * 1.41421356));
    let cut_px = length(vec2f(dot(shape.yz, local_dx), dot(shape.yz, local_dy))) * half;
    cover *= cutout(coverage(shape.x, cut_px), f.border.y);
    var alpha = shadow_dither(cover * f.color.a, f.color.rgb, f.pos.xy);
    if (f.clip != 0u) {
        let clipped = clip_coverage(f.clip, f.world, world_dx, world_dy);
        alpha *= clipped;
        cover *= clipped;
    }

    if (alpha <= 0.001) {
        discard;
    }

    return FragmentOut(fogged(output(f.color.rgb, alpha, cover), f), depth);
}

// Texture coordinate of a position along one axis of a sliced image and its rate of change per
// unit of the position: edges are the four edges of the parts, coords the coordinates at them,
// period the length the middle part repeats at, 0 when it stretches, half half a texel. The
// coordinate stays half a texel inside its part, so the filter does not blend in the texels of
// the next part at a seam or of the far end of a tile where it repeats.
fn slice_axis(p: f32, edges: vec4f, coords: vec4f, period: f32, half: f32) -> vec2f {
    var c = vec2f(coords.y, coords.z);
    var r: vec2f;
    if (p < edges.y) {
        let k = (coords.y - coords.x) / max(edges.y - edges.x, 1e-9);
        c = vec2f(coords.x, coords.y);
        r = vec2f(coords.x + (p - edges.x) * k, k);
    } else if (p > edges.z) {
        let k = (coords.w - coords.z) / max(edges.w - edges.z, 1e-9);
        c = vec2f(coords.z, coords.w);
        r = vec2f(coords.z + (p - edges.z) * k, k);
    } else if (period > 0.0) {
        let t = fract((p - edges.y) / period);
        r = vec2f(coords.y + (coords.z - coords.y) * t, (coords.z - coords.y) / period);
    } else {
        let k = (coords.z - coords.y) / max(edges.z - edges.y, 1e-9);
        r = vec2f(coords.y + (p - edges.y) * k, k);
    }

    let lo = min(c.x, c.y);
    let hi = max(c.x, c.y);
    let inset = min(half, (hi - lo) * 0.5);
    return vec2f(clamp(r.x, lo + inset, hi - inset), r.y);
}

// The 2D shapes with an ImageSlice: fs with the texel of the part of the nine slice image under
// the fragment, transparent in the center of a hollow one.
@fragment fn fs_slice(f: VertexOut) -> FragmentOut {
    if (view_cut(f.pos)) {
        discard;
    }

    let depth = ranked_depth(f.pos.z, f.rank);
    let world_dx = dpdx(f.world);
    let world_dy = dpdy(f.world);
    let uv_dx = dpdx(f.uv);
    let uv_dy = dpdy(f.uv);
    let footprint = vec2f(
        length(vec2f(dpdx(f.local.x), dpdy(f.local.x))),
        length(vec2f(dpdx(f.local.y), dpdy(f.local.y))));
    let extent = max(f.extent, footprint * 0.5);
    let thin = f.extent.x * f.extent.y / max(extent.x * extent.y, 1e-20);
    let d = rounded_box(f.local, extent, f.params.x);
    let inner_extent = max(extent - vec2f(f.params.y), vec2f(0.0));
    let inner = rounded_box(f.local, inner_extent, f.params.x - f.params.y);
    let px = length(vec2f(dpdx(d), dpdy(d)));
    let inner_px = length(vec2f(dpdx(inner), dpdy(inner)));

    let index = u32(max(f.uv_transform.x, 0.0) + 0.5);
    let count = arrayLength(&clips);
    var texel = vec4f(0.0);
    if (index != 0u && index + 1u < count) {
        let a = clips[index];
        let b = clips[index + 1u];
        let p = clamp(f.uv, vec2f(0.0), vec2f(1.0));
        let mid_x = (p.x >= a.x.y) & (p.x <= a.x.z);
        let mid_y = (p.y >= a.y.y) & (p.y <= a.y.z);
        let half = 0.5 / vec2f(textureDimensions(albedo_map));
        let su = slice_axis(p.x, a.x, a.area, select(b.y.x, b.y.z, mid_y), half.x);
        let sv = slice_axis(p.y, a.y, b.x, select(b.y.y, b.y.w, mid_x), half.y);
        let k = vec2f(su.y, sv.y);
        texel = textureSampleGrad(albedo_map, material_sampler, vec2f(su.x, sv.x), uv_dx * k,
            uv_dy * k);
        texel = select(texel, vec4f(0.0), mid_x & mid_y & (b.area.x > 0.5));
    }

    let shape_cover = coverage(d, px);
    let fill = select(1.0, coverage(inner, inner_px), f.params.y > 0.0);
    let color = mix(f.border.rgb, f.color.rgb * texel.rgb, fill) + f.emissive;
    var alpha = shape_cover * thin * f.color.a * mix(f.border.a, texel.a, fill);
    var cover = shape_cover;
    if (f.clip != 0u) {
        let clipped = clip_coverage(f.clip, f.world, world_dx, world_dy);
        alpha *= clipped;
        cover *= clipped;
    }

    if (alpha <= 0.001) {
        discard;
    }

    return FragmentOut(fogged(output(color, alpha, cover), f), depth);
}

// The shadows of the 2D shapes, drawn by pipelines of their own: no texture samples and none of
// the shape and glyph coverage of fs, only the blurred shadow box cut out by its element.
@fragment fn fs_shadow(f: VertexOut) -> FragmentOut {
    if (view_cut(f.pos)) {
        discard;
    }

    let depth = ranked_depth(f.pos.z, f.rank);
    let world_dx = dpdx(f.world);
    let world_dy = dpdy(f.world);
    let footprint = vec2f(
        length(vec2f(dpdx(f.local.x), dpdy(f.local.x))),
        length(vec2f(dpdx(f.local.y), dpdy(f.local.y))));
    let cut = rounded_box(f.local - f.uv_transform.xy, max(f.uv_transform.zw, footprint * 0.5),
        f.border.x);
    let cut_px = length(vec2f(dpdx(cut), dpdy(cut)));
    var cover = shadow_coverage(f.local, f.extent, f.params.x, -f.params.y,
        max(footprint.x, footprint.y));
    cover *= cutout(coverage(cut, cut_px), f.border.y);
    var alpha = shadow_dither(cover * f.color.a, f.color.rgb, f.pos.xy);
    if (f.clip != 0u) {
        let clipped = clip_coverage(f.clip, f.world, world_dx, world_dy);
        alpha *= clipped;
        cover *= clipped;
    }

    if (alpha <= 0.001) {
        discard;
    }

    return FragmentOut(fogged(output(f.color.rgb, alpha, cover), f), depth);
}
