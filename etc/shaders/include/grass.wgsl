// What the passes of the grass blades share (grass_place.wgsl, grass.wgsl): the config of a Grass
// in the cache of a view, the frame a pass culls or draws with, a blade as the cache keeps it,
// the levels of detail, the hash of the cells, the size a blade takes at a distance and its bend
// in the wind, which the vertices make.
//
// A blade belongs to a cell of a grid of absolute world cells and takes its place, size, facing
// and shade from a hash of the cell and the seed, and of the clump of a voronoi pattern over the
// world it is in, so it stays where it is as the camera and the render origin move. The cache
// keeps what a blade is wherever the camera is; what the distance does to it, the thinning, the
// widening and the level of detail, is the frame's (grass_size). The blades are drawn as triangle
// strips of 2 * segments + 1 vertices built from the vertex index, the level of a draw in its
// first vertex.
//
// The includer declares grass_config (GrassConfig) and grass_frame (GrassFrame).
#pragma once

#include "grass_wind.wgsl"
#include "grass_field.wgsl"
#include "math.wgsl"

// Levels of detail (BOX_GRASS_LODS)
const GRASS_LODS: u32 = 3u;

// Vertex indices a level of detail takes, its first vertex is its level times this
// (BOX_GPU_GRASS_LOD_VERTICES)
const GRASS_LOD_VERTICES: u32 = 64u;

// Thinning levels: past the level of a block the blade of a cell does not stand for more blades
const GRASS_THIN_LEVELS: u32 = 6u;

// Largest factor a blade widens by where the field thins
const GRASS_WIDEN_MAX: f32 = 32.0;

// Edge of a patch in meters (BOX_GPU_GRASS_PATCH)
const GRASS_PATCH: f32 = 8.0;

// Blades of a page of the cache (BOX_GPU_GRASS_PAGE)
const GRASS_PAGE: u32 = 64u;

// Narrowest a blade draws, in pixels
const GRASS_MIN_PIXELS: f32 = 1.0;

// Factor of the radius of the bound of a blade that leans in the wind, so a blade bent over by a
// gust is not culled
const GRASS_WIND_BOUND: f32 = 1.15;

// The config of a Grass in the cache of a view (box_gpu_grass_config_t), relative to the render
// origin the cache was made in
struct GrassConfig {
    blade: vec4f,           // Shortest and tallest blade, narrowest and widest
    base: vec4f,            // Linear color at the base
    tip: vec4f,             // Linear color at the tip
    config: vec4u,          // Field channel plus one, 0 for none; 1 on a terrain; seed; cells
                            // along an edge of a patch
    shape: vec4f,           // Edge of a clump, how strongly blades follow their clump, variation
                            // over the world, height below which blades fold into a V, 0 for none
    ground: vec4f,          // Lowest and highest local y of the ground, local y of the plane, 0
    lod: vec4f,             // Distance the thinning of the view starts at, the blades of the
                            // view end at, 0, 0
    slope: vec4f,           // Degrees of the slope of full density, the fade beyond them, 1
                            // when set
    altitude: vec4f,        // Heights of full density in the frame of the terrain, the fade
                            // beyond them, 1 when set
    growth: vec4u,          // 1 when the density follows the materials of the terrain, salt of
                            // the keys of the patches, 0, 0
    cache: vec4u,           // Patches along an edge of the window, pages a patch holds at most,
                            // pages of the cache, 0
    lists: vec4u,           // First instance of the lists of each mode (box_gpu_grass_mode_t),
                            // a list per level of detail
    caps: vec4u,            // Instances a list of each mode holds
    table: array<vec4f, 32>, // Share of the density and factor of the height on each slice of
                            // the palette of the terrain, two slices per vec4
};

// What a pass culls or draws the blades of a cache with (box_gpu_grass_frame_t)
struct GrassFrame {
    view_proj: mat4x4f,     // The view projection the blades are culled with or drawn into
    camera: vec4f,          // Local position of the camera of the view, w the distance the
                            // blades end at
    window: vec4i,          // Absolute x and z of the patch at the corner of the window, the
                            // mode (box_gpu_grass_mode_t), 0
    corner: vec4f,          // Local x and z of the corner of the window, 0, 0
    lod: vec4f,             // Distances levels 0 and 1 end at, the thinning starts at, the
                            // blades start to fade at
    pixel: vec4f,           // Size of a pixel per meter of distance (perspective) and at any
                            // distance (orthographic), one of them 0
    wind: GrassWind,        // The Wind of the frame (grass_wind.wgsl)
    light: vec4f,           // The light the blades cast shadows of: xyz the direction toward a
                            // directional light or the local position of a spot or point
                            // light; w 0 directional, 1 spot, 2 plus the octant of a point
                            // light tile
    planes: vec4f,          // Near and far plane of a point light tile, zw 0
    caster: vec4f,          // Distance the blades cast shadows within, 0 for none; distance
                            // their shadows start to fade at; how far along the light the
                            // frustum sweeps for the blades that cast; 1 for those
    hiz: vec4u,             // Width, height and levels of the depth pyramid of the view the
                            // cull tests against, 0 levels for none
};

