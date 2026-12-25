// Caustics of a Water (WaterCaustics): the bright, moving web of light the waves focus onto what
// lies in it. The water draws it over the scene seen through its surface (mesh.wgsl), and each
// fragment over itself in a view whose eye is in the water, whose fog holds the caustics
// (caustics_below). The includer includes mesh_direct.wgsl and mesh_indirect.wgsl first.
#pragma once

// Hash of a lattice point of the distortion noise.
fn distortion_hash(c: vec3i) -> u32 {
    let h = bitcast<vec3u>(c) * vec3u(0x8da6b343u, 0xd8163841u, 0xcb1ab31fu);
    return hash_lowbias32(h.x ^ h.y ^ h.z);
}

// Next hash of a chain of hashes of the same lattice point.
fn distortion_rehash(h: u32) -> u32 {
    var x = h * 0x9e3779b9u + 0x632be5abu;
    x ^= x >> 15u;
    x *= 0x2c1b3c6du;
    x ^= x >> 12u;
    return x;
}

// The WaterCaustics of a Water: the offset of its water frame in cells, 1 over its scale, the phase
// of its animation, its strength and its depth; a strength of 0 for none.
struct WaterCausticsOut {
    offset: vec2f,
    frequency: f32,
    phase: f32,
    strength: f32,
    depth: f32,
};

// Cells after which the first layer of the pattern of WaterCaustics repeats
// (BOX_RENDER_CAUSTICS_PERIOD), and the second, CAUSTICS_RATIO as fine: the offset of the water
// frame wraps at CAUSTICS_PERIOD, a whole number of periods of both.
const CAUSTICS_PERIOD: i32 = 64;
const CAUSTICS_PERIOD_FINE: i32 = 88;
const CAUSTICS_RATIO: f32 = 1.375;

// Width in cells of the bright lines of WaterCaustics just below the surface; they widen to
// (1 + CAUSTICS_SPREAD) times it at their depth.
const CAUSTICS_WIDTH: f32 = 0.08;
const CAUSTICS_SPREAD: f32 = 3.0;

// Cells the swirl of WaterCaustics moves a point by at most, which curves their lines.
const CAUSTICS_WARP: f32 = 0.2;

// Brightness of a line of WaterCaustics of CAUSTICS_WIDTH over the floor, per layer.
const CAUSTICS_GAIN: f32 = 1.4;

// Indices of refraction of water for red, green and blue: the colors of the caustics land
// slightly apart.
const CAUSTICS_IOR: vec3f = vec3f(1.329, 1.333, 1.338);

// Feature point of a cell of a layer of WaterCaustics at a phase, in cell units from the corner
// of the cell: hashed from the cell wrapped to the period of the layer, circling a hashed center
// a whole number of times (2 to 5, either way) per phase, so the layer repeats when the phase
// or the offset of its frame wraps.
fn caustics_point(cell: vec2i, period: i32, phase: f32) -> vec2f {
    let c = select(cell, cell + period, cell < vec2i(0));
    let h = distortion_hash(vec3i(select(c, c - period, c >= vec2i(period)), period));
    let r = distortion_rehash(h);
    let a = unpack4x8unorm(h);
    let turns = f32(2u + (r & 3u)) * select(1.0, -1.0, (r & 4u) != 0u);
    let angle = 6.283185307 * (a.z + turns * phase);
    return vec2f(0.2) + a.xy * 0.6 + 0.25 * vec2f(cos(angle), sin(angle));
}

// Point in cells of a layer of WaterCaustics moved by a small swirl, so its lines curve: two
// waves of about 2.5 cells across the axes, a whole number of them per period of the layer and
// turning a whole number of times per phase, so the layer still repeats.
fn caustics_warp(p: vec2f, period: i32, phase: f32) -> vec2f {
    let k = 6.283185307 / f32(period);
    let waves = round(f32(period) * 0.4);
    let a = 6.283185307 * phase;
    return p + CAUSTICS_WARP * vec2f(sin(k * waves * p.y + 3.0 * a),
        sin(k * (waves - 3.0) * p.x - 2.0 * a));
}