// A blade as the cache keeps it (box_gpu_grass_blade_t), 32 bytes: its position, the facing and
// lean, its height and width before the distance changes them, its shade, bend and the phase of
// its flutter in 8, 12 and 12 bits, its tint, then its curl, the distance to the center of its
// clump, the share of the pixel it stays at and its level in 8, 8, 13 and 3 bits
struct GrassPacked {
    a: vec4u,
    b: vec4u,
};

// A blade of the cache
struct GrassBlade {
    position: vec3f,        // Local position of its base
    yaw: f32,               // Angle of its facing around the vertical
    height: f32,            // Height before it shrinks with the distance
    width: f32,             // Width at the base before it widens with the distance
    lean: f32,              // How far its tip leans along its facing, 0 to 1
    shade: f32,             // Brightness of its color
    bend: f32,              // How far it bends over toward its tip, 0 to 1
    flutter: f32,           // Phase of its own flutter in the wind, 0 to 1
    curl: f32,              // Curl around its length, -1 to 1
    tint: u32,              // Factor of its color from the variation over the world, halved,
                            // in RGB8 (pack4x8unorm); in A the phase of the swing of its clump
                            // in the high 4 bits, its stiffness in the wind in the low 4 bits
    clump: f32,             // Distance from the center of its clump in clump edges, at most 1
    share: f32,             // Share of a pixel below which it shrinks away where it is thinner
    level: u32,             // Highest thinning level that keeps it
};

// The size a blade takes at a distance from the camera of a frame
struct GrassSized {
    keep: bool,             // It is within the distance the blades end at and has not shrunk
                            // away
    lod: u32,               // Its level of detail
    height: f32,            // Its height, shrunk where it fades out
    width: f32,             // Its width, widened where the field thins and to a pixel
};

// Pack a blade of the cache.
fn grass_pack(b: GrassBlade) -> GrassPacked {
    let curl = u32(round(saturate(b.curl * 0.5 + 0.5) * 255.0));
    let clump = u32(round(saturate(b.clump) * 255.0));
    let share = min(u32(b.share * 8192.0), 8191u);
    let look = u32(round(saturate((b.shade - 0.75) / 0.35) * 255.0)) |
        (u32(round(saturate(b.bend) * 4095.0)) << 8u) |
        (min(u32(b.flutter * 4096.0), 4095u) << 20u);
    let p = b.position;
    return GrassPacked(
        vec4u(bitcast<u32>(p.x), bitcast<u32>(p.y), bitcast<u32>(p.z),
            pack2x16unorm(vec2f(fract(b.yaw / TAU), b.lean))),
        vec4u(pack2x16float(vec2f(b.height, b.width)), look, b.tint,
            curl | (clump << 8u) | (share << 16u) | (min(b.level, 7u) << 29u)));
}

// Unpack a blade of the cache.
fn grass_unpack(p: GrassPacked) -> GrassBlade {
    let facing = unpack2x16unorm(p.a.w);
    let size = unpack2x16float(p.b.x);
    let look = p.b.y;
    let bits = p.b.w;
    let position = vec3f(bitcast<f32>(p.a.x), bitcast<f32>(p.a.y), bitcast<f32>(p.a.z));
    return GrassBlade(position, facing.x * TAU, size.x, size.y, facing.y,
        mix(0.75, 1.1, f32(look & 255u) / 255.0), f32((look >> 8u) & 4095u) / 4095.0,
        (f32(look >> 20u) + 0.5) / 4096.0,
        f32(bits & 255u) / 127.5 - 1.0,
        p.b.z, f32((bits >> 8u) & 255u) / 255.0, (f32((bits >> 16u) & 8191u) + 0.5) / 8192.0,
        bits >> 29u);
}

// Size in meters of a pixel at a distance from the camera.
fn grass_pixel(d: f32) -> f32 {
    return grass_frame.pixel.x * d + grass_frame.pixel.y;
}

// Thinning at a distance from a distance it starts at: 0 up to it, plus one per doubling beyond.
fn grass_thin_from(d: f32, start: f32) -> f32 {
    let s = max(start, 1e-3);
    return log2(max(d, s) / s);
}

// The size a blade takes at a distance from the camera of the frame: it shrinks away as the
// thinning passes its level and toward where the blades end, widens by the share of blades the
// thinning dropped, and one thinner than a pixel widens to it and stays only with the share of
// blades that keeps the coverage, the others shrinking away over a short band of the share.
fn grass_size(b: GrassBlade, d: f32) -> GrassSized {
    var out: GrassSized;
    if (d >= grass_frame.camera.w) {
        return out;
    }

    out.lod = select(select(2u, 1u, d < grass_frame.lod.y), 0u, d < grass_frame.lod.x);
    let footprint = select(0.0, grass_pixel(d), grass_config.lod.z > 0.0);
    let pixels = grass_config.blade.y / max(footprint, 1e-6);
    out.lod = max(out.lod, select(select(0u, 1u, pixels < 16.0), 2u, pixels < 8.0));
    let field = grass_field_fade(grass_config.blade.y, grass_config.lod.z, footprint);
    if (field > 0.0) {
        out.lod = max(out.lod, select(1u, 2u, field > 0.25));
    }
    let thinning = grass_thin_from(d, grass_frame.lod.z);
    let t = max(thinning, max(grass_thin_from(16.0, pixels), field * 3.0));
    var keep = 1.0 - smoothstep(grass_frame.lod.w, grass_frame.camera.w, d);
    if (b.level < GRASS_THIN_LEVELS) {
        keep *= clamp((f32(b.level) + 1.0 - t) * 2.0, 0.0, 1.0);
    }

    let widen = max(thinning, min(t, 1.0));
    var width = b.width * min(exp2(2.0 * widen), GRASS_WIDEN_MAX);
    let pixel = GRASS_MIN_PIXELS * grass_pixel(d);
    if (width < pixel) {
        keep *= saturate((width / pixel - b.share) * 8.0);
        width = pixel;
    }

    out.height = b.height * keep * (1.0 - field);
    out.width = width;
    out.keep = out.height >= 0.05 * grass_config.blade.x;
    return out;
}