// Bright lines of a layer of WaterCaustics at a point in cells: the edges between the cells of
// its moving feature points (the distance to the second nearest minus that to the nearest), 1 on
// an edge falling to 0 at width, squared.
fn caustics_layer(r: vec2f, g: vec2f, b: vec2f, period: i32, phase: f32, width: f32)
    -> vec3f
{
    let wr = caustics_warp(r, period, phase);
    let wg = caustics_warp(g, period, phase);
    let wb = caustics_warp(b, period, phase);
    let red = vec2i(floor(wr)) % vec2i(period);
    let green = vec2i(floor(wg)) % vec2i(period);
    let blue = vec2i(floor(wb)) % vec2i(period);
    let p = transpose(mat3x2f(fract(wr), fract(wg), fract(wb)));
    var f1 = vec3f(64.0);
    var f2 = vec3f(64.0);
    for (var k = 0; k < 9; k++) {
        let o = vec2i(k % 3 - 1, k / 3 - 1);
        let yg = caustics_point(green + o, period, phase);
        var yr = yg;
        var yb = yg;
        if (any(red != green)) {
            yr = caustics_point(red + o, period, phase);
        }
        if (any(blue != green)) {
            yb = caustics_point(blue + o, period, phase);
        }
        let point = transpose(mat3x2f(yr, yg, yb));
        let dx = f32(o.x) + point[0] - p[0];
        let dy = f32(o.y) + point[1] - p[1];
        let dd = dx * dx + dy * dy;
        f2 = min(f2, max(f1, dd));
        f1 = min(f1, dd);
    }
    let line = saturate(1.0 - (sqrt(f2) - sqrt(f1)) / width);
    return line * line;
}

// Pattern of WaterCaustics at a point in cells, a mean of about 1: the lines of two layers of
// different scales over a floor darkened by their mean (about 0.65 width each). Wider lines dim
// by CAUSTICS_WIDTH / width, so the light they gather stays the same as they blur.
fn caustics_pattern(r: vec2f, g: vec2f, b: vec2f, phase: f32, width: f32) -> vec3f {
    let offset = vec2f(17.3, 41.7);
    let coarse = caustics_layer(r, g, b, CAUSTICS_PERIOD, phase, width);
    let fine = caustics_layer(r * CAUSTICS_RATIO + offset, g * CAUSTICS_RATIO + offset,
        b * CAUSTICS_RATIO + offset, CAUSTICS_PERIOD_FINE, phase, width);
    let lines = coarse + fine - 1.3 * width;
    return max(1.0 + CAUSTICS_GAIN * CAUSTICS_WIDTH / width * lines, vec3f(0.0));
}

// Point in the cells of the frame of WaterCaustics whose sunlight reaches a world position at a
// water depth d below a surface of normal n: the position moved up along the direction toward
// the light l refracted by an index of refraction, by the depth.
fn caustics_entry(world: vec3f, d: f32, n: vec3f, l: vec3f, ior: f32, c: WaterCausticsOut)
    -> vec2f
{
    let t = refract(-l, n, 1.0 / ior);
    let entry = world - t * (d / max(-dot(t, n), 1e-3));
    return entry.xz * c.frequency - c.offset;
}

// The light that makes caustics: the direction toward it, how much of the light at the surface
// comes from there, 0 for none, and its color, 1 in its largest channel.
struct CausticsLight {
    toward: vec3f,
    share: f32,
    color: vec3f,
};

// The lamps over a surface of normal n as one light, a mean by their light at the point of it d
// above a world position. They are those of the cluster of the position, which is in view.
fn caustics_lamps(world: vec3f, d: f32, n: vec3f) -> CausticsLight {
    if (view.lights.y <= view.lights.x) {
        return CausticsLight(vec3f(0.0), 0.0, vec3f(0.0));
    }

    let surface = world + n * d;
    let cluster = fragment_cluster(world);
    let first = 1u + 2u * cluster_count() + clusters[1u + 2u * cluster];
    let count = cluster_lights(clusters[2u + 2u * cluster]);
    var toward = vec3f(0.0);
    var sum = vec3f(0.0);
    var total = 0.0;
    for (var i = 0u; i < count; i++) {
        let light = lights[clusters[first + i]];
        let delta = light.position - surface;
        let dist = max(length(delta), 1e-4);
        if (dist < light.range && sector_lights(light)) {
            let l = delta / dist;
            let color = light.color * attenuation(light, l, dist);
            let weight = max(color.r, max(color.g, color.b));
            total += weight;
            if (dot(l, n) > 0.0) {
                toward += l * weight;
                sum += color;
            }
        }
    }

    let size = length(toward);
    if (size <= 1e-6) {
        return CausticsLight(vec3f(0.0), 0.0, vec3f(0.0));
    }

    return CausticsLight(toward / size, size / total, sum / max(sum.r, max(sum.g, sum.b)));
}

// Factor per channel of the light of what lies in a Water with WaterCaustics, at its world position
// at a water depth d along the normal n of the surface:
// 1 + strength * (c - 1) * k, with c the pattern sampled where the sunlight entered (red, green
// and blue a little apart), its lines widened and dimmed and its contrast faded with d / depth,
// and k the shadow (and cookie) of the first directional light there times how far it is above
// the horizon. In a sector no sun reaches the lamps over the water stand in for it, unshadowed
// (caustics_lamps), and the lines have their color, whatever they fall on. The lines also widen to 1.5 pixels and fade where a cell is smaller than
// about a pixel. transmitted is the color the factor applies to: one too dark to show it is 1, as
// it is without caustics, without such a light and at the depth or deeper.
fn water_caustics(c: WaterCausticsOut, world: vec3f, d: f32, n: vec3f, transmitted: vec3f)
    -> vec3f
{
    if (c.strength <= 0.0 || d >= c.depth) {
        return vec3f(1.0);
    }

    let sun = sector_sun_shadowed();
    var light = CausticsLight(vec3f(0.0), 0.0, vec3f(1.0));
    if (!sun) {
        light = caustics_lamps(world, d, n);
    } else if (view.lights.x > 0u) {
        light.toward = normalize(lights[0].position);
        light.share = 1.0;
    }

    let l = light.toward;
    let above = light.share * smoothstep(0.0, 0.2, dot(l, n));
    if (above <= 0.0) {
        return vec3f(1.0);
    }

    let t = saturate(d / c.depth);
    let toward = world - view.camera.xyz;
    var eye = 1.0;
    if (view.lights.w == 0u) {
        eye = max(length(toward), 1e-4);
    }
    let grazing = max(abs(dot(normalize(toward), n)), 0.25);
    let pixel = eye * view.cluster.y * 2.0 * view.viewport.w / grazing * c.frequency;
    let width = CAUSTICS_WIDTH * (1.0 + CAUSTICS_SPREAD * t) + 1.5 * pixel;
    let fade = (1.0 - smoothstep(0.0, 1.0, t)) * saturate(2.0 - 2.0 * pixel);
    let contrast = CAUSTICS_GAIN * CAUSTICS_WIDTH * max(1.3, 2.0 / width - 1.3);
    let brightest = max(transmitted.r, max(transmitted.g, transmitted.b));
    let change = c.strength * fade * above * contrast * brightest;
    let detail = smoothstep(1.0 / 2048.0, 1.0 / 512.0, change);
    if (detail <= 0.0) {
        return vec3f(1.0);
    }

    var k = above;
    if (sun) {
        k *= shadow_factor(world, n);
#ifdef BOX_COOKIES
        k *= light_cookie(world, l);
#endif
    }
    if (k <= 0.0) {
        return vec3f(1.0);
    }

    let g = caustics_entry(world, d, n, l, CAUSTICS_IOR.y, c);
    let r = caustics_entry(world, d, n, l, CAUSTICS_IOR.x, c);
    let b = caustics_entry(world, d, n, l, CAUSTICS_IOR.z, c);
    let split = length(r - b) > 0.02 * width;
    let pattern = caustics_pattern(select(g, r, split), g, select(g, b, split), c.phase, width);

    let gain = c.strength * (fade * k) * detail;
    var changed = gain * (pattern - vec3f(1.0));
    if (!sun) {
        let lamp = light.color * brightest / max(transmitted, vec3f(1e-4));
        changed *= select(vec3f(1.0), lamp, changed > vec3f(0.0));
    }
    return max(vec3f(1.0) + changed, vec3f(0.0));
}

// Factor of the light of a fragment, of a color, in the Water whose body is the fog of the view: the
// caustics its surface shows from above (water_caustics). 1 above the surface, in another sector
// than the water, dry however deep it lies, and for a pixel above the water line of a camera half
// in it, which sees the fragment through the surface.
fn caustics_below(pos: vec4f, world: vec3f, color: vec3f) -> vec3f {
    let hf = view.height_fog;
    let d = hf.params.y - world.y;
    if (hf.caustics_reach.x <= 0.0 || d <= 0.0 ||
        max(fragment_sector, 0) != i32(hf.caustics_reach.z))
    {
        return vec3f(1.0);
    }

    if (hf.mode.y == 1u) {
        let near = view_world(pos.xy * view.viewport.zw, 1.0);
        if (height_fog_water_line(height_fog_entry(near, world)) > 0.0) {
            return vec3f(1.0);
        }
    }

    let c = WaterCausticsOut(hf.caustics.xy, hf.caustics.z, hf.caustics.w, hf.caustics_reach.x,
        hf.caustics_reach.y);
    return water_caustics(c, world, d, vec3f(0.0, 1.0, 0.0), color);
}