// Segments of a blade of a level: 7, 3 and a single triangle.
fn grass_segments(lod: u32) -> u32 {
    return select(select(1u, 3u, lod == 1u), 7u, lod == 0u);
}

// Vertices of the strip of a blade of a level.
fn grass_vertices(lod: u32) -> u32 {
    return 2u * grass_segments(lod) + 1u;
}

// Hash of an absolute cell with a salt and a seed.
fn grass_cell_hash(c: vec2i, salt: u32, seed: u32) -> u32 {
    return hash_pcg(bitcast<u32>(c.x) ^ hash_pcg(bitcast<u32>(c.y) ^ hash_pcg(salt ^ seed)));
}

// Bits of the wind of a blade in the high byte of its tint: the phase of its clump in sixteenths
// and its stiffness in fifteenths.
fn grass_wind_bits(phase: f32, stiffness: f32) -> u32 {
    let p = min(u32(phase * 16.0), 15u);
    let s = u32(round(saturate(stiffness) * 15.0));
    return ((p << 4u) | s) << 24u;
}

// A hash as a value from 0 to 1.
fn grass_unit(h: u32) -> f32 {
    return f32(h >> 8u) * (1.0 / 16777216.0);
}

// Share of the bend of a blade a stiff blade keeps
const WIND_STIFF: f32 = 0.4;

// Swing in radians of a clump along the wind at full wind, and across it as a share of that
const WIND_SWING: f32 = 0.18;
const WIND_SWING_CROSS: f32 = 0.5;

// Flutter in radians of a blade at full wind, of which WIND_FLUTTER_STEADY flutters without a gust
const WIND_FLUTTER: f32 = 0.1;
const WIND_FLUTTER_STEADY: f32 = 0.3;

// Twist in radians of the tip of a blade around its length as it flutters at full wind
const WIND_TWIST: f32 = 0.35;

// Swing and flutter in still air, as a share of those at full wind
const WIND_CALM: f32 = 0.2;

// The bend of a blade in the wind of the frame: xy the horizontal direction and angle in radians
// its tip turns toward about its root, z the angle its tip twists by around its length, w the
// angle the gust or lull where it stands adds to the lean of the steady wind, below 0 in a lull.
// The lean toward the wave, the swing of the clump around it as a gust stirs it, faintly in
// still air, and the flutter of the blade at its own phase, more in a gust.
fn grass_wind_bend(b: GrassBlade) -> vec4f {
    let w = grass_frame.wind;
    let wave = grass_wind_wave(b.position.xz, w);
    let bits = b.tint >> 24u;
    let stiffness = f32(bits & 15u) / 15.0;
    let clump = f32(bits >> 4u) / 16.0;
    let own = b.flutter;
    let free = mix(1.0, WIND_STIFF, stiffness);
    let full = clamp(w.strength.x / GRASS_WIND_FULL, 0.0, 1.0);
    let a = GRASS_WIND_TAU * w.time.x;
    let dir = w.field.xy;
    let across = vec2f(-dir.y, dir.x);
    let strength = length(wave.xy);
    let lean = grass_wind_lean(strength);
    var r = vec2f(0.0);
    if (strength > 0.0) {
        r = wave.xy * (lean / strength);
    }

    let swing = WIND_SWING * (full * wave.w + WIND_CALM * (1.0 - full));
    let sp = GRASS_WIND_TAU * clump;
    r += dir * (swing * sin(a + sp)) +
        across * (swing * WIND_SWING_CROSS * sin(2.0 * a + 1.3 + sp));
    let flutter = WIND_FLUTTER * (full * mix(WIND_FLUTTER_STEADY, 1.0, wave.w) +
        WIND_CALM * (1.0 - full));
    let fp = GRASS_WIND_TAU * own;
    r += vec2f(sin(5.0 * a + fp), sin(7.0 * a + 1.7 * fp + 2.0)) * flutter;
    let twist = WIND_TWIST / WIND_FLUTTER * flutter * sin(6.0 * a + fp + 1.0);
    let gust = lean - grass_wind_lean(w.strength.x / GRASS_WIND_FULL);
    return vec4f(r * free, twist * free, gust * free);
}
